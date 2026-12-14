#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../ble/blemanager.h"
#include "../ble/de1device.h"
#include "../network/mdnsresolver.h"

#include <QJsonObject>
#include <QJsonArray>
#include <QMetaObject>
#include <QDateTime>

void registerDeviceTools(McpToolRegistry* registry, BLEManager* bleManager, DE1Device* device)
{
    registry->registerTool(
        "devices_list",
        "List discovered BLE devices (DE1 machines and scales found during scanning)",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            QVariantList devices = bleManager->discoveredDevices();
            QJsonArray devArr;
            for (const QVariant& v : devices) {
                QVariantMap dm = v.toMap();
                QJsonObject dev;
                dev["address"] = dm["address"].toString();
                dev["name"] = dm["name"].toString();
                dev["type"] = dm["type"].toString();
                dev["rssi"] = dm["rssi"].toInt();
                devArr.append(dev);
            }
            result["devices"] = devArr;
            result["count"] = devArr.size();
            return result;
        },
        "read");

    registry->registerTool(
        "devices_scan",
        "Start scanning for BLE devices (DE1 machines and scales). Results appear in devices_list after a few seconds.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            QMetaObject::invokeMethod(bleManager, "startScan", Qt::QueuedConnection);
            result["success"] = true;
            result["message"] = "BLE scan started. Call devices_list after a few seconds to see results.";
            return result;
        },
        "control");

    // devices_wifi: a diagnostic pair, two verbs always used together.
    const QVector<McpToolAction> wifiActions{
        McpRegistryHelpers::syncAction("browse", "control",
        [bleManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            const QString backend = args.value("backend").toString(QStringLiteral("auto")).toLower();
            if (backend == QStringLiteral("bonjour"))
                MdnsResolver::setBrowseBackend(MdnsResolver::BrowseBackend::Bonjour);
            else if (backend == QStringLiteral("mjansson"))
                MdnsResolver::setBrowseBackend(MdnsResolver::BrowseBackend::Mjansson);
            else
                MdnsResolver::setBrowseBackend(MdnsResolver::BrowseBackend::Auto);

            // The hostname half, selected separately: a firmware that answers a
            // DNS-SD browse can still ignore a bare A query.
            const QString resolver = args.value("resolver").toString(QStringLiteral("auto")).toLower();
#ifdef Q_OS_ANDROID
            if (resolver == QStringLiteral("system")) {
                // Refused, unlike `backend` (only one is compiled on Android):
                // this setting is process-wide and sticky, and Android's
                // getaddrinfo returns NXDOMAIN for every ".local" name.
                result["error"] = "resolver=system is refused on Android: its getaddrinfo "
                                  "returns NXDOMAIN for .local, so this would disable "
                                  "hostname discovery for the rest of the session. Use "
                                  "resolver=mjansson (the default here), or run the "
                                  "comparison on a desktop build.";
                result["resolverActive"] = MdnsResolver::activeHostnameResolverName();
                return result;
            }
#endif
            if (resolver == QStringLiteral("system"))
                MdnsResolver::setHostnameResolver(MdnsResolver::HostnameResolver::System);
            else if (resolver == QStringLiteral("mjansson"))
                MdnsResolver::setHostnameResolver(MdnsResolver::HostnameResolver::Mjansson);
            else
                MdnsResolver::setHostnameResolver(MdnsResolver::HostnameResolver::Auto);

            // The source port our queries go out from, which changes what the
            // RESPONDER must do: a query from 5353 is answered by multicast, one
            // from an ephemeral port by unicast. See MdnsResolver::QueryPort.
            const QString queryPort = args.value("queryPort").toString(QStringLiteral("auto")).toLower();
            if (queryPort == QStringLiteral("mdns"))
                MdnsResolver::setQueryPort(MdnsResolver::QueryPort::Mdns);
            else if (queryPort == QStringLiteral("ephemeral"))
                MdnsResolver::setQueryPort(MdnsResolver::QueryPort::Ephemeral);
            else
                MdnsResolver::setQueryPort(MdnsResolver::QueryPort::Auto);

            const int timeoutMs = args.value("timeoutMs").toInt(8000);
            QMetaObject::invokeMethod(bleManager, "browseWifiScales",
                Qt::QueuedConnection, Q_ARG(int, timeoutMs));

            result["success"] = true;
            result["backendRequested"] = backend;
            result["backendActive"] = MdnsResolver::activeBrowseBackendName();
            result["resolverRequested"] = resolver;
            result["resolverActive"] = MdnsResolver::activeHostnameResolverName();
            // The policy, not the outcome: the bound port is per call, logged as
            // srcPort=.
            result["queryPortRequested"] = MdnsResolver::queryPortName();
            result["timeoutMs"] = timeoutMs;
            result["message"] = QString("WiFi discovery started using the %1 browse backend and the "
                                        "%2 hostname resolver. Call action=results after about %3 seconds.")
                                    .arg(MdnsResolver::activeBrowseBackendName(),
                                         MdnsResolver::activeHostnameResolverName())
                                    .arg((timeoutMs / 1000) + 1);
            return result;
        }),
        McpRegistryHelpers::syncAction("results", "read",
        [bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            QJsonArray arr;
            const QVariantList results = bleManager->wifiScaleResults();
            for (const QVariant& v : results) {
                const QVariantMap m = v.toMap();
                QJsonObject o;
                o["instanceName"] = m["instanceName"].toString();
                o["mdnsName"] = m["mdnsName"].toString();
                o["hostname"] = m["hostname"].toString();
                o["address"] = m["address"].toString();
                o["port"] = m["port"].toInt();
                o["path"] = m["path"].toString();
                o["firmwareVersion"] = m["firmwareVersion"].toString();
                o["foundBy"] = m["foundBy"].toString();
                arr.append(o);
            }
            result["results"] = arr;
            result["count"] = arr.size();
            result["backendActive"] = MdnsResolver::activeBrowseBackendName();
            // Beside the results too: browse and results may be minutes apart.
            result["resolverActive"] = MdnsResolver::activeHostnameResolverName();
            result["queryPortRequested"] = MdnsResolver::queryPortName();
            // False means the transport could not run (no backend, socket
            // refused, Local Network denied), not a LAN with no scales.
            result["browseRan"] = bleManager->lastWifiBrowseRan();
            result["fallbackProbeRan"] = bleManager->lastWifiProbeRan();
            return result;
        }),
    };

    registry->registerActionTool(
        "devices_wifi",
        "WiFi scale discovery, without a BLE scan. action=browse runs DNS-SD for "
        "_decentscale._tcp plus the hds/hds-2/hds-3 A-record fallback; action=results reads what "
        "the last browse found, with the DNS-SD detail the device list flattens away. Wait a few "
        "seconds between the two. Backends, timeouts and the browseRan/fallbackProbeRan flags: "
        "get_agent_file topic \"devices_wifi\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"backend", QJsonObject{
                    {"type", "string"},
                    {"enum", QJsonArray{"auto", "bonjour", "mjansson"}},
                    {"description", "browse only: which mDNS implementation to use. 'auto' is what ships; 'bonjour' is Apple-only"}}},
                {"resolver", QJsonObject{
                    {"type", "string"},
                    {"enum", QJsonArray{"auto", "system", "mjansson"}},
                    {"description", "browse only: what resolves hds.local. 'auto' ships; 'mjansson' runs Android's path on desktop; 'system' errors there"}}},
                {"queryPort", QJsonObject{
                    {"type", "string"},
                    {"enum", QJsonArray{"auto", "mdns", "ephemeral"}},
                    {"description", "browse only: our query source port. 'mdns' (5353) gets multicast answers; 'ephemeral' forces unicast"}}},
                {"timeoutMs", QJsonObject{
                    {"type", "integer"},
                    {"description", "browse only: how long to browse, in milliseconds (default 8000)"}}}
            }}
        },
        wifiActions);

    registry->registerTool(
        "devices_connect_scale",
        "Connect to a scale by its BLE address. Use devices_list to find available scales.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"address", QJsonObject{{"type", "string"}, {"description", "BLE address of the scale to connect"}}}
            }},
            {"required", QJsonArray{"address"}}
        },
        [bleManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            QString address = args["address"].toString();
            if (address.isEmpty()) {
                result["error"] = "address is required";
                return result;
            }
            QMetaObject::invokeMethod(bleManager, "connectToScale",
                Qt::QueuedConnection, Q_ARG(QString, address));
            result["success"] = true;
            result["message"] = "Connecting to scale at " + address;
            return result;
        },
        "control");

    registry->registerTool(
        "devices_connection_status",
        "Get connection status of the DE1 machine and scale, including the "
        "in-memory (app-run) scale connection-priority dual-HIGH backoff state",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [device, bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (device) {
                result["machineConnected"] = device->isConnected();
                result["machineAddress"] = device->isConnected() ? "connected" : "disconnected";
            }
            result["bleAvailable"] = bleManager != nullptr;

            // Persisted, epoch-scoped: a same-epoch restart rehydrates it; a deliberate
            // epoch bump, or devices_reset_scale_priority, re-detects from scratch.
            QJsonObject sp;
            const bool latched = bleManager && bleManager->scaleSkipHighPriority();
            sp["scaleLinkPriority"] = latched ? "balanced" : "high";
            sp["latchedToBalanced"] = latched;
            // "Not suppressed by the latch" — arming also needs a scale
            // connected at HIGH.
            sp["detectionActive"] = !latched;
            sp["persisted"] = true;
            sp["persistenceScope"] = "epoch";
            sp["detectionEpoch"] = BLEManager::kBleDetectionEpoch;
            if (latched) {
                sp["triggerKind"] = bleManager->scaleSkipHighTriggerKind();
                // Diagnostic ONLY (the epoch is the rehydrate gate). A legacy or
                // pre-build record has buildCode 0, reported as an explicit
                // string rather than a missing field.
                const int byBuild = bleManager->scaleSkipHighBuildCode();
                if (byBuild > 0)
                    sp["classifiedByBuildCode"] = byBuild;
                else
                    sp["classifiedByBuildCode"] =
                        QStringLiteral("unknown (legacy / migrated / pre-buildcode)");
                const QDateTime setT = bleManager->scaleSkipHighSetTime();
                const QDateTime appStart = bleManager->appStartTime();
                if (setT.isValid()) {
                    sp["latchedAtIso8601"] =
                        setT.toOffsetFromUtc(setT.offsetFromUtc()).toString(Qt::ISODate);
                }
                if (setT.isValid() && appStart.isValid()) {
                    // A persisted latch predates this run, so the offset is negative.
                    const qint64 s = appStart.secsTo(setT);
                    if (s >= 0) {
                        sp["elapsedSinceAppStartSec"] = static_cast<double>(s);
                        sp["elapsedSinceAppStartHuman"] =
                            QStringLiteral("%1 min %2 s after app start")
                                .arg(s / 60).arg(s % 60);
                    } else {
                        sp["elapsedSinceAppStartHuman"] =
                            QStringLiteral("before this app run (restored from an earlier run)");
                    }
                }
            }
            // The event list is empty unless observe mode has fired.
            if (bleManager) {
                sp["backoffMode"] = BLEManager::backoffModeToString(
                    bleManager->backoffMode());
                QJsonArray events;
                const auto recent = bleManager->recentObserveEvents();
                for (const auto& e : recent) {
                    QJsonObject ev;
                    ev["kind"] = e.kind;                 // wouldBackoff | recovered
                    ev["triggerKind"] = e.triggerKind;
                    if (e.time.isValid()) {
                        ev["timeIso8601"] = e.time
                            .toOffsetFromUtc(e.time.offsetFromUtc())
                            .toString(Qt::ISODate);
                    }
                    if (e.kind == QLatin1String("recovered"))
                        ev["gapSec"] = e.durationSec;
                    else
                        ev["stallSec"] = e.durationSec;
                    events.append(ev);
                }
                sp["recentObserveEvents"] = events;  // most-recent-first
            }

            result["scaleConnectionPriority"] = sp;
            return result;
        },
        "read");

    // The only operator path to clear the dual-HIGH backoff latch; there is
    // intentionally no UI.
    registry->registerTool(
        "devices_reset_scale_priority",
        "Reset (clear) the scale connection-priority dual-HIGH backoff latch — "
        "both the in-memory latch and the persisted (epoch-scoped) record. The "
        "reset is durable: an app restart will NOT re-apply it. After "
        "reset, the next scale (re)connect requests HIGH and re-enters "
        "detection from scratch (as if the device were seen for the first "
        "time). Eventually-consistent: it does NOT tear down a "
        "currently-connected scale. Use to recover from a false-positive or to "
        "re-test a device.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"confirmed", QJsonObject{{"type", "boolean"},
                {"description", "Set to true after the user confirms this action in chat"}}}
        }}},
        [bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            const bool wasLatched = bleManager->scaleSkipHighPriority();
            // Queued to the BLEManager thread, so reported as accepted, not done.
            QMetaObject::invokeMethod(bleManager, [bleManager]() {
                bleManager->clearScaleSkipHighPriority();
            }, Qt::QueuedConnection);
            result["accepted"] = true;
            result["wasLatched"] = wasLatched;
            result["appliesOnNextReconnect"] = true;
            result["message"] = wasLatched
                ? "Scale connection-priority latch clear was queued. It applies "
                  "on the next scale (re)connect (eventually-consistent — the "
                  "current connection is NOT torn down; this response does not "
                  "assert the clear has executed yet)."
                : "Scale connection-priority latch was already clear; clear "
                  "still queued as a no-op, nothing will change.";
            return result;
        },
        "control");

    // Same queued, accepted-not-applied contract as devices_reset_scale_priority
    // (OpenSpec scale-priority-backoff-observe-mode).
    registry->registerTool(
        "devices_set_scale_priority_mode",
        "Set the scale connection-priority backoff policy. 'enforce' (default) latches the link to "
        "BALANCED and reconnects on a detected stall cluster; 'observe' detects and logs without "
        "acting, so the backoff can be evaluated on a production build. The mode persists across "
        "restarts and upgrades until changed, and the write is eventually consistent. Full "
        "semantics: get_agent_file topic \"devices_set_scale_priority_mode\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"mode", QJsonObject{{"type", "string"},
                {"enum", QJsonArray{"enforce", "observe"}},
                {"description", "enforce = normal backoff; observe = "
                                "detect-and-log-only, link forced HIGH"}}},
            {"confirmed", QJsonObject{{"type", "boolean"},
                {"description", "Set to true after the user confirms this action in chat"}}}
        }}, {"required", QJsonArray{"mode"}}},
        [bleManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            const QString mode = args.value("mode").toString();
            if (mode != QLatin1String("enforce") &&
                mode != QLatin1String("observe")) {
                result["error"] = "Invalid mode: must be \"enforce\" or "
                                  "\"observe\" (mode unchanged)";
                return result;
            }
            // Do NOT check `confirmed` here: McpServer strips the key before
            // any handler runs and owns confirmation via needsChatConfirmation(),
            // so a handler-side check makes the tool uninvokable (shipped that
            // way in PR Kulitorum/Decenza#1219).
            const QString prev = BLEManager::backoffModeToString(
                bleManager->backoffMode());
            const auto target = BLEManager::backoffModeFromString(mode);
            QMetaObject::invokeMethod(bleManager, [bleManager, target]() {
                bleManager->setBackoffMode(target);
            }, Qt::QueuedConnection);
            result["accepted"] = true;
            result["previousMode"] = prev;
            result["mode"] = mode;
            result["appliesOnNextReconnect"] = true;
            result["message"] = QStringLiteral(
                "Backoff policy mode change to \"%1\" (was \"%2\") was queued. "
                "It is applied + persisted on the BLE-manager thread (this "
                "response does not assert the write has completed); once "
                "written it survives restarts/build upgrades. %3 "
                "Eventually-consistent: this does NOT tear down the current "
                "scale connection — force a scale reconnect (toggle the scale "
                "or restart the app) for it to take effect.")
                .arg(mode, prev,
                     mode == QLatin1String("observe")
                       ? QStringLiteral("On the next scale reconnect the link "
                           "is forced HIGH and detection logs only (no latch, "
                           "no disconnect).")
                       : QStringLiteral("On the next scale reconnect the "
                           "normal dual-HIGH backoff resumes and any persisted "
                           "latch is honoured again."));
            return result;
        },
        "control");

    registry->registerTool(
        "devices_connect_de1",
        "Connect to a DE1 machine by its BLE address. Use devices_list to find available machines.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"address", QJsonObject{{"type", "string"}, {"description", "BLE address of the DE1 to connect"}}}
            }},
            {"required", QJsonArray{"address"}}
        },
        [device](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!device) {
                result["error"] = "DE1 device not available";
                return result;
            }
            QString address = args["address"].toString();
            if (address.isEmpty()) {
                result["error"] = "address is required";
                return result;
            }
            if (device->isConnected()) {
                // Success, distinguishable from a connection this call started.
                // Whether the connected machine is the one asked for is NOT
                // answered: DE1Device exposes no address getter, and
                // devices_connection_status's `machineAddress` carries only
                // "connected" or "disconnected".
                result["success"] = true;
                result["alreadyConnected"] = true;
                result["requestedAddress"] = address;
                result["message"] = "Already connected to a DE1 machine";
                return result;
            }
            QMetaObject::invokeMethod(device, "connectToDevice",
                Qt::QueuedConnection, Q_ARG(QString, address));
            result["success"] = true;
            result["alreadyConnected"] = false;
            result["requestedAddress"] = address;
            result["message"] = "Connecting to DE1 at " + address;
            return result;
        },
        "control");

    registry->registerTool(
        "devices_disconnect_scale",
        "Disconnect and forget the currently connected BLE scale. "
        "The scale will need to be re-selected via devices_connect_scale.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
        }}},
        [bleManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!bleManager) {
                result["error"] = "BLE manager not available";
                return result;
            }
            bleManager->clearSavedScale();
            result["success"] = true;
            result["message"] = "Scale disconnected and forgotten";
            return result;
        },
        "control");
}
