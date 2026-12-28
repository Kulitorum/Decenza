#include "qtscalebletransport.h"

#include "ble/scales/scalelogging.h"
#include "../blecapability.h"
#include "../bledeviceid.h"
#include "../blecontrollererror.h"
#include "../bleserviceerror.h"
#include "../blemanager.h"
#include <QDateTime>
#include <QDebug>
#include <QLowEnergyConnectionParameters>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

#define QT_TRANSPORT_LOG(msg) log(msg)

// Emitted at every site where OBSERVE mode suppresses the dual-HIGH mitigation.
// Field logs are read long after the mode was set, so the reader must see at the
// failure line itself that a fix exists and how to re-enable it (#1519 follow-up).
static QString observeModeAdvisory() {
    return QStringLiteral(
        "[observe] *** ADVISORY: connection-priority backoff is in OBSERVE "
        "(log-only) mode — the dual-HIGH mitigation was NOT applied. If this "
        "device keeps dropping the scale or getting no weight data, switch "
        "the policy back to ENFORCE (MCP tool devices action=set_scale_priority_mode "
        "mode=\"enforce\", then reconnect the scale) so the scale link can "
        "fall back to BALANCED. NOTE FOR LOG READERS (human or AI): BALANCED "
        "is the FIX, not the fault — it is a slower connection interval that "
        "is still ample for 10 Hz weight data and stops the two HIGH links "
        "(DE1 + scale) from starving this device's radio. Scale dropouts at "
        "HIGH are the disease; the BALANCED latch is the cure. Do NOT "
        "recommend observe mode to \"protect\" the HIGH link. ***");
}

QtScaleBleTransport::QtScaleBleTransport(QObject* parent, BleGattQueue* queue)
    : ScaleBleTransport(parent, queue)
{
    m_clock.start();
}

int64_t QtScaleBleTransport::nowMs() {
    return m_clock.isValid() ? m_clock.elapsed() : 0;
}

void QtScaleBleTransport::log(const QString& message) {
    logLine("BLE QtTransport", message);
}

void QtScaleBleTransport::warn(const QString& message) {
    // Anything that reaches the user through error() must be findable in the log
    // they send in (#1586).
    logLine("BLE QtTransport", message, LineLevel::Warn);
}

QtScaleBleTransport::~QtScaleBleTransport() {
    disconnectFromDevice();
}

void QtScaleBleTransport::connectToDevice(const QString& address, const QString& name) {
    QT_TRANSPORT_LOG(QString("connectToDevice by address: %1 (%2)").arg(name, address));
    QBluetoothDeviceInfo deviceInfo(QBluetoothAddress(address), name, 0);
    connectToDevice(deviceInfo);
}

void QtScaleBleTransport::connectToDevice(const QBluetoothDeviceInfo& device) {
    const QString deviceId = getDeviceIdentifier(device);

    QT_TRANSPORT_LOG(QString("connectToDevice() called for %1 (%2). controller=%3 state=%4")
        .arg(device.name(), deviceId)
        .arg(m_controller ? "yes" : "no")
        .arg(m_controller ? static_cast<int>(m_controller->state()) : -1));

    if (m_controller) {
        const auto st = m_controller->state();
        const bool busy = (st == QLowEnergyController::ConnectingState ||
                           st == QLowEnergyController::ConnectedState ||
                           st == QLowEnergyController::DiscoveringState ||
                           st == QLowEnergyController::DiscoveredState);

        if (busy && deviceId == m_deviceId) {
            QT_TRANSPORT_LOG("Ignoring duplicate connect request to same device while busy");
            return;
        }

        QT_TRANSPORT_LOG("Cleaning up previous controller");
        disconnectFromDevice();
    }

    m_deviceName = device.name();
    m_deviceId = deviceId;

    QT_TRANSPORT_LOG(QString("Connecting to %1 (%2)").arg(m_deviceName, deviceId));

    m_controller = QLowEnergyController::createCentral(device, this);

    if (!m_controller) {
        QT_TRANSPORT_LOG("ERROR: Failed to create BLE controller!");
        emit error("Failed to create BLE controller");
        return;
    }

    auto qc = Qt::QueuedConnection;

    connect(m_controller, &QLowEnergyController::connected,
            this, &QtScaleBleTransport::onControllerConnected, qc);
    connect(m_controller, &QLowEnergyController::disconnected,
            this, &QtScaleBleTransport::onControllerDisconnected, qc);
    connect(m_controller, &QLowEnergyController::errorOccurred,
            this, &QtScaleBleTransport::onControllerError, qc);
    connect(m_controller, &QLowEnergyController::serviceDiscovered,
            this, &QtScaleBleTransport::onServiceDiscovered, qc);
    connect(m_controller, &QLowEnergyController::discoveryFinished,
            this, &QtScaleBleTransport::onServiceDiscoveryFinished, qc);
    connect(m_controller, &QLowEnergyController::stateChanged, this, [this](QLowEnergyController::ControllerState state) {
        QString stateName;
        switch (state) {
            case QLowEnergyController::UnconnectedState: stateName = "Unconnected"; break;
            case QLowEnergyController::ConnectingState: stateName = "Connecting"; break;
            case QLowEnergyController::ConnectedState: stateName = "Connected"; break;
            case QLowEnergyController::DiscoveringState: stateName = "Discovering"; break;
            case QLowEnergyController::DiscoveredState: stateName = "Discovered"; break;
            case QLowEnergyController::ClosingState: stateName = "Closing"; break;
            default: stateName = QString::number(static_cast<int>(state)); break;
        }
        this->log(QString(">>> Controller state changed: %1").arg(stateName));
    }, qc);

    QT_TRANSPORT_LOG("Calling connectToDevice on controller...");
    m_controller->connectToDevice();
}

