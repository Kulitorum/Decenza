// MCP tools for the machine: `machine` makes thin calls to the services the app's screens use, and
// `machine_status` reads it.

#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../ble/de1device.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../machine/features/cupwarmer.h"
#include "../machine/machinestate.h"
#include "../machine/steamhealthtracker.h"
#include "../models/shotdatamodel.h"
#include "rep_calibrationservice_source.h"
#include "rep_machinecontrolservice_source.h"
#include "rep_machinefeaturesservice_source.h"
#include "rep_profileservice_source.h"
#include "rep_recipecontextservice_source.h"
#include "rep_steamservice_source.h"

#include <QDateTime>
#include <QJsonArray>

namespace {

QJsonObject resourceLink(const QString& name, const QString& title)
{
    return {{"uri", QStringLiteral("decenza://machine/") + name}, {"title", title}, {"mimeType", "application/json"}};
}

// How a feature's values read to an AI: the unit in the name, and local time.
QJsonObject featureJson(const McpServices& services, const QString& feature)
{
    static const QHash<QString, QString> kNames{
        {"plateC", "plateTemperatureC"}, {"targetC", "targetTemperatureC"}, {"leadMinutes", "warmAheadMinutes"}};
    static const QSet<QString> kOmitted{"minC", "maxC", "maxLeadMinutes", "known"};
    const QVariantMap shown = services.machineFeatures->snapshot().value(feature).toMap();
    QJsonObject o;
    for (auto it = shown.cbegin(); it != shown.cend(); ++it) {
        if (kOmitted.contains(it.key()))
            continue;
        o[kNames.value(it.key(), it.key())] = it->typeId() == QMetaType::QDateTime
            ? QJsonValue(mcpLocalTime(it->toDateTime())) : QJsonValue::fromVariant(*it);
    }
    return o;
}

QJsonObject steamHealth(const McpServices& services)
{
    const QVariantMap health = services.calibration->snapshot();
    const auto number = [&](const char* key) { return health.value(QLatin1String(key)).toDouble(); };
    const int sessions = health.value("steamSessionCount").toInt(), needed = health.value("steamMinSessionsForTrend").toInt();
    QJsonObject o{{"hasData", health.value("steamHasData").toBool()}, {"sessionCount", sessions}};
    if (!o["hasData"].toBool()) {
        const QString collected = QStringLiteral(" %1 of %2 sessions logged.").arg(sessions).arg(needed);
        switch (health.value("steamBaselineState").toInt()) {
        case SteamHealthTracker::EstablishingAfterReset:
            o["status"] = "establishing_after_reset";
            o["recommendation"] = "A significant pressure drop was detected (likely a descale or steam-wand clean), so a "
                                  "new baseline is being collected." + collected;
            break;
        case SteamHealthTracker::EstablishingInitial:
            o["status"] = "establishing_baseline";
            o["recommendation"] = "The first baseline is being collected; trends begin once it is complete." + collected;
            break;
        default:
            o["status"] = "insufficient_data";
            o["recommendation"] = QStringLiteral("No steam sessions recorded yet. %1 are needed for a baseline.").arg(needed);
        }
        return o;
    }
    const double warn = number("steamWarnProgress");
    const double progress = qMax(number("steamPressureProgress"), number("steamTemperatureProgress"));
    o["pressureRestrictionProgress0to1"] = number("steamPressureProgress");
    o["temperatureRestrictionProgress0to1"] = number("steamTemperatureProgress");
    o["warnThresholdProgress0to1"] = warn;
    o["baselinePressureBar"] = number("steamBaselinePressure");
    o["currentPressureBar"] = number("steamCurrentPressure");
    o["pressureThresholdBar"] = number("steamPressureThreshold");
    o["baselineTemperatureC"] = number("steamBaselineTemperature");
    o["currentTemperatureC"] = number("steamCurrentTemperature");
    o["temperatureThresholdC"] = number("steamTemperatureThreshold");
    const QString soak = "Start with a steam-tip soak in a milk cleaner (Rinza/Cafiza); if it does not recover, descale.";
    if (progress >= warn) {
        o["status"] = "warning";
        o["recommendation"] = "Significant steam-flow restriction, likely milk residue in the steam tip or scale buildup. " + soak;
    } else if (progress >= warn / 2) {
        o["status"] = "monitor";
        o["recommendation"] = "Steam pressure or temperature is rising, likely milk residue in the steam tip or scale buildup. " + soak;
    } else {
        o["status"] = "healthy";
        o["recommendation"] = "The steam system is clean; no flow restriction detected.";
    }
    return o;
}

void addMilkTemperature(QJsonObject& result, const DE1Device& device)
{
    const std::optional<double> celsius = device.milkTemperature();
    result["milkProbePresent"] = celsius.has_value();
    if (celsius) result["milkTemperatureC"] = *celsius;
}

using ControlRequest = std::function<QString(QString& operation, QVariantMap& fields)>;

// One machine control operation. `prepare` fills it in from what is selected now, or says why not.
McpToolAction controlAction(const McpServices& services, const QString& action, const QString& done,
                            const ControlRequest& prepare)
{
    return McpRegistryHelpers::asyncAction(action, "control", [=](const QJsonObject&, McpRespond respond) {
        QString operation;
        QVariantMap fields;
        const QString error = services.machineState->phase() == MachineState::Phase::Disconnected
            ? QStringLiteral("Machine not connected") : prepare(operation, fields);
        if (!error.isEmpty()) {
            respond({{"error", error}});
            return;
        }
        mcpMachineControl(services.machineControl, services.machineState->controlContextId(), operation, fields,
                          respond, [=](const QVariantMap&) { respond({{"success", true}, {"message", done}}); });
    });
}

McpToolAction controlAction(const McpServices& services, const QString& action, const QString& done,
                            const QString& operation)
{
    return controlAction(services, action, done, [operation](QString& chosen, QVariantMap&) {
        chosen = operation;
        return QString();
    });
}

// Starts with the selected preset, as the Home screen does.
ControlRequest startWithPreset(const McpServices& services, const QString& operation, const QString& indexField,
                               const QString& selected, const QString& presets)
{
    return [=](QString& chosen, QVariantMap& fields) {
        const QVariantMap preferences = services.recipeContext->preferences();
        const int index = preferences.value(selected).toInt();
        chosen = operation;
        fields = {{indexField, index}, {"expectedPreset", preferences.value(presets).toList().value(index).toMap()}};
        return QString();
    };
}

// An action on something only some machines have: listed and accepted only while this one does.
McpToolAction featureAction(const McpServices& services, const QString& action, const QString& feature,
                            const QString& operation, const QStringList& arguments,
                            const std::function<QVariantMap(const QJsonObject&)>& fields)
{
    MachineFeaturesStateSource* features = services.machineFeatures;
    return McpRegistryHelpers::asyncAction(action, "control", [=](const QJsonObject& args, McpRespond respond) {
        mcpCallService(features, &MachineFeaturesStateSource::operationCompleted,
            [=](const QString& requestId) { features->execute(requestId, feature, operation, fields(args)); },
            [=](const QString&, bool success, const QVariantMap&, const QString& reason) {
                QJsonObject result{{feature, featureJson(services, feature)}};
                if (success) result["success"] = true;
                else result["error"] = QStringLiteral("The machine did not take the change (%1); it holds what is shown").arg(reason);
                respond(result);
            });
    }).needs(arguments).confirm(QStringLiteral("Change the machine's cup warmer or lights"), 2)
        .onlyWhile([=] { return features->snapshot().contains(feature); }, arguments);
}

} // namespace

