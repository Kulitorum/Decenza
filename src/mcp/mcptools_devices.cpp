// MCP tools for the scale and refractometer, and for finding and connecting devices: thin calls to
// the service behind Settings > Connections. The scale's timer, its link priority and the WiFi
// browse diagnostics have no screen, so those go to the scale and BLEManager directly.

#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../ble/blemanager.h"
#include "../ble/scaledevice.h"
#include "../machine/machinestate.h"
#include "../network/mdnsresolver.h"
#include "rep_machinecontrolservice_source.h"
#include "rep_settingsconnectionsservice_source.h"
#include "rep_shotreviewactions_source.h"

#include <QDateTime>
#include <QJsonArray>

namespace {

QString failureText(const QString& reason)
{
    static const QHash<QString, QString> kTexts{
        {"deviceUnavailable", "No device with that address was found; use action=scan, then status"},
        {"staleScaleList", "That scale is not one of the saved scales in status"},
        {"notPrimary", "Only the scale in use can be forgotten; choose it with use_scale first"},
        {"invalidAddress", "That is not a host name or IP address"},
        {"unavailable", "No scale is connected"}};
    return kTexts.value(reason, QStringLiteral("The request was not accepted (%1)").arg(reason));
}

// One Connections page operation. `arguments` is read when the call is made, for its revisions.
McpToolAction connectionAction(const McpServices& services, const QString& action, const QString& operation,
                               const QString& done, const std::function<QVariantMap(const QJsonObject&)>& arguments)
{
    ConnectionsStateSource* connections = services.connections;
    return McpRegistryHelpers::asyncAction(action, "control", [=](const QJsonObject& args, McpRespond respond) {
        mcpCallService(connections, &ConnectionsStateSource::operationCompleted,
            [=](const QString& requestId) { connections->execute(requestId, operation, arguments(args)); },
            [=](const QString&, bool success, const QVariantMap&, const QString& reason) {
                respond(success ? QJsonObject{{"success", true}, {"message", done}}
                                : QJsonObject{{"error", failureText(reason)}});
            });
    });
}

QVariantMap addressOnly(const QJsonObject& args)
{
    return {{"address", args["address"].toString()}};
}

// The timer slots do nothing on a scale without one, so ask first.
McpToolAction timerAction(MachineState* machineState, const QString& action, void (ScaleDevice::*command)())
{
    return McpRegistryHelpers::syncAction(action, "control", [=](const QJsonObject&) -> QJsonObject {
        ScaleDevice* scale = machineState->scale();
        if (!scale || scale->isFlowScale() || !scale->isConnected())
            return {{"error", "No scale is connected"}};
        if (!scale->supportsTimer())
            return {{"error", QStringLiteral("%1 has no timer the app can control").arg(scale->name())}};
        if (action == "reset_timer" && !scale->hasIndependentTimerReset())
            return {{"error", QStringLiteral("On %1 a reset also starts the timer. Use stop_timer, or start_timer "
                                             "to begin again.").arg(scale->name())}};
        (scale->*command)();
        return {{"success", true}};
    });
}

QJsonObject scalePriority(const BLEManager* ble)
{
    const bool latched = ble->scaleSkipHighPriority();
    QJsonObject o{{"scaleLinkPriority", latched ? "balanced" : "high"},
                  {"latchedToBalanced", latched},
                  {"backoffMode", BLEManager::backoffModeToString(ble->backoffMode())}};
    if (latched) {
        o["triggerKind"] = ble->scaleSkipHighTriggerKind();
        o["latchedAt"] = mcpLocalTime(ble->scaleSkipHighSetTime());
        if (const int build = ble->scaleSkipHighBuildCode(); build > 0)
            o["classifiedByBuildCode"] = build;
    }
    QJsonArray events;
    for (const auto& event : ble->recentObserveEvents())
        events.append(QJsonObject{{"kind", event.kind}, {"triggerKind", event.triggerKind},
                                  {"time", mcpLocalTime(event.time)}, {"durationSec", event.durationSec}});
    o["recentObserveEvents"] = events;
    return o;
}

QJsonObject wifiSelection()
{
    return {{"backendActive", MdnsResolver::activeBrowseBackendName()},
            {"resolverActive", MdnsResolver::activeHostnameResolverName()},
            {"queryPortRequested", MdnsResolver::queryPortName()}};
}

QJsonObject browseWifi(BLEManager* ble, const QJsonObject& args)
{
    using namespace MdnsResolver;
    const QString resolver = args["resolver"].toString();
#ifdef Q_OS_ANDROID
    // The choice lasts until the app restarts, and Android's getaddrinfo finds no ".local" name.
    if (resolver == "system")
        return {{"error", "resolver=system would stop the app finding WiFi scales by name on Android"}};
#endif
    static const QHash<QString, BrowseBackend> kBackends{
        {"bonjour", BrowseBackend::Bonjour}, {"mjansson", BrowseBackend::Mjansson}};
    static const QHash<QString, HostnameResolver> kResolvers{
        {"system", HostnameResolver::System}, {"mjansson", HostnameResolver::Mjansson}};
    static const QHash<QString, QueryPort> kPorts{{"mdns", QueryPort::Mdns}, {"ephemeral", QueryPort::Ephemeral}};
    setBrowseBackend(kBackends.value(args["backend"].toString(), BrowseBackend::Auto));
    setHostnameResolver(kResolvers.value(resolver, HostnameResolver::Auto));
    setQueryPort(kPorts.value(args["queryPort"].toString(), QueryPort::Auto));
    const int timeoutMs = args["timeoutMs"].toInt(8000);
    ble->browseWifiScales(timeoutMs);
    QJsonObject result = wifiSelection();
    result["success"] = true;
    result["message"] = QStringLiteral("Looking for WiFi scales; call wifi_results in %1 seconds").arg(timeoutMs / 1000 + 1);
    return result;
}

} // namespace