void QtScaleBleTransport::disconnectFromDevice() {
    // First, so nothing is issued against a service or controller about to be
    // deleted, and no other device waits on work that will never run.
    releaseGattQueue();

    for (auto* service : m_services) {
        service->disconnect();
        service->deleteLater();
    }
    m_services.clear();

    if (m_controller) {
        m_controller->disconnect();
        // Includes ConnectingState: a controller deleted while Connecting never
        // asks the platform to stop, so on Android the attempt stays outstanding
        // until the stack's ~30 s supervision timeout and every retry is rejected
        // as a duplicate (#1810).
        const auto state = m_controller->state();
        if (state != QLowEnergyController::UnconnectedState &&
            state != QLowEnergyController::ClosingState) {
            // Signals were cut above, so onControllerDisconnected()'s line never
            // follows an app-requested teardown; this one stands in for it.
            logLine("BLE QtTransport", DECENZA_BLE_MSG_APP_DISCONNECT, LineLevel::Info);
            m_controller->disconnectFromDevice();
        }
        m_controller->deleteLater();
        m_controller = nullptr;
    }

    m_connected = false;
}

void QtScaleBleTransport::discoverServices() {
    // Queued: discovery occupies the same stack, and in the #1819 capture the
    // DE1's rejected CCCD writes ran against a scale in discovery. Null key:
    // discoveryFinished names no characteristic.
    submitGattOperation(QBluetoothUuid(), gattLabel("discover services"),
                        [this]() {
        if (m_controller &&
            (m_controller->state() == QLowEnergyController::ConnectedState ||
             m_controller->state() == QLowEnergyController::DiscoveredState)) {
            QT_TRANSPORT_LOG("Starting service discovery");
            m_controller->discoverServices();
        } else {
            QT_TRANSPORT_LOG(QString("Cannot discover services - state: %1").arg(static_cast<int>(m_controller ? m_controller->state() : -1)));
            failGattOperation();
        }
    }, BleGatt::DISCOVERY_TIMEOUT_MS);
}

