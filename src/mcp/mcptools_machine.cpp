#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"
#include "../machine/features/cupwarmer.h"
#include "../machine/steamhealthtracker.h"
#include "../models/shotdatamodel.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../core/deviceinfo.h"

#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QSysInfo>
#include <QScreen>
#include <QGuiApplication>
#include <optional>
#include "version.h"

struct SteamHealthInfo {
    bool hasData = false;
    int sessionCount = 0;
    double pressureProgress = 0.0;
    double temperatureProgress = 0.0;
    QString status;
    QString recommendation;
};

static SteamHealthInfo computeSteamHealth(SteamHealthTracker* tracker)
{
    SteamHealthInfo info;
    if (!tracker) return info;

    info.sessionCount = tracker->sessionCount();
    info.hasData = tracker->hasData();

    if (!info.hasData) {
        // Distinguish fresh-install, first baseline and post-reset so an agent
        // can explain why there's no trend yet. Mirrors the QML settings screen.
        const int total = tracker->minSessionsForTrend();
        switch (tracker->baselineState()) {
        case SteamHealthTracker::EstablishingAfterReset:
            info.status = QStringLiteral("establishing_after_reset");
            info.recommendation = QStringLiteral(
                "A significant pressure drop was detected (likely descale or steam-wand clean). "
                "Collecting sessions to calibrate against the freshly-clean baseline. "
                "%1 of %2 sessions logged.")
                .arg(info.sessionCount).arg(total);
            break;
        case SteamHealthTracker::EstablishingInitial:
            info.status = QStringLiteral("establishing_baseline");
            info.recommendation = QStringLiteral(
                "Establishing initial baseline. %1 of %2 sessions logged — "
                "trend detection begins once the window is full.")
                .arg(info.sessionCount).arg(total);
            break;
        case SteamHealthTracker::Empty:
        default:
            info.status = QStringLiteral("insufficient_data");
            info.recommendation = QStringLiteral(
                "No steam sessions recorded yet. At least %1 sessions are needed to establish a baseline.")
                .arg(total);
            break;
        }
        return info;
    }

    double pressureRange = tracker->pressureThreshold() - tracker->baselinePressure();
    info.pressureProgress = pressureRange > 0
        ? qBound(0.0, (tracker->currentPressure() - tracker->baselinePressure()) / pressureRange, 1.0)
        : 0.0;
    double tempRange = tracker->temperatureThreshold() - tracker->baselineTemperature();
    info.temperatureProgress = tempRange > 0
        ? qBound(0.0, (tracker->currentTemperature() - tracker->baselineTemperature()) / tempRange, 1.0)
        : 0.0;

    double warnThreshold = tracker->trendProgressThreshold();
    double monitorThreshold = warnThreshold / 2.0;
    double maxProgress = qMax(info.pressureProgress, info.temperatureProgress);
    if (maxProgress >= warnThreshold) {
        info.status = QStringLiteral("warning");
        info.recommendation = QStringLiteral(
            "Significant steam-flow restriction detected — likely milk residue in the steam tip or scale buildup. "
            "Start with a steam-tip soak in a milk cleaner (Rinza/Cafiza); if pressure doesn't recover, descaling is likely needed.");
    } else if (maxProgress >= monitorThreshold) {
        info.status = QStringLiteral("monitor");
        info.recommendation = QStringLiteral(
            "Steam pressure or temperature is rising — likely milk residue in the steam tip or scale buildup. "
            "Try a steam-tip soak in a milk cleaner first; if the trend persists, consider descaling.");
    } else {
        info.status = QStringLiteral("healthy");
        info.recommendation = QStringLiteral("Steam system is clean — no flow restriction detected");
    }
    return info;
}

static void addMilkTemperature(QJsonObject& result, const DE1Device& device)
{
    const std::optional<double> celsius = device.milkTemperature();
    result["milkProbePresent"] = celsius.has_value();
    if (celsius) result["milkTemperatureC"] = *celsius;
}