void registerMachineTools(McpToolRegistry* registry, const McpServices& services)
{
    DE1Device* device = services.device;
    MachineState* machineState = services.machineState;
    MainController* mainController = services.mainController;
    ProfileManager* profileManager = services.profileManager;
    const QVector<McpToolAction> machineActions{
        controlAction(services, "wake", "Wake requested", "wake-machine")
            .confirm(QStringLiteral("Wake the machine from sleep"), 2),
        controlAction(services, "sleep", "Sleep requested", [machineState](QString& operation, QVariantMap&) {
            operation = "sleep-machine";
            return machineState->isOperating() ? QStringLiteral("Cannot sleep while an operation is in progress") : QString();
        }).confirm(QStringLiteral("Put the machine to sleep"), 2),
        controlAction(services, "stop", "Stop requested", [machineState](QString& operation, QVariantMap&) {
            const MachineState::Phase phase = machineState->phase();
            operation = MachineState::isEspressoPhase(phase) ? "stop-espresso"
                : phase == MachineState::Phase::HotWater ? "stop-hot-water"
                : phase == MachineState::Phase::Flushing ? "stop-flush" : "request-idle";
            return machineState->isOperating() ? QString() : QStringLiteral("No operation in progress");
        }).confirm(QStringLiteral("Stop the current operation"), 2),
        controlAction(services, "skip_frame", "Skipped to the next profile step", "skip-frame")
            .confirm(QStringLiteral("Skip to the next profile step"), 2),
        controlAction(services, "skip_drink_step", "The drink's next step is skipped", "skip-drink-step")
            .confirm(QStringLiteral("Skip the drink's next step"), 2),
        controlAction(services, "start_espresso", "Espresso started", [services](QString& operation, QVariantMap& fields) {
            const qint64 recipeId = services.machineControl->selectedRecipeId();
            operation = recipeId > 0 ? "start-recipe" : "start-espresso";
            fields = recipeId > 0 ? QVariantMap{{"recipeId", recipeId}}
                                  : QVariantMap{{"profileFilename", services.profiles->baseProfileName()}};
            return QString();
        }).confirmAtMachine(QStringLiteral("Start pulling an espresso shot")),
        controlAction(services, "start_steam", "Steam started", [services](QString& operation, QVariantMap& fields) {
            const QVariantList pitchers = services.steam->steamPitcherPresets();
            const int index = services.steam->selectedSteamPitcherDisplayIndex();
            operation = "start-steam";
            fields = {{"pitcherIndex", index}, {"expectedPreset", pitchers.value(index).toMap()}};
            return index == pitchers.size() - 1
                ? QStringLiteral("\"Heater off\" is selected; select a steam pitcher with preset first") : QString();
        }).confirmAtMachine(QStringLiteral("Start steaming milk")),
        controlAction(services, "start_hot_water", "Hot water started",
                      startWithPreset(services, "start-hot-water", "waterVesselIndex", "selectedWaterVessel",
                                      "waterVesselPresets"))
            .confirmAtMachine(QStringLiteral("Dispense hot water")),
        controlAction(services, "start_flush", "Flush started",
                      startWithPreset(services, "start-flush", "flushPresetIndex", "selectedFlushPreset", "flushPresets"))
            .confirmAtMachine(QStringLiteral("Flush the group head")),
        controlAction(services, "purge_steam_wand", "Steam wand purge started", "start-steam-purge")
            .confirmAtMachine(QStringLiteral("Purge the steam wand")),
        featureAction(services, "cup_warmer_switch", "cupWarmer", "switch", {"on"},
                      [](const QJsonObject& args) { return QVariantMap{{"on", args["on"].toBool()}}; }),
        featureAction(services, "cup_warmer_temperature", "cupWarmer", "target", {"temperatureC"},
                      [](const QJsonObject& args) { return QVariantMap{{"celsius", args["temperatureC"].toDouble()}}; }),
        featureAction(services, "cup_warmer_warm_ahead", "cupWarmer", "warmAhead", {"warmAheadMinutes"},
                      [](const QJsonObject& args) {
                          const int minutes = args["warmAheadMinutes"].toInt();
                          return QVariantMap{{"on", minutes > 0}, {"minutes", minutes}};
                      }),
        featureAction(services, "light_color", "lights", "save", {"light", "color"},
                      [](const QJsonObject& args) {
                          return QVariantMap{{"light", args["light"].toString()}, {"color", args["color"].toString()}};
                      }),
    };

    registry->registerActionTool(
        "machine",
        "Control the machine: wake, sleep, stop what is running, skip a profile step or a drink's next step, or "
        "start espresso, steam, hot water, a flush or a steam wand purge. A start uses the recipe, profile or "
        "preset selected in the app, and the person confirms it on the machine's screen. Most machines start only "
        "from the button on the group head, so do not offer a start unless asked.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"on", QJsonObject{{"type", "boolean"}, {"description", "cup_warmer_switch; it heats only while the machine is awake and idle"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", CupWarmer::kMinC},
                {"maximum", CupWarmer::kMaxC}, {"description", "cup_warmer_temperature"}}},
            {"warmAheadMinutes", QJsonObject{{"type", "integer"}, {"minimum", 0}, {"maximum", CupWarmer::kMaxLeadMinutes},
                {"description", "cup_warmer_warm_ahead: start before a scheduled wake; 0 = off"}}},
            {"light", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"frontAwake", "rearAwake", "frontAsleep", "rearAsleep"}},
                {"description", "light_color: which light, and while the machine is awake or asleep"}}},
            {"color", QJsonObject{{"type", "string"}, {"description", "light_color: #rrggbb"}}}
        }}},
        machineActions,
        McpTierCore);

    const QVector<McpToolAction> statusActions{
        McpRegistryHelpers::syncAction("state", "read",
            [services, device, machineState, profileManager](const QJsonObject&) {
            QJsonObject result{
                {"currentDateTime", mcpLocalTime(QDateTime::currentDateTime())},
                {"activeProfile", profileManager->currentProfileName()},
                {"targetWeightG", profileManager->targetWeight()},
                {"phase", machineState->phaseString()},
                {"isHeating", machineState->isHeating()},
                {"isReady", machineState->isReady()},
                {"isFlowing", machineState->isFlowing()},
                {"canStartFromApp", services.machineControl->appCanStart()},
                {"shotTimeSec", machineState->shotTime()},
                {"targetVolumeMl", machineState->targetVolume()},
                {"scaleWeightG", machineState->scaleWeight()},
                {"connected", device->isConnected()},
                {"waterLevelMl", device->waterLevelMl()},
                {"waterLevelMm", device->waterLevelMm()},
                {"firmwareVersion", device->firmwareVersion()},
                {"isHeadless", device->isHeadless()},
                {"pressureBar", device->pressure()},
                {"temperatureC", device->temperature()},
                {"steamTemperatureC", device->steamTemperature()},
                {"_resourceLinks", QJsonArray{resourceLink("state", "Machine State")}}};
            addMilkTemperature(result, *device);
            for (const QString& feature : {QStringLiteral("cupWarmer"), QStringLiteral("lights")}) {
                if (!services.machineFeatures->snapshot().contains(feature)) continue;
                result[feature] = featureJson(services, feature);
                services.machineFeatures->poll(feature);  // the next call has what this one reads
            }
            const QJsonObject health = steamHealth(services);
            if (health["status"] == "monitor" || health["status"] == "warning")
                result["steamHealth"] = health;
            return result;
        }),
        McpRegistryHelpers::syncAction("telemetry", "read", [device, machineState, mainController](const QJsonObject&) {
            QJsonObject result{
                {"pressureBar", device->pressure()},
                {"flowMlPerSec", device->flow()},
                {"temperatureC", device->temperature()},
                {"mixTemperatureC", device->mixTemperature()},
                {"steamTemperatureC", device->steamTemperature()},
                {"goalPressureBar", device->goalPressure()},
                {"goalFlowMlPerSec", device->goalFlow()},
                {"goalTemperatureC", device->goalTemperature()},
                {"scaleWeightG", machineState->scaleWeight()},
                {"scaleFlowRateMlPerSec", machineState->scaleFlowRate()},
                {"shotTimeSec", machineState->shotTime()},
                {"_resourceLinks", QJsonArray{resourceLink("telemetry", "Machine Telemetry")}}};
            addMilkTemperature(result, *device);
            if (machineState->isFlowing()) {
                const auto series = [](const QVector<QPointF>& points) {
                    QJsonArray pairs;
                    for (const QPointF& p : points)
                        pairs.append(QJsonArray{p.x(), p.y()});
                    return pairs;
                };
                const ShotDataModel* model = mainController->shotDataModel();
                result["pressureData"] = series(model->pressureData());
                result["flowData"] = series(model->flowData());
                result["temperatureData"] = series(model->temperatureData());
                result["weightData"] = series(model->weightData());
            }
            return result;
        }),
        McpRegistryHelpers::syncAction("steam_health", "read",
                                       [services](const QJsonObject&) { return steamHealth(services); }),
    };

    registry->registerActionTool(
        "machine_status",
        "Read the machine. state: phase (Disconnected, Sleep, Idle, Heating, Ready, EspressoPreheating, "
        "Preinfusion, Pouring, Ending, Steaming, HotWater, Flushing, Refill, Descaling, Cleaning, Transport, "
        "SteamPurge or PistonPurge), readiness, water level and firmware. telemetry: live pressure, flow, "
        "temperature and weight with their goals, and the shot so far while one runs. steam_health: whether the "
        "steam wand needs cleaning or a descale.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        statusActions,
        McpTierCore);
}