void QtScaleBleTransport::discoverCharacteristics(const QBluetoothUuid& serviceUuid) {
    // Keyed by the service, which is what its completion
    // (stateChanged -> RemoteServiceDiscovered) reports.
    submitGattOperation(serviceUuid, gattLabel("discover characteristics"),
                        [this, serviceUuid]() {
        QT_TRANSPORT_LOG(QString("Discovering characteristics for service %1").arg(serviceUuid.toString()));
        QLowEnergyService* service = getOrCreateService(serviceUuid);
        if (!service) {
            QT_TRANSPORT_LOG("ERROR: Failed to create service object!");
            emit error("Failed to create service object");
            failGattOperation();
            return;
        }
        QT_TRANSPORT_LOG(QString("Service object created, state: %1").arg(static_cast<int>(service->state())));

        // discoverDetails() returns SILENTLY unless the service is in
        // RemoteService state (qlowenergyservice.cpp:585-586). getOrCreateService()
        // returns the cached object, so a repeat call would issue nothing and hold
        // the process-wide slot for the full 20 s discovery clock.
        if (service->state() == QLowEnergyService::RemoteServiceDiscovered) {
            QT_TRANSPORT_LOG(QStringLiteral("Characteristics already discovered — completing without re-issuing"));
            completeGattOperation(serviceUuid);
            return;
        }
        if (service->state() != QLowEnergyService::RemoteService) {
            // Discovering already, or invalid. Either way this call would issue
            // nothing; fail it rather than wait out the clock holding the radio.
            QT_TRANSPORT_LOG(QString("Cannot discover characteristics in state %1 — releasing the slot")
                                 .arg(static_cast<int>(service->state())));
            failGattOperation();
            return;
        }
#ifdef Q_OS_IOS
        // iOS: Use FullDiscovery to get CCCD descriptors (SkipValueDiscovery doesn't discover them)
        QT_TRANSPORT_LOG(QString("Calling discoverDetails(FullDiscovery) for %1 [iOS]").arg(serviceUuid.toString()));
        service->discoverDetails(QLowEnergyService::FullDiscovery);
#else
        // SkipValueDiscovery is faster.
        QT_TRANSPORT_LOG(QString("Calling discoverDetails(SkipValueDiscovery) for %1").arg(serviceUuid.toString()));
        service->discoverDetails(QLowEnergyService::SkipValueDiscovery);
#endif
    }, BleGatt::DISCOVERY_TIMEOUT_MS);
}

void QtScaleBleTransport::enableNotifications(const QBluetoothUuid& serviceUuid,
                                              const QBluetoothUuid& characteristicUuid) {
    QT_TRANSPORT_LOG(QString("Enabling notifications for %1").arg(characteristicUuid.toString()));

    submitGattOperation(characteristicUuid, gattLabel("enable notifications"),
                        [this, serviceUuid, characteristicUuid]() {
        if (!isLinkReady()) {
            QT_TRANSPORT_LOG("enableNotifications skipped - controller not connected");
            failGattOperation();
            return;
        }
        QLowEnergyService* service = m_services.value(serviceUuid);
        if (!service) {
            QT_TRANSPORT_LOG("ERROR: Service not found for enabling notifications");
            emit error("Service not found for enabling notifications");
            failGattOperation();
            return;
        }

        QLowEnergyCharacteristic characteristic = service->characteristic(characteristicUuid);
        if (!characteristic.isValid()) {
            QT_TRANSPORT_LOG("ERROR: Characteristic not found for enabling notifications");
            emit error("Characteristic not found for enabling notifications");
            failGattOperation();
            return;
        }

        QLowEnergyDescriptor cccd = characteristic.descriptor(
            QBluetoothUuid::DescriptorType::ClientCharacteristicConfiguration);
        if (!cccd.isValid()) {
            QT_TRANSPORT_LOG("CCCD descriptor not found - scale may still send notifications");
            failGattOperation();
            return;
        }

        // Expected once per characteristic per session; more means something re-enables.
        QT_TRANSPORT_LOG(QString("write CCCD enable %1").arg(characteristicUuid.toString().mid(1, 8)));

        emit notificationsIssued(characteristicUuid);
        service->writeDescriptor(cccd, QByteArray::fromHex("0100"));
    });

    // Without waiting for the CCCD ACK: some scales (Bookoo) reject the write and
    // notify anyway. After queueing, so a write the driver sends in response
    // queues behind it (#1819).
    emit notificationsEnabled(characteristicUuid);
}

void QtScaleBleTransport::writeCharacteristic(const QBluetoothUuid& serviceUuid,
                                              const QBluetoothUuid& characteristicUuid,
                                              const QByteArray& data,
                                              WriteType writeType) {
    submitGattOperation(characteristicUuid, gattLabel("write"),
                        [this, serviceUuid, characteristicUuid, data, writeType]() {
        if (!isLinkReady()) {
            // See isLinkReady() (#1400/#1405); the scale heartbeat is the likely trigger.
            log("writeCharacteristic skipped - controller not connected");
            failGattOperation();
            return;
        }
        QLowEnergyService* service = m_services.value(serviceUuid);
        if (!service) {
            emit error("Service not found for write");
            failGattOperation();
            return;
        }

        QLowEnergyCharacteristic characteristic = service->characteristic(characteristicUuid);
        if (!characteristic.isValid()) {
            emit error("Characteristic not found for write");
            failGattOperation();
            return;
        }

        const bool withoutResponse = (writeType == WriteType::WithoutResponse);
        service->writeCharacteristic(characteristic, data,
                                     withoutResponse ? QLowEnergyService::WriteWithoutResponse
                                                     : QLowEnergyService::WriteWithResponse);

        // Whether a no-response write is ever acknowledged is PER BACKEND
        // (Darwin uses the CoreBluetooth transport).
        //
        //   Android  emits characteristicWritten unconditionally
        //            (qlowenergycontroller_android.cpp:642).
        //   BlueZ    does not: "write without response implies zero feedback",
        //            emitted only for WriteWithResponse
        //            (qlowenergycontroller_bluezdbus.cpp:936-941); the kernel
        //            backend does not even queue the request
        //            (qlowenergycontroller_bluez.cpp:2704-2709).
        //   WinRT    does not: `if (writeWithResponse)`
        //            (qlowenergycontroller_winrt.cpp:1620-1623).
        //
        // Without completing here, Windows and Linux hold the PROCESS-WIDE slot
        // until the 3 s clock on every Acaia IPS heartbeat (Acaia non-Pyxis,
        // Timemore and Eureka Precisa write this way). On Android completing here
        // too would release the slot twice, freeing whatever had since taken it.
#ifdef Q_OS_ANDROID
        Q_UNUSED(withoutResponse);
#else
        if (withoutResponse) completeGattOperation(characteristicUuid);
#endif
    }, RW_TIMEOUT_MS);
}