static QJsonObject cupWarmerJson(const CupWarmer& warmer)
{
    // Null where the machine has not reported it, or holds no target.
    const QVariantMap shown = warmer.snapshot();
    const auto value = [&shown](const char* key) {
        return QJsonValue::fromVariant(shown.value(QLatin1String(key)));
    };
    return {{"on", value("on")}, {"plateTemperatureC", value("plateC")}, {"fault", value("fault")},
            {"targetTemperatureC", warmer.state().targetC.value_or(0) > 0
                                       ? QJsonValue(warmer.targetC()) : QJsonValue(QJsonValue::Null)},
            {"plateReadSecondsAgo", warmer.plateReadSecondsAgo()
                                        ? QJsonValue(*warmer.plateReadSecondsAgo()) : QJsonValue(QJsonValue::Null)}};
}

static McpToolAction cupWarmerAction(CupWarmer* warmer, const QString& action,
                                     const QString& argument, QJsonValue::Type type,
                                     const QString& featureArgument)
{
    return McpRegistryHelpers::asyncAction(action, "control",
        [warmer, action, argument, type, featureArgument](
            const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!warmer || !warmer->offered()) {
                respond({{"error", "The connected machine has no cup warmer"}});
                return;
            }
            const QJsonValue value = args.value(argument);
            if (value.type() != type) {
                respond({{"error", QStringLiteral("action=%1 needs %2").arg(action, argument)}});
                return;
            }
            warmer->run(action, {{featureArgument, value.toVariant()}},
                        [warmer, respond](const QString& refused) {
                QJsonObject result = cupWarmerJson(*warmer);
                if (refused.isEmpty()) result["success"] = true;
                else result["error"] = "The machine did not take the change; its values are shown";
                respond(result);
            });
        });
}

