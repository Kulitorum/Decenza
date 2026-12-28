#include "mcpagentdocs.h"
#include "mcpresourceregistry.h"
#include "mcptools.h"
#include "mcptools_shots_helpers.h"
#include "../ai/dialing_blocks.h"
#include "../ble/de1device.h"
#include "../controllers/profilemanager.h"
#include "../core/memorymonitor.h"
#include "../core/settings.h"
#include "../core/settings_dye.h"
#include "../history/bagid.h"
#include "../machine/machinestate.h"
#include "../network/webdebuglogger.h"
#include "rep_historyservice_source.h"

#include <QDate>
#include <QFile>
#include <QJsonArray>

namespace {

void withRecentShots(HistoryStateSource* history, int count, const McpRespond& respond,
                     const std::function<void(const QJsonArray&)>& done)
{
    mcpCallService(history, &HistoryStateSource::pageReady,
        [=](const QString& id) { history->requestPage(id, {}, 0, count); },
        [=](int, const QVariantList& rows, int, const QString& reason) {
            if (!reason.isEmpty()) {
                respond({{"error", reason}});
                return;
            }
            QJsonArray shots;
            for (const QVariant& shot : rows)
                shots.append(McpShotsHelpers::shotRow(shot.toMap()));
            done(shots);
        });
}

// The same currentBean block every AI surface sends.
QJsonObject currentBean(const SettingsDye& dye)
{
    DialingBlocks::CurrentBeanBlockInputs in;
    in.identity.beanBrand = dye.dyeBeanBrand();
    in.identity.beanType = dye.dyeBeanType();
    in.identity.roastDate = dye.dyeRoastDate();
    in.identity.grinderBrand = dye.dyeGrinderBrand();
    in.identity.grinderModel = dye.dyeGrinderModel();
    in.identity.grinderBurrs = dye.dyeGrinderBurrs();
    in.identity.frozenDate = dye.activeBagFrozenDate();
    in.identity.defrostDate = dye.activeBagDefrostDate();
    in.identity.storageHint = dye.activeBagStorageHint();
    in.identity.openedDate = dye.activeBagOpenedDate();
    in.roastLevel = dye.dyeRoastLevel();
    in.referenceDate = QDate::currentDate().toString(Qt::ISODate);
    in.grinderSetting = dye.dyeGrinderSetting();
    in.rpm = dye.dyeGrinderRpm();
    in.doseWeightG = dye.dyeBeanWeight();
    in.beanBaseJson = dye.dyeBeanBaseData();
    QJsonObject bean = DialingBlocks::buildCurrentBeanBlock(in);
    if (bagIdIsSet(dye.activeBagId()))
        bean["bagId"] = dye.activeBagId();
    return bean;
}

} // namespace