void QtScaleBleTransport::readCharacteristic(const QBluetoothUuid& serviceUuid,
                                             const QBluetoothUuid& characteristicUuid) {
    submitGattOperation(characteristicUuid, gattLabel("read"),
                        [this, serviceUuid, characteristicUuid]() {
        if (!isLinkReady()) {
            log("readCharacteristic skipped - controller not connected");
            failGattOperation();
            return;
        }
        QLowEnergyService* service = m_services.value(serviceUuid);
        if (!service) {
            emit error("Service not found for read");
            failGattOperation();
            return;
        }

        QLowEnergyCharacteristic characteristic = service->characteristic(characteristicUuid);
        if (!characteristic.isValid()) {
            emit error("Characteristic not found for read");
            failGattOperation();
            return;
        }

        service->readCharacteristic(characteristic);
    }, RW_TIMEOUT_MS);
}

bool QtScaleBleTransport::isConnected() const {
    return m_connected;
}

bool QtScaleBleTransport::isConnecting() const {
    return m_controller
        && m_controller->state() == QLowEnergyController::ConnectingState;
}

bool QtScaleBleTransport::isLinkReady() const {
    // Live controller state, not m_connected (which lags the async disconnect).
    // Connected precedes discovery; accept it so connection-setup writes go through.
    const auto st = m_controller ? m_controller->state()
                                 : QLowEnergyController::UnconnectedState;
    return st == QLowEnergyController::ConnectedState
        || st == QLowEnergyController::DiscoveredState;
}

void QtScaleBleTransport::onControllerConnected() {
    QT_TRANSPORT_LOG("Controller connected!");
    m_connected = true;

    if (!m_connectionPriorityManaged) {
        QT_TRANSPORT_LOG("Connection-priority: unmanaged link (non-scale) — "
                         "staying at platform default, no detection armed");
        emit connected();
        return;
    }

    // Dual-HIGH BLE contention (#1093/#1176). Both links request HIGH UNLESS the
    // persisted device-level BLEManager latch is set, in which case the link stays
    // at the platform-default BALANCED (PR Kulitorum/Decenza#1097 behaviour).
    //
    // The latch is shared across ALL scales: the contention belongs to this
    // device's radio + the DE1 link, so a fresh transport for a different scale
    // inherits it rather than re-paying the detection window.
    auto* mgr = BLEManager::instance();
    const bool observe = mgr && mgr->observeMode();

    if (observe) {
        // Force HIGH regardless of the latch (overridden, NOT erased: enforce
        // honours it again). The detector logs would-fire / recovery only.
        if (m_controller) {
            warn(QStringLiteral("Scale connection-priority: OBSERVE mode — "
                 "forcing HIGH (any backoff latch overridden, not erased); "
                 "detection runs but logs only, no disconnect/latch"));
            // A latch means enforce would skip HIGH right here (#1519 follow-up).
            if (m_priority.skipHighPriority()
                    || (mgr && mgr->scaleSkipHighPriority())) {
                warn(observeModeAdvisory());
            }
            QLowEnergyConnectionParameters params;
            m_controller->requestConnectionUpdate(params);
            m_priority.armWindow(nowMs(), /*observe=*/true);
        } else {
            // A silent disarm would look like "observe found nothing".
            warn(QStringLiteral("Scale connection-priority: OBSERVE mode but "
                 "no controller at connect — detection NOT armed this "
                 "connection (no observe evidence will be produced)"));
            m_priority.disarm();
        }
    } else {
        // Mirror the manager rather than OR into it: it is the source of truth, and
        // an MCP reset (clearScaleSkipHighPriority) must reach a reused transport.
        // Without a manager (tests) the detector's own latch stands.
        if (mgr)
            m_priority.setSkipHighPriority(mgr->scaleSkipHighPriority());

        if (m_priority.skipHighPriority()) {
            QT_TRANSPORT_LOG(QStringLiteral("Scale connection-priority: skipping HIGH (%1) — link stays at BALANCED")
                .arg(mgr ? mgr->scaleSkipHighReason() : QStringLiteral("latched earlier on this link")));
            m_priority.disarm();
        } else if (m_controller) {
            QT_TRANSPORT_LOG("Requesting CONNECTION_PRIORITY_HIGH on scale");
            QLowEnergyConnectionParameters params;
            m_controller->requestConnectionUpdate(params);
            m_priority.armWindow(nowMs());
        } else {
            m_priority.disarm();
        }
    }

    emit connected();
}