void registerMachineTools(McpToolRegistry* registry, DE1Device* device,
                          MachineState* machineState, MainController* mainController,
                          ProfileManager* profileManager, CupWarmer* cupWarmer)
{
    registry->registerTool(
        "machine_get_state",
        "Get current machine state: phase, connection status, readiness, heating, water level, "
        "firmware version, and live shot scalars. `phase` is the canonical state field — one of "
        "Disconnected | Sleep | Idle | Heating | Ready | EspressoPreheating | Preinfusion | "
        "Pouring | Ending | Steaming | HotWater | Flushing | Refill | Descaling | Cleaning | "
        "Transport | SteamPurge | PistonPurge. "
        "Platform/OS info has moved to app_get_info to keep poll responses small.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [device, machineState, profileManager, mainController, cupWarmer](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            auto now = QDateTime::currentDateTime();
            result["currentDateTime"] = now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODate);
            if (profileManager) {
                result["activeProfile"] = profileManager->currentProfileName();
                // Use profileManager as authoritative source — it checks brew-by-ratio override first
                result["targetWeightG"] = profileManager->targetWeight();
            }
            if (machineState) {
                result["phase"] = machineState->phaseString();
                result["isHeating"] = machineState->isHeating();
                result["isReady"] = machineState->isReady();
                result["isFlowing"] = machineState->isFlowing();
                result["shotTimeSec"] = machineState->shotTime();
                result["targetVolumeMl"] = machineState->targetVolume();
                result["scaleWeightG"] = machineState->scaleWeight();
            }
            if (device) {
                result["connected"] = device->isConnected();
                result["waterLevelMl"] = device->waterLevelMl();
                result["waterLevelMm"] = device->waterLevelMm();
                result["firmwareVersion"] = device->firmwareVersion();
                result["isHeadless"] = device->isHeadless();
                result["pressureBar"] = device->pressure();
                result["temperatureC"] = device->temperature();
                result["steamTemperatureC"] = device->steamTemperature();
                addMilkTemperature(result, *device);
            }

            if (cupWarmer && cupWarmer->offered()) {
                // Not announced by the machine, so the next call has it if this one does not.
                cupWarmer->refresh();
                result["cupWarmer"] = cupWarmerJson(*cupWarmer);
            }

            // Per MCP 2025-06-18: link the result to the canonical resource so
            // subscribing clients see updates flow through decenza://machine/state.
            QJsonObject link;
            link["uri"] = QStringLiteral("decenza://machine/state");
            link["title"] = QStringLiteral("Machine State");
            link["mimeType"] = "application/json";
            result["_resourceLinks"] = QJsonArray{ link };

            if (mainController) {
                auto info = computeSteamHealth(mainController->steamHealthTracker());
                if (info.hasData && info.status != QStringLiteral("healthy")) {
                    QJsonObject sh;
                    sh["sessionCount"] = info.sessionCount;
                    sh["pressureRestrictionProgress0to1"] = info.pressureProgress;
                    sh["temperatureRestrictionProgress0to1"] = info.temperatureProgress;
                    sh["status"] = info.status;
                    sh["recommendation"] = info.recommendation;
                    result["steamHealth"] = sh;
                }
            }

            return result;
        },
        "read", McpTierCore);

    registry->registerActionTool(
        "cup_warmer",
        "The cup warmer on machines that have one: action=switch turns it on or off, action=target "
        "sets its temperature. It heats only while the machine is awake and idle. "
        "machine_get_state shows it as cupWarmer, and reads the plate again for the next call: ask "
        "twice if plateReadSecondsAgo is high.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"on", QJsonObject{{"type", "boolean"}, {"description", "switch: true to warm cups"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", CupWarmer::kMinC},
                {"maximum", CupWarmer::kMaxC}, {"description", "target: plate temperature"}}},
            {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
        }}},
        {cupWarmerAction(cupWarmer, "switch", "on", QJsonValue::Bool, "on"),
         cupWarmerAction(cupWarmer, "target", "temperatureC", QJsonValue::Double, "celsius")},
        McpTierNiche);

    // Separate from machine_get_state so polling loops don't
    // re-ship ~10 unchanging fields per response (#988).
    registry->registerTool(
        "app_get_info",
        "Get app and device info: appVersion, buildNumber, qtVersion, OS, kernel, "
        "architecture, deviceModel, screen size/DPI, devicePixelRatio. buildNumber is "
        "what identifies a build — one appVersion can ship many. Diagnostics-grade — "
        "call once per session, not every poll.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [](const QJsonObject&) -> QJsonObject {
            QJsonObject platform;
            platform["appVersion"] = QString(VERSION_STRING);
            // appVersion alone does not identify a build: v2.0.4 shipped three times
            // (3552, 3553, 3554) with materially different code, since pre-releases
            // are re-cut against a rolling version.
            platform["buildNumber"] = versionCode();
            platform["qtVersion"] = QString(qVersion());
            platform["os"] = QSysInfo::prettyProductName().simplified();
            platform["osType"] = QSysInfo::productType();
            platform["osVersion"] = QSysInfo::productVersion();
            platform["kernelType"] = QSysInfo::kernelType();
            platform["kernelVersion"] = QSysInfo::kernelVersion();
            platform["architecture"] = QSysInfo::currentCpuArchitecture();
            platform["deviceModel"] = QSysInfo::machineHostName();
#ifdef Q_OS_ANDROID
            {
                const DeviceInfo::AndroidBuild build = DeviceInfo::androidBuild();
                platform["androidSdkVersion"] = build.sdkInt;
                if (!build.model.isEmpty())
                    platform["deviceModel"] = build.model;
                if (!build.manufacturer.isEmpty())
                    platform["manufacturer"] = build.manufacturer;
            }
#endif
#ifdef Q_OS_IOS
            platform["osType"] = "ios";
#endif
            if (auto* screen = QGuiApplication::primaryScreen()) {
                platform["screenSize"] = QString("%1x%2")
                    .arg(screen->size().width()).arg(screen->size().height());
                platform["screenPhysicalSize"] = QString("%1x%2")
                    .arg(screen->physicalSize().width(), 0, 'f', 1)
                    .arg(screen->physicalSize().height(), 0, 'f', 1);
                platform["screenDpi"] = screen->physicalDotsPerInch();
                platform["devicePixelRatio"] = screen->devicePixelRatio();
            }
            return platform;
        },
        "read", McpTierNiche);

    registry->registerTool(
        "machine_get_telemetry",
        "Get live telemetry: pressure, flow, temperature, weight, goal values. During a shot, also returns time-series data so far.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [device, machineState, mainController](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (device) {
                result["pressureBar"] = device->pressure();
                result["flowMlPerSec"] = device->flow();
                result["temperatureC"] = device->temperature();
                result["mixTemperatureC"] = device->mixTemperature();
                result["steamTemperatureC"] = device->steamTemperature();
                addMilkTemperature(result, *device);
                result["goalPressureBar"] = device->goalPressure();
                result["goalFlowMlPerSec"] = device->goalFlow();
                result["goalTemperatureC"] = device->goalTemperature();
            }
            if (machineState) {
                result["scaleWeightG"] = machineState->scaleWeight();
                result["scaleFlowRateMlPerSec"] = machineState->scaleFlowRate();
                result["shotTimeSec"] = machineState->shotTime();
            }

            QJsonObject link;
            link["uri"] = QStringLiteral("decenza://machine/telemetry");
            link["title"] = QStringLiteral("Machine Telemetry");
            link["mimeType"] = "application/json";
            result["_resourceLinks"] = QJsonArray{ link };

            if (mainController && machineState && machineState->isFlowing()) {
                auto* model = mainController->shotDataModel();
                if (model) {
                    auto pointsToArray = [](const QVector<QPointF>& points) -> QJsonArray {
                        QJsonArray arr;
                        for (const auto& p : points) {
                            QJsonArray pt;
                            pt.append(p.x());
                            pt.append(p.y());
                            arr.append(pt);
                        }
                        return arr;
                    };
                    result["pressureData"] = pointsToArray(model->pressureData());
                    result["flowData"] = pointsToArray(model->flowData());
                    result["temperatureData"] = pointsToArray(model->temperatureData());
                    result["weightData"] = pointsToArray(model->weightData());
                }
            }
            return result;
        },
        "read", McpTierCore);

    registry->registerTool(
        "steam_get_health",
        "Get detailed steam system health: baseline and current pressure/temperature, "
        "flow-restriction progress toward warn thresholds, status, and recommendation. "
        "Rising pressure/temperature can indicate milk residue in the steam tip or scale buildup "
        "(the tool cannot distinguish the two — recommendations cover both). "
        "Use this when the user asks about steam health, steam wand cleaning, or descaling.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [mainController](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            auto* tracker = mainController ? mainController->steamHealthTracker() : nullptr;
            if (!tracker) {
                // Distinct from `hasData: false` (tracker present, no sessions
                // yet): that is "ask again after you steam", this is "this app
                // cannot answer". Without it `status` would come out as "".
                result["error"] = "Steam health tracker not available";
                return result;
            }
            auto info = computeSteamHealth(tracker);

            result["hasData"] = info.hasData;
            result["sessionCount"] = info.sessionCount;
            result["status"] = info.status;
            result["recommendation"] = info.recommendation;

            result["baselinePressureBar"] = tracker->baselinePressure();
            result["currentPressureBar"] = tracker->currentPressure();
            result["pressureThresholdBar"] = tracker->pressureThreshold();
            result["baselineTemperatureC"] = tracker->baselineTemperature();
            result["currentTemperatureC"] = tracker->currentTemperature();
            result["temperatureThresholdC"] = tracker->temperatureThreshold();

            if (info.hasData) {
                result["pressureRestrictionProgress0to1"] = info.pressureProgress;
                result["temperatureRestrictionProgress0to1"] = info.temperatureProgress;
                result["warnThresholdProgress0to1"] = tracker->trendProgressThreshold();
            }

            return result;
        },
        "read", McpTierNiche);
}