void registerDeviceTools(McpToolRegistry* registry, const McpServices& services)
{
    BLEManager* ble = services.bleManager;
    MachineState* machineState = services.machineState;
    ConnectionsStateSource* connections = services.connections;
    const auto noArguments = [](const QJsonObject&) { return QVariantMap(); };

    const QVector<McpToolAction> scaleActions{
        McpRegistryHelpers::syncAction("weight", "read", [machineState, connections](const QJsonObject&) {
            const QVariantMap scale = connections->snapshot().value("scale").toMap();
            return QJsonObject{{"weightG", machineState->scaleWeight()},
                               {"flowRateMlPerSec", machineState->scaleFlowRate()},
                               {"smoothedFlowRateMlPerSec", machineState->smoothedScaleFlowRate()},
                               {"scaleName", scale.value("name").toString()},
                               {"scaleType", scale.value("type").toString()},
                               {"connected", scale.value("connected").toBool()},
                               {"estimatedFromFlow", scale.value("isFlowScale").toBool()}};
        }),
        connectionAction(services, "tare", "tareScale", "Tare sent to the scale", noArguments),
        timerAction(machineState, "start_timer", &ScaleDevice::startTimer),
        timerAction(machineState, "stop_timer", &ScaleDevice::stopTimer),
        timerAction(machineState, "reset_timer", &ScaleDevice::resetTimer),
        McpRegistryHelpers::syncAction("refractometer", "read", [services](const QJsonObject&) {
            const ShotReviewActionStateSource* review = services.shotReview;
            QJsonObject o{{"saved", review->refractometerConfigured()}, {"connected", review->refractometerConnected()}};
            if (o["connected"].toBool()) {
                o["name"] = review->refractometerName();
                o["measuring"] = review->refractometerMeasuring();
                o["tdsPercent"] = review->refractometerTds();
                o["temperatureC"] = review->refractometerTemperature();
            }
            return o;
        }),
    };
    registry->registerActionTool(
        "scale",
        "Read the weight and flow, tare, or run the timer of the connected scale, or read the refractometer's "
        "last measurement. Without a scale the weight is estimated from the machine's flow. The refractometer "
        "connects only while a shot is open for review in the app.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        scaleActions,
        McpTierCore);

    const QVector<McpToolAction> deviceActions{
        McpRegistryHelpers::syncAction("status", "read", [ble, connections](const QJsonObject&) {
            const QVariantMap snapshot = connections->snapshot();
            QJsonObject o;
            for (const char* key : {"bluetoothAvailable", "scanning", "de1", "usb", "scale", "scaleConnecting",
                                    "scaleConnectionFailed", "knownScales", "refractometerConnected",
                                    "savedRefractometerName", "discoveredDevices", "discoveredScales",
                                    "discoveredRefractometers"})
                o[QLatin1String(key)] = QJsonValue::fromVariant(snapshot.value(QLatin1String(key)));
            o["scaleConnectionPriority"] = scalePriority(ble);
            return o;
        }),
        McpRegistryHelpers::asyncAction("scan", "control", [services](const QJsonObject&, McpRespond respond) {
            mcpMachineControl(services.machineControl, QString(), "scan-for-devices", {}, respond,
                              [=](const QVariantMap&) {
                respond({{"success", true}, {"message", "Scanning; call status in a few seconds"}});
            });
        }),
        connectionAction(services, "connect_machine", "connectDe1", "Connecting to the machine", addressOnly)
            .needs({"address"}),
        connectionAction(services, "connect_scale", "connectScale", "Connecting to the scale", addressOnly)
            .needs({"address"}),
        connectionAction(services, "connect_wifi_scale", "connectManualWifi", "Connecting to the scale",
                         [](const QJsonObject& args) {
                             return QVariantMap{{"hostname", args["address"].toString()}};
                         }).needs({"address"}),
        connectionAction(services, "connect_refractometer", "connectRefractometer", "Connecting to the refractometer",
                         addressOnly).needs({"address"}),
        connectionAction(services, "use_scale", "selectPrimaryScale", "Connecting to that saved scale",
                         [connections](const QJsonObject& args) {
            return QVariantMap{{"address", args["address"].toString()},
                               {"expectedRevision", connections->snapshot().value("knownScalesRevision")}};
        }).needs({"address"}),
        connectionAction(services, "forget_scale", "removeScale", "Scale disconnected and forgotten",
                         [connections](const QJsonObject&) {
            const QVariantMap snapshot = connections->snapshot();
            return QVariantMap{{"address", snapshot.value("primaryScaleAddress")},
                               {"expectedRevision", snapshot.value("knownScalesRevision")}};
        }).confirm(QStringLiteral("Disconnect and forget the scale in use")),
        connectionAction(services, "forget_refractometer", "clearRefractometer", "Refractometer forgotten",
                         [connections](const QJsonObject&) {
            return QVariantMap{{"expectedRevision", connections->snapshot().value("refractometerRevision")}};
        }).confirm(QStringLiteral("Disconnect and forget the saved refractometer")),
        McpRegistryHelpers::syncAction("reset_scale_priority", "control", [ble](const QJsonObject&) -> QJsonObject {
            const bool wasLatched = ble->scaleSkipHighPriority();
            ble->clearScaleSkipHighPriority();
            return {{"success", true}, {"wasLatched", wasLatched}, {"appliesOnNextReconnect", true}};
        }).confirm(QStringLiteral("Forget that this scale needs the slower Bluetooth link")),
        McpRegistryHelpers::syncAction("set_scale_priority_mode", "control", [ble](const QJsonObject& args) -> QJsonObject {
            const QString previous = BLEManager::backoffModeToString(ble->backoffMode());
            ble->setBackoffMode(BLEManager::backoffModeFromString(args["mode"].toString()));
            return {{"success", true}, {"previousMode", previous}, {"mode", args["mode"]}, {"appliesOnNextReconnect", true}};
        }).needs({"mode"}).confirm(QStringLiteral("Change how the app handles a scale with a weak Bluetooth link")),
        McpRegistryHelpers::syncAction("browse_wifi", "control",
                                       [ble](const QJsonObject& args) { return browseWifi(ble, args); }),
        McpRegistryHelpers::syncAction("wifi_results", "read", [ble](const QJsonObject&) {
            QJsonObject o = wifiSelection();
            o["results"] = QJsonArray::fromVariantList(ble->wifiScaleResults());
            // False means the search could not run, not that there is no scale.
            o["browseRan"] = ble->lastWifiBrowseRan();
            o["fallbackProbeRan"] = ble->lastWifiProbeRan();
            return o;
        }),
    };
    registry->registerActionTool(
        "devices",
        "Find, connect and forget the machine, scales and refractometer. status lists what is connected, saved "
        "and found; scan looks for Bluetooth devices. browse_wifi and wifi_results diagnose finding a WiFi "
        "scale, and the two scale_priority actions its Bluetooth link: get_agent_file topic \"devices\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"address", QJsonObject{{"type", "string"}, {"description", "Bluetooth address from status; connect_wifi_scale: host name or IP address"}}},
            {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"enforce", "observe"}},
                {"description", "set_scale_priority_mode: observe only logs what enforce would act on"}}},
            {"backend", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "bonjour", "mjansson"}},
                {"description", "browse_wifi: which mDNS code searches"}}},
            {"resolver", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "system", "mjansson"}},
                {"description", "browse_wifi: what looks up the scale's name"}}},
            {"queryPort", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "mdns", "ephemeral"}},
                {"description", "browse_wifi: the port the search is sent from"}}},
            {"timeoutMs", QJsonObject{{"type", "integer"}, {"minimum", 1000}, {"maximum", 60000},
                {"description", "browse_wifi: how long to search (default 8000)"}}}
        }}},
        deviceActions);
}