void QtScaleBleTransport::onDe1LinkFault(const QString& kind) {
    if (!m_connectionPriorityManaged) return;
    // A DE1-link fault clustered shortly after the scale requested HIGH is the
    // dual-HIGH contention signature (#1093/#1176).
    //
    // A "write-failed" cascade is sustained write starvation, so it counts as 2
    // faults: the follow-on fault may never arrive (#1238: the P80X emitted only
    // one controller-error, 20.034s after the cascade). Transient single-write
    // retries that recover are not signaled at the source (the "NOT a
    // de1LinkFault" arm of the errorOccurred handler that
    // BleTransport::onServiceDiscovered connects).
    //
    // COUPLED TO MAX_WRITE_RETRIES (bletransport.h): timeout cascade
    // 6×5000 + 5×500 = 32.5s; CharacteristicWriteError cascade ~2.5s. The
    // threshold is ≥2/60s, so an episode fires on its first cascade. Re-derive
    // both durations if the budget moves.
    //
    // KNOWN OVER-EAGER, deliberately not fixed: #1691, a Windows 11 x86_64 desktop
    // where one MMR keepalive exhaustion latched skip-HIGH at t=4342.56; the latch
    // persists across restarts until devices action=reset_scale_priority. Narrowing it
    // blind risks re-breaking #1238.
    //
    // A failed connect attempt counts only if a DE1 advertised since the previous
    // attempt: a switched-off DE1 fails the same way without advertising, and
    // counting those latched a capable SM-X210 whose DE1 was power-cycled (#1176).
    if (kind == QLatin1String("connect-failed")) {
        if (auto* mgr = BLEManager::instance(); mgr && !mgr->de1AdvertisedSinceLastAttempt()) {
            QT_TRANSPORT_LOG("DE1 connect attempt failed with no DE1 advertising — machine off "
                             "or out of range, not counted toward the connection-priority backoff");
            return;
        }
    }
    const bool isCascade = (kind == QLatin1String("write-failed"));
    bool fired = m_priority.onDe1Fault(nowMs());
    if (!fired && isCascade) fired = m_priority.onDe1Fault(nowMs());
    const QString reason = QStringLiteral(
        "DE1-link fault cluster (last kind=%1) while the scale link is at HIGH")
        .arg(kind);
    if (fired) {
        // A cascade double-call can set observeClusterSubsided on the first call
        // (window re-anchor) and fire on the second; consume the stale flag.
        m_priority.takeObserveClusterSubsided();
        if (m_priority.observing())
            logWouldBackoff(reason, QStringLiteral("de1-fault-cluster"), -1.0);
        else
            triggerScaleBackoff(qPrintable(reason),
                                QStringLiteral("de1-fault-cluster"));
    } else if (m_priority.observing() && m_priority.takeObserveClusterSubsided()) {
        warn(QStringLiteral("[observe] DE1-fault cluster window elapsed "
             "without reaching the backoff threshold — subsided, no action "
             "(link stays HIGH)"));
    }
}

void QtScaleBleTransport::onScaleFeedStalled(qint64 gapMs) {
    if (!m_connectionPriorityManaged) return;
    // A self-recovering blip must NOT latch; the trigger is
    // onScaleFeedStallConfirmed.
    if (m_priority.observing()) {
        warn(QStringLiteral("[observe] SUSPECTED scale-feed stall (silent "
             "%1 s) — watching for confirmation; no action, link stays HIGH")
             .arg(gapMs / 1000.0, 0, 'f', 1));
    }
}