void registerMcpResources(McpResourceRegistry* registry, const McpServices& services)
{
    const DE1Device* device = services.device;
    const MachineState* machineState = services.machineState;
    ProfileManager* profileManager = services.profileManager;
    const MemoryMonitor* memoryMonitor = services.memoryMonitor;

    // For clients that read resources rather than calling get_agent_file(topic).
    // See mcpagentdocs.h.
    for (const QString& topic : McpAgentDocs::availableTopics()) {
        registry->registerResource(
            QStringLiteral("decenza://tools/%1").arg(topic),
            topic + QStringLiteral(" documentation"),
            QStringLiteral("Long-form documentation for the %1 MCP tool").arg(topic),
            "application/json",
            [topic]() -> QJsonObject {
                QFile doc(McpAgentDocs::topicPath(topic));
                if (!doc.open(QIODevice::ReadOnly))
                    return QJsonObject{{"error", QStringLiteral("Documentation for \"%1\" could not be read").arg(topic)}};
                return QJsonObject{{"topic", topic},
                                   {"content", QString::fromUtf8(doc.readAll())}};
            });
    }

    registry->registerResource(
        "decenza://machine/state",
        "Machine State",
        "Current phase, connection status, and water level",
        "application/json",
        [device, machineState]() -> QJsonObject {
            return {{"phase", machineState->phaseString()},
                    {"isHeating", machineState->isHeating()},
                    {"isReady", machineState->isReady()},
                    {"isFlowing", machineState->isFlowing()},
                    {"connected", device->isConnected()},
                    {"waterLevelMl", device->waterLevelMl()},
                    {"waterLevelMm", device->waterLevelMm()}};
        });

    registry->registerResource(
        "decenza://machine/telemetry",
        "Machine Telemetry",
        "Live pressure, flow, temperature, and weight readings",
        "application/json",
        [device, machineState]() -> QJsonObject {
            return {{"pressureBar", device->pressure()},
                    {"flowMlPerSec", device->flow()},
                    {"temperatureC", device->temperature()},
                    {"goalPressureBar", device->goalPressure()},
                    {"goalFlowMlPerSec", device->goalFlow()},
                    {"goalTemperatureC", device->goalTemperature()},
                    {"scaleWeightG", machineState->scaleWeight()},
                    {"scaleFlowRateMlPerSec", machineState->scaleFlowRate()},
                    {"shotTimeSec", machineState->shotTime()}};
        });

    registry->registerResource(
        "decenza://profiles/active",
        "Active Profile",
        "Currently loaded profile name and settings",
        "application/json",
        [profileManager]() -> QJsonObject {
            return {{"filename", profileManager->baseProfileName()},
                    {"title", profileManager->currentProfileName()},
                    {"targetWeightG", profileManager->profileTargetWeight()},
                    {"targetTemperatureC", profileManager->profileTargetTemperature()}};
        });

    registry->registerAsyncResource(
        "decenza://shots/recent",
        "Recent Shots",
        "Last 10 shots with summary data",
        "application/json",
        [services](McpRespond respond) {
            withRecentShots(services.history, 10, respond, [=](const QJsonArray& shots) {
                respond({{"shots", shots}, {"count", shots.size()}});
            });
        });

    // Clients read this at session start and re-read it after a new shot.
    registry->registerAsyncResource(
        "decenza://dialing/current_context",
        "Current Dialing Context",
        "Live bean/grinder/profile/machine snapshot plus the last 3 shots, for AI dialing sessions",
        "application/json",
        [services](McpRespond respond) {
            withRecentShots(services.history, 3, respond, [=](const QJsonArray& shots) {
                const SettingsDye* dye = services.settings->dye();
                QJsonObject grinder{{"brand", dye->dyeGrinderBrand()},
                                    {"model", dye->dyeGrinderModel()},
                                    {"setting", dye->dyeGrinderSetting()},
                                    {"packageId", dye->activeEquipmentId()},
                                    {"rpmAdjustable", dye->grinderRpmCapable(dye->dyeGrinderBrand(), dye->dyeGrinderModel())}};
                if (dye->dyeGrinderRpm() > 0)
                    grinder["rpm"] = dye->dyeGrinderRpm();
                respond({{"bean", currentBean(*dye)},
                         {"grinder", grinder},
                         {"activeProfile", QJsonObject{{"name", services.profileManager->currentProfileName()},
                                                       {"editorType", services.profileManager->currentEditorType()}}},
                         {"machinePhase", services.machineState->phaseString()},
                         {"recentShots", shots}});
            });
        });

    registry->registerResource(
        "decenza://profiles/list",
        "All Profiles",
        "List of all available profiles",
        "application/json",
        [profileManager]() -> QJsonObject {
            QJsonArray profiles;
            for (const QVariant& v : profileManager->availableProfiles()) {
                const QVariantMap profile = v.toMap();
                profiles.append(QJsonObject{{"filename", profile["name"].toString()}, {"title", profile["title"].toString()}});
            }
            return {{"profiles", profiles}, {"count", profiles.size()}};
        });

    registry->registerResource(
        "decenza://debug/log",
        "Debug Log",
        "Full persisted debug log with memory snapshot (survives crashes)",
        "application/json",
        [memoryMonitor]() -> QJsonObject {
            const WebDebugLogger* logger = WebDebugLogger::instance();
            const QString log = logger->getPersistedLog() + memoryMonitor->toSummaryString();
            return {{"log", log}, {"path", logger->logFilePath()}, {"lineCount", log.count('\n')}};
        });

    registry->registerResource(
        "decenza://debug/memory",
        "Memory Stats",
        "Current RSS, peak RSS, QObject count, and recent memory samples",
        "application/json",
        [memoryMonitor]() -> QJsonObject {
            return memoryMonitor->toJson();
        });
}