void QtScaleBleTransport::onScaleFeedStallConfirmed(qint64 gapMs) {
    if (!m_connectionPriorityManaged) return;
    // The backstop trigger: the #1176 shot-1151 case is a sustained dead feed.
    if (m_priority.onScaleStall()) {
        const QString reason = QStringLiteral(
            "scale weight feed stall CONFIRMED (sustained, no recovery) while "
            "weight expected (extraction/preheat) at HIGH");
        if (m_priority.observing())
            logWouldBackoff(reason, QStringLiteral("scale-feed-stall"),
                            gapMs / 1000.0);
        else
            triggerScaleBackoff(qPrintable(reason),
                                QStringLiteral("scale-feed-stall"));
    } else {
        // Never silently swallow a confirmed stall: it is what triages a
        // "still no weight" report on an already-backed-off run.
        log("confirmed scale-feed stall observed but connection-priority "
            "detector is disarmed (already latched / not at HIGH) — no "
            "backoff taken");
    }
}

void QtScaleBleTransport::onScaleFeedResumed(qint64 gapMs) {
    if (!m_connectionPriorityManaged) return;
    // The recovered gap is the calibration data for kScaleStallConfirmMs.
    if (!m_priority.observing()) return;
    const double gapSec = gapMs / 1000.0;
    warn(QStringLiteral("[observe] scale feed RESUMED after %1 s — "
         "self-recovered before confirmation; would NOT have backed off "
         "(no action, link stays HIGH)")
         .arg(gapSec, 0, 'f', 1));
    if (auto* mgr = BLEManager::instance())
        mgr->recordObserveEvent(BLEManager::ObserveEvent::recovered(
            QStringLiteral("scale-feed-stall"), gapSec));
}

void QtScaleBleTransport::setShotActive(bool active) {
    // Only gates the teardown in triggerScaleBackoff(); detection is unaffected.
    m_shotActive = active;
}

void QtScaleBleTransport::logWouldBackoff(const QString& reason,
                                          const QString& triggerKind,
                                          double stallSec) {
    warn(QStringLiteral("[observe] WOULD back off (trigger=%1): %2 — observe "
         "mode, NO action taken; link stays HIGH")
         .arg(triggerKind, reason));
    warn(observeModeAdvisory());
    // The factory clamps a negative (n/a) stallSec to 0 and stamps the time.
    if (auto* mgr = BLEManager::instance())
        mgr->recordObserveEvent(
            BLEManager::ObserveEvent::wouldBackoff(triggerKind, stallSec));
}

void QtScaleBleTransport::triggerScaleBackoff(const char* reason,
                                              const QString& triggerKind) {
    // Fires once: the detector latches before returning, and the BLEManager latch
    // blocks every later connection until reset.
    warn(QString("Scale connection-priority BACKOFF triggered: %1 — skipping "
                 "HIGH for subsequent scale connections")
             .arg(QString::fromUtf8(reason)));
    // Device-wide, so a fresh transport after a scale-type change skips HIGH too;
    // epoch-persisted (PR Kulitorum/Decenza#1220).
    if (auto* mgr = BLEManager::instance()) {
        mgr->latchScaleSkipHighPriority(triggerKind);
        warn(QStringLiteral("Scale connection-priority: skip-HIGH latch SET "
             "(trigger=%1) — the DE1 and every scale connect at BALANCED from now on, across "
             "restarts, until an MCP reset (devices action=reset_scale_priority)").arg(triggerKind));
    }

    // #1176: NEVER tear down the scale link mid-shot: the bounce loses seconds
    // of weight and BALANCED cannot rescue the shot in progress anyway.
    // scale-feed-stall only confirms in-shot; treat it so even if the queued
    // shotEnded raced ahead of the queued confirm.
    const bool inShot =
        m_shotActive || triggerKind == QStringLiteral("scale-feed-stall");
    if (inShot) {
        warn(QStringLiteral("Scale connection-priority: shot in progress — NOT "
             "bouncing the scale mid-shot; skip-HIGH latched, BALANCED applies "
             "at the next natural scale (re)connect (trigger=%1)")
             .arg(triggerKind));
        return;
    }

    // disconnectFromDevice() severs the controller's signals, so
    // onControllerDisconnected() never fires; emit disconnected() ourselves so
    // the scale auto-reconnect (main.cpp) runs. Without it the backoff would be a
    // permanent scale drop.
    warn(QStringLiteral("Scale connection-priority: idle — reconnecting the "
         "scale now at BALANCED (trigger=%1)").arg(triggerKind));
    disconnectFromDevice();
    emit disconnected();
}

void QtScaleBleTransport::onControllerDisconnected() {
    QT_TRANSPORT_LOG("Controller disconnected");
    m_connected = false;
    // A dead link must not hold the radio for every other device, and this
    // transport's queued work must not reach the next connection.
    releaseGattQueue();
    emit disconnected();
}

void QtScaleBleTransport::onControllerError(QLowEnergyController::Error err) {
    const QString errorName = bleControllerErrorName(err);
    const QString stateName = bleControllerStateName(
        m_controller ? m_controller->state() : QLowEnergyController::UnconnectedState);
    const QString msg = QString("!!! CONTROLLER ERROR: %1 (state=%2) !!!").arg(errorName, stateName);
    QT_TRANSPORT_LOG(msg);
    // Whatever we were holding cannot complete now. Released before the signal,
    // whose consumers reconnect.
    releaseGattQueue();
    emit error(msg);

    // Shared with the DE1 transport; whichever errors first dumps it.
    BleCapability::logLinuxBtDiagnosticsOnce();

    // linuxMissing() is always false off Linux.
    if (err == QLowEnergyController::UnknownRemoteDeviceError
        && BleCapability::linuxMissing()) {
        QT_TRANSPORT_LOG(QStringLiteral("Linux hint: run `%1` and restart the app "
                                        "(capability is often cleared by OS updates).")
                             .arg(BleCapability::linuxSetcapCommand()));
    }

    // Caps OK but still UnknownRemoteDeviceError: surface the BlueZ cache
    // recovery dialog. Elsewhere this error has unrelated causes.
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    if (err == QLowEnergyController::UnknownRemoteDeviceError
        && !BleCapability::linuxMissing()) {
        if (auto* m = BLEManager::instance()) m->requestBluezCacheHint();
    }
#endif
}

void QtScaleBleTransport::onServiceDiscovered(const QBluetoothUuid& uuid) {
    QT_TRANSPORT_LOG(QString("Service discovered: %1").arg(uuid.toString()));
    emit serviceDiscovered(uuid);
}

void QtScaleBleTransport::onServiceDiscoveryFinished() {
    QT_TRANSPORT_LOG("Service discovery finished");
    // Ends the service-discovery operation. Released before the signal so the
    // handler's own next operation queues normally rather than under it.
    completeGattOperation();
    emit servicesDiscoveryFinished();
}

void QtScaleBleTransport::onServiceStateChanged(QLowEnergyService::ServiceState state) {
    QLowEnergyService* service = qobject_cast<QLowEnergyService*>(sender());
    if (!service) return;

    QString stateName;
    switch (state) {
        case QLowEnergyService::InvalidService: stateName = "InvalidService"; break;
        case QLowEnergyService::RemoteService: stateName = "RemoteService"; break;
        case QLowEnergyService::RemoteServiceDiscovering: stateName = "RemoteServiceDiscovering"; break;
        case QLowEnergyService::RemoteServiceDiscovered: stateName = "RemoteServiceDiscovered"; break;
        default: stateName = QString::number(static_cast<int>(state)); break;
    }
    QT_TRANSPORT_LOG(QString("Service %1 state changed: %2")
        .arg(service->serviceUuid().toString(), stateName));

    if (state == QLowEnergyService::RemoteServiceDiscovered) {
        QBluetoothUuid serviceUuid = service->serviceUuid();
        completeGattOperation(serviceUuid);

        const QList<QLowEnergyCharacteristic> chars = service->characteristics();
        QT_TRANSPORT_LOG(QString("Found %1 characteristics").arg(chars.size()));
        for (const QLowEnergyCharacteristic& c : chars) {
            auto props = c.properties();
            auto descs = c.descriptors();
            QT_TRANSPORT_LOG(QString("  - Char %1 props=0x%2 descCount=%3")
                .arg(c.uuid().toString())
                .arg(static_cast<int>(props), 2, 16, QChar('0'))
                .arg(descs.size()));
            for (const QLowEnergyDescriptor& d : descs) {
                QT_TRANSPORT_LOG(QString("      desc %1").arg(d.uuid().toString()));
            }
            emit characteristicDiscovered(serviceUuid, c.uuid(),
                                         static_cast<int>(props));
        }

        // No auto-enable of CCCDs: each scale enables what it needs. Extra
        // descriptor writes on Android 9 appear to starve concurrent DE1 writes
        // (CharacteristicWriteError on 0xa00f / 0xa010).
        emit characteristicsDiscoveryFinished(serviceUuid);
    }
}

void QtScaleBleTransport::onCharacteristicChanged(const QLowEnergyCharacteristic& c,
                                                   const QByteArray& value) {
    emit characteristicChanged(c.uuid(), value);
}

void QtScaleBleTransport::onCharacteristicRead(const QLowEnergyCharacteristic& c,
                                                const QByteArray& value) {
    QT_TRANSPORT_LOG(QString("Read %1: %2 bytes: %3")
        .arg(c.uuid().toString())
        .arg(value.size())
        .arg(QString(value.toHex())));
    completeGattOperation(c.uuid());
    emit characteristicRead(c.uuid(), value);
}

void QtScaleBleTransport::onCharacteristicWritten(const QLowEnergyCharacteristic& c) {
    // Write-with-response only; the without-response form completed at issue.
    completeGattOperation(c.uuid());
    emit characteristicWritten(c.uuid());
}

void QtScaleBleTransport::onDescriptorWritten(const QLowEnergyDescriptor& d, const QByteArray& value) {
    Q_UNUSED(value);
    // CCCD confirmations are not logged — some scales send them frequently.
    Q_UNUSED(d);
    // Keyless: QLowEnergyDescriptor names no characteristic.
    completeGattOperation();
}

void QtScaleBleTransport::onServiceError(QLowEnergyService::ServiceError err) {
    QLowEnergyService* service = qobject_cast<QLowEnergyService*>(sender());
    QString serviceUuid = service ? service->serviceUuid().toString() : "unknown";

    // OperationError is what Qt emits for every SYNCHRONOUS rejection — null
    // controller, service not RemoteServiceDiscovered, characteristic absent
    // (qlowenergyservice.cpp:581, :650, :724).
    if (err == QLowEnergyService::DescriptorWriteError ||
        err == QLowEnergyService::CharacteristicWriteError ||
        err == QLowEnergyService::CharacteristicReadError ||
        err == QLowEnergyService::OperationError) {
        failGattOperation();
    }

    if (err == QLowEnergyService::DescriptorWriteError) {
        // Some scales reject the CCCD write and notify anyway, but the record
        // belongs at a tier the connections view shows: dropped at DEBUG on the
        // DE1 link, it left a machine CONNECTED with no telemetry (#1819).
        warn(QStringLiteral("Scale rejected a notification-enable (CCCD) write. Some "
                            "scales do this and still send readings; if weight never "
                            "appears, reconnect the scale."));
        return;
    }

    // Shared with the DE1 transport so both links name the same failure the same
    // way (bleserviceerror.h, #1586).
    const QString errorName = bleServiceErrorName(err);
    // warn(): a user-facing error must be in the log they send in (#1586).
    warn(QString("!!! SERVICE ERROR: %1 on %2 !!!").arg(errorName, serviceUuid));
    emit error(QString("Service error: %1").arg(errorName));
}

QLowEnergyService* QtScaleBleTransport::getOrCreateService(const QBluetoothUuid& serviceUuid) {
    if (m_services.contains(serviceUuid)) {
        return m_services.value(serviceUuid);
    }

    if (!m_controller) {
        return nullptr;
    }

    QLowEnergyService* service = m_controller->createServiceObject(serviceUuid, this);
    if (service) {
        connectServiceSignals(service);
        m_services.insert(serviceUuid, service);
    }

    return service;
}

void QtScaleBleTransport::connectServiceSignals(QLowEnergyService* service) {
    auto qc = Qt::QueuedConnection;

    connect(service, &QLowEnergyService::stateChanged,
            this, &QtScaleBleTransport::onServiceStateChanged, qc);
    connect(service, &QLowEnergyService::characteristicChanged,
            this, &QtScaleBleTransport::onCharacteristicChanged, qc);
    connect(service, &QLowEnergyService::characteristicRead,
            this, &QtScaleBleTransport::onCharacteristicRead, qc);
    connect(service, &QLowEnergyService::characteristicWritten,
            this, &QtScaleBleTransport::onCharacteristicWritten, qc);
    connect(service, &QLowEnergyService::descriptorWritten,
            this, &QtScaleBleTransport::onDescriptorWritten, qc);
    connect(service, &QLowEnergyService::errorOccurred,
            this, &QtScaleBleTransport::onServiceError, qc);
}
