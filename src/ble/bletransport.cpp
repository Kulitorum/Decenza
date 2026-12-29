#include "bletransport.h"
#include "blecapability.h"
#include "bledeviceid.h"
#include "blecontrollererror.h"
#include "bleserviceerror.h"
#include "de1logging.h"
#ifndef DECENZA_TESTING
#include "blemanager.h"
#endif
#include "protocol/de1characteristics.h"
#include "protocol/firmwarepackets.h"

#include <QBluetoothAddress>
#include <QLowEnergyConnectionParameters>
#include <QDebug>
#include <QScopedValueRollback>

#ifdef Q_OS_ANDROID
#include <QJniObject>

static void storeDE1AddressForShutdown(const QString& address) {
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");

    if (!context.isValid()) {
        DE1_WARN_TAGGED("Android", QStringLiteral("storeDE1AddressForShutdown: Android context is invalid"));
        return;
    }

    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/DeviceShutdownService",
        "setDe1Address",
        "(Landroid/content/Context;Ljava/lang/String;)V",
        context.object(),
        QJniObject::fromString(address).object<jstring>());
}

static void clearDE1AddressForShutdown() {
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");

    if (!context.isValid()) {
        DE1_WARN_TAGGED("Android", QStringLiteral("clearDE1AddressForShutdown: Android context is invalid"));
        return;
    }

    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/DeviceShutdownService",
        "clearDe1Address",
        "(Landroid/content/Context;)V",
        context.object());
}

static void startBleConnectionService() {
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");

    if (!context.isValid()) {
        DE1_WARN_TAGGED("Android", QStringLiteral("startBleConnectionService: Android context is invalid"));
        return;
    }

    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/BleConnectionService",
        "start",
        "(Landroid/content/Context;)V",
        context.object());
}

static void stopBleConnectionService() {
    QJniObject context = QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");

    if (!context.isValid()) {
        DE1_WARN_TAGGED("Android", QStringLiteral("stopBleConnectionService: Android context is invalid"));
        return;
    }

    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/BleConnectionService",
        "stop",
        "(Landroid/content/Context;)V",
        context.object());
}
#endif

BleTransport::BleTransport(QObject* parent, BleGattQueue* queue)
    : DE1Transport(parent)
    , m_gattQueue(queue ? queue : &BleGattQueue::instance())
{
    // Retry and abandonment are the queue's; this only says "no answer at all
    // is also an answer".
    m_operationTimeoutTimer.setSingleShot(true);
    connect(&m_operationTimeoutTimer, &QTimer::timeout, this, [this]() {
        if (m_gattQueue->inFlightRequester() != this) return;
        log(QString("No answer for %1 within %2 ms")
                .arg(m_gattQueue->inFlightKey().toString().mid(1, 8))
                .arg(m_operationTimeoutTimer.interval()));
        m_gattQueue->noteFailed(this);
    });

    // See the header (#1303).
    m_connectWatchdogTimer.setSingleShot(true);
    m_connectWatchdogTimer.setInterval(CONNECT_WATCHDOG_MS);
    connect(&m_connectWatchdogTimer, &QTimer::timeout, this, [this]() {
        m_connectWatchdogTimer.stop();  // belt-and-suspenders: don't let a re-entrant Connecting re-arm us
        if (!m_controller || m_controller->state() != QLowEnergyController::ConnectingState) {
            return;
        }
        warn(QString("Connect watchdog: stuck in Connecting for %1s — aborting hung "
                     "attempt and synthesizing disconnected()").arg(CONNECT_WATCHDOG_MS / 1000));
        // The next connectToDevice(), from the reconnect loop, tears down and
        // recreates the controller.
        m_controller->disconnectFromDevice();
        if (!m_disconnectedEmittedForAttempt) {
            m_disconnectedEmittedForAttempt = true;
            emit disconnected();
        }
    });
}

BleTransport::~BleTransport() {
    disconnect();
}

// Once per connection: a link that drops and is then torn down (or destroyed at
// exit) reaches both stop paths.
void BleTransport::stopAndroidKeepalive() {
#ifdef Q_OS_ANDROID
    if (!m_androidKeepalive) return;
    m_androidKeepalive = false;
    clearDE1AddressForShutdown();
    stopBleConnectionService();
#endif
}

// -- DE1Transport interface implementation --

void BleTransport::write(const QBluetoothUuid& uuid, const QByteArray& data) {
    submitWrite(uuid, data, /*toFront=*/false);
}

void BleTransport::writeUrgent(const QBluetoothUuid& uuid, const QByteArray& data) {
    // Urgency is queue POSITION, never a bypass: this jumps ahead of everything
    // waiting but still waits for whatever is outstanding, on any device.
    //
    // It does NOT clear — callers that need to (SAW, sleep) do so first — so
    // ensureChargerOn() on app suspend cannot drop pending extraction frames.
    submitWrite(uuid, data, /*toFront=*/true);
}

void BleTransport::read(const QBluetoothUuid& uuid) {
    submitRead(uuid);
}

void BleTransport::subscribe(const QBluetoothUuid& uuid) {
    // Ad-hoc subscribe outside the connect sequence — the firmware updater's
    // FW_MAP_REQUEST.
    submitSubscribe(uuid, /*required=*/false);
}

void BleTransport::subscribeRequired(const QBluetoothUuid& uuid) {
    const QScopedValueRollback<bool> setup(m_submittingConnectSetup, true);
    submitSubscribe(uuid, /*required=*/true);
}

void BleTransport::subscribeAll() {
    if (!m_service) return;
    const QScopedValueRollback<bool> setup(m_submittingConnectSetup, true);

    m_streamsNotEnabled.clear();

    // FIFO ordering does the sequencing.
    //
    // Notifications are enabled one confirmed step at a time because a
    // one-shot MMR read issued once connected() fires can have its response
    // sent before READ_FROM_MMR notifications are enabled, and is then
    // silently dropped — unlike STATE_INFO, which self-heals on the next push.
    //
    // A SUBMISSION-time failure of a required stream must return here: the
    // ready marker is not queued yet, so forget() cannot drop it.
    if (!submitSubscribe(DE1::Characteristic::STATE_INFO,  /*required=*/true)) return;
    if (!submitSubscribe(DE1::Characteristic::SHOT_SAMPLE, /*required=*/true)) return;
    submitSubscribe(DE1::Characteristic::WATER_LEVELS,  /*required=*/false);
    submitSubscribe(DE1::Characteristic::READ_FROM_MMR, /*required=*/false);
    submitSubscribe(DE1::Characteristic::TEMPERATURES,  /*required=*/false);
    // Sensor calibration replies. Not required: without them the calibration
    // wizards show values as unavailable and refuse to write.
    submitSubscribe(DE1::Characteristic::CALIBRATION,   /*required=*/false);
    // SHOT_SETTINGS is intentionally NOT subscribed: the DE1 firmware does
    // not push notifications on writes (confirmed in de1app's de1_comms.tcl).
    // Verification happens via explicit read() after each write in
    // DE1Device::setShotSettings() and resendLastShotSettings().

    submitReadyMarker();

    // Plain GATT request/response reads don't share the CCCD-vs-notification
    // race, so connected() need not wait on them.
    read(DE1::Characteristic::VERSION);
    read(DE1::Characteristic::STATE_INFO);
    read(DE1::Characteristic::WATER_LEVELS);
    read(DE1::Characteristic::SHOT_SETTINGS);
}

void BleTransport::disconnect() {
    flushFirmwareWriteTiming(QStringLiteral("disconnect"));
    // Releases the slot and drops everything of ours still waiting, so a
    // torn-down connection's work cannot bleed into the next attempt or hold
    // the radio for every other device.
    m_operationTimeoutTimer.stop();
    m_gattQueue->forget(this);
    forgetWriteFailureState();

    // So a stale timestamp can't make the next fresh connect look like a
    // zombie; the ready marker re-baselines it.
    m_notificationLiveness.invalidate();
    m_livenessTeardownStarted = false;

    m_connectWatchdogTimer.stop();

    if (m_service) {
        delete m_service;
        m_service = nullptr;
    }
    m_characteristics.clear();
    m_characteristicsReady = false;

    if (m_controller) {
        m_controller->disconnectFromDevice();
        delete m_controller;
        m_controller = nullptr;
    }

    stopAndroidKeepalive();

    emit disconnected();
    // AFTER the emit, so a listener re-entering connectToDevice() on this
    // signal starts clean. Defence in depth: connectToDevice() resets it too.
    m_disconnectedEmittedForAttempt = false;
}

qsizetype BleTransport::clearQueue() {
    // Counts the in-flight operation too: the caller must invalidate the MMR
    // dedup cache if an MMR write was mid-air, or m_lastMMRValues claims a
    // value the DE1 never received. Connect setup is kept, so its operation
    // clock keeps running.
    const qsizetype dropped = m_gattQueue->clearCommands(this);
    if (m_gattQueue->inFlightRequester() != this)
        m_operationTimeoutTimer.stop();
    return dropped;
}

qsizetype BleTransport::discardQueued(const QList<QBluetoothUuid>& uuids) {
    // Deliberately does NOT touch the in-flight operation, unlike clearQueue():
    // a dispatched operation has landed or is being retried, so counting it
    // would report a cancellation that did not happen.
    return m_gattQueue->discard(this, uuids);
}

bool BleTransport::isConnected() const {
    return m_controller &&
           (m_controller->state() == QLowEnergyController::ConnectedState ||
            m_controller->state() == QLowEnergyController::DiscoveredState) &&
           m_service != nullptr &&
           m_characteristicsReady;
}

// -- BLE-specific public API --

void BleTransport::connectToDevice(const QBluetoothDeviceInfo& device) {
    const QString deviceId = getDeviceIdentifier(device);

    bool zombieReconnect = false;
    if (isConnected()) {
        // A zombie link reports connected and ACKs writes while delivering no
        // notifications, so the reconnect ladder would skip here forever. Past
        // the stale threshold, fall through to teardown + fresh connect.
        const bool notificationsStale =
            m_notificationLiveness.isValid()
            && m_notificationLiveness.elapsed() > NOTIFICATION_STALE_MS;
        if (!notificationsStale) {
            log(QString("connectToDevice(%1) skipped - already connected").arg(deviceId));
            return;
        }
        warn(QString("connectToDevice(%1) - link reports connected but notifications "
                     "stale for %2ms; tearing down suspected zombie link and reconnecting")
                 .arg(deviceId)
                 .arg(m_notificationLiveness.elapsed()));
        zombieReconnect = true;
    }

    if (m_controller) {
        log("Cleaning up previous controller before new connection");
        disconnect();
    }

    // Only AFTER teardown: disconnect() flips BLEManager's m_de1Connected to
    // false, so the wedge detector's `!m_de1Connected` gate passes, and the
    // fault handlers do not run re-entrantly mid-teardown. One zombie fault
    // only records a timestamp, so it cannot power-cycle the adapter under the
    // fresh connect below.
    if (zombieReconnect) {
        emit de1LinkFault(QStringLiteral("zombie-link"));
    }

    m_disconnectedEmittedForAttempt = false;
    m_linkEstablishedForAttempt = false;

    // DEBUG: DE1Device::connectToDevice carries the INFO, at the one layer
    // every caller passes through.
    log(QStringLiteral("Connecting to DE1 at %1").arg(deviceId));

    if (!setupController(device))
        return;

    m_controller->connectToDevice();
}

// -- Private slots --

void BleTransport::onControllerConnected() {
    info(DECENZA_BLE_MSG_TRANSPORT_CONNECTED);
    m_linkEstablishedForAttempt = true;

    // Connection-priority for the DE1 link (#342, #1093/#1176, design D8).
    // A default-constructed QLowEnergyConnectionParameters has minimumInterval
    // 7.5 ms, which Qt maps to BluetoothGatt.CONNECTION_PRIORITY_HIGH on
    // Android (interval < 30 ms ⇒ HIGH) — reducing the interval from ~30-50 ms
    // to ~11-15 ms so Android GC pauses delay notification delivery less.
    //
    // EXCEPT when the dual-HIGH-incapable latch is set: a proven-weak radio
    // cannot sustain TWO HIGH links, and a lone HIGH DE1 still starves even a
    // BALANCED scale (#1176 shot-2), so scale-only backoff (PR
    // Kulitorum/Decenza#1185) is not enough. Both links then run BALANCED, as
    // de1app does. The latch is the same device-level BLEManager latch the
    // scale transport consults; one set mid-run takes effect on the next
    // connect — a live link is not renegotiated.
    // Logged in both branches because Android never confirms the negotiated
    // interval: its stack does not reliably fire onConnectionUpdated, so Qt's
    // connectionUpdated() never arrives in practice.
#ifndef DECENZA_TESTING
    if (auto* mgr = BLEManager::instance(); mgr && mgr->scaleSkipHighPriority()) {
        log(QStringLiteral("DE1 connection-priority: skipping HIGH (%1) — DE1 link stays at BALANCED")
                .arg(mgr->scaleSkipHighReason()));
    } else {
        log("DE1 connection-priority: requesting HIGH");
        QLowEnergyConnectionParameters params;
        m_controller->requestConnectionUpdate(params);
    }
#else
    // Test build: blemanager.cpp is not linked, so there is no latch to consult.
    QLowEnergyConnectionParameters params;
    m_controller->requestConnectionUpdate(params);
#endif

    m_controller->discoverServices();
}

void BleTransport::onControllerDisconnected() {
    flushFirmwareWriteTiming(QStringLiteral("link-disconnected"));
    info(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED);
    stopAndroidKeepalive();

    // A write against a dead connection causes DeadObjectException crashes on
    // Android (#189).
    m_operationTimeoutTimer.stop();
    m_gattQueue->forget(this);
    m_characteristicsReady = false;
    m_notificationLiveness.invalidate();
    m_livenessTeardownStarted = false;
    // Failures from a dying link would make the next, healthy one look
    // write-dead after one more abandoned write.
    forgetWriteFailureState();

    if (!m_disconnectedEmittedForAttempt) {
        m_disconnectedEmittedForAttempt = true;
        emit disconnected();
    }
}

void BleTransport::onControllerError(QLowEnergyController::Error error) {
    const QString errorName = bleControllerErrorName(error);
    const QString stateName = bleControllerStateName(
        m_controller ? m_controller->state() : QLowEnergyController::UnconnectedState);
    warn(QString("!!! CONTROLLER ERROR: %1 (state=%2) !!!").arg(errorName, stateName));

    // A controller error never raises a modal: it would only restate the
    // status bar's "Disconnected" (qml/components/layout/items/MachineStatusItem.qml).
    // In #1658 it fired on every app start — the direct-wake connect runs
    // before an overnight-off DE1 finishes powering up — while the reconnect
    // ladder recovered the link 26-118 s later in all 7 affected sessions (one
    // report, not a system property). See also #1093 and #1423.
    //
    // The actionable cases are raised elsewhere:
    //   - permissions: BLEManager::onScanError (all platforms — the DE1 connect
    //     path always runs a scan alongside) and requestBluetoothPermission
    //     (Android/iOS only);
    //   - an adapter that will not come back up: finishAdapterRecovery, Android
    //     only;
    //   - a link with no DE1 service: onServiceDiscoveryFinished, all platforms.
    // So on desktop a controller-level MissingPermissionsError or
    // InvalidBluetoothAdapterError is log-only, deliberately.

    // The link-teardown family is the dual-HIGH BLE-contention signature (#1093
    // AuthorizationError, #1176 ConnectionError, #1238 RemoteHostClosedError).
    // Scale-agnostic: the coordinator only acts on it after a scale has
    // requested HIGH priority.
    //
    // An attempt that never reached Connected reports "connect-failed": a DE1
    // that is switched off fails exactly this way (ConnectionError after ~10 s
    // on Android), so this layer cannot call it contention.
    if (bleControllerErrorIsLinkTeardown(error)) {
        emit de1LinkFault(m_linkEstablishedForAttempt ? QStringLiteral("controller-error")
                                                      : QStringLiteral("connect-failed"));
    }

    // Both Linux diagnostics are guarded out of test builds, and both only
    // show on Linux:
    //   - logLinuxBtDiagnosticsOnce() spawns a detached QThread of up to three
    //     2-second QProcess calls, cleaned up by a queued deleteLater that a
    //     QTEST_MAIN process never runs, so the thread leaks (nightly Linux ASan).
    //   - linuxMissing()'s first call warns about CAP_NET_ADMIN, which CI
    //     runners lack, and QTest::failOnWarning() would fail on it.
    // Both are diagnostics only, so a test build loses nothing.
#ifndef DECENZA_TESTING
    BleCapability::logLinuxBtDiagnosticsOnce();

    // On Linux, UnknownRemoteDeviceError usually means the process lacks
    // CAP_NET_ADMIN and BlueZ guessed the address type wrong.
    if (error == QLowEnergyController::UnknownRemoteDeviceError
        && BleCapability::linuxMissing()) {
        warn(QStringLiteral("Linux hint: run `%1` and restart the app "
                            "(capability is often cleared by OS updates).")
                 .arg(BleCapability::linuxSetcapCommand()));
    }
#endif

    // Caps are fine but the DE1 still couldn't be resolved — almost always a
    // stale BlueZ cache after an OS upgrade. BLEManager de-dupes the recovery
    // dialog per session. Linux-only: other platforms raise
    // UnknownRemoteDeviceError for unrelated reasons, where the
    // bluetoothctl/systemctl steps would mislead.
#if !defined(DECENZA_TESTING) && defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // Test targets link bletransport.cpp without blemanager.cpp.
    if (error == QLowEnergyController::UnknownRemoteDeviceError
        && !BleCapability::linuxMissing()) {
        if (auto* m = BLEManager::instance()) m->requestBluezCacheHint();
    }
#endif

    // Without this, DE1Device::m_connecting stays true after a connect-time
    // error and the de1Discovered handler's !isConnecting() guard (main.cpp)
    // drops every later retry. The stateChanged synthesis in setupController()
    // covers the common case, but BlueZ does not reliably reach Unconnected
    // after UnknownRemoteDeviceError for a device not in the adapter cache.
    if (!m_disconnectedEmittedForAttempt) {
        m_disconnectedEmittedForAttempt = true;
        log("Controller error — synthesizing disconnected() so retry path can fire");
        emit disconnected();
    }
}

void BleTransport::onServiceDiscovered(const QBluetoothUuid& uuid) {
    log(QString("Service discovered: %1%2").arg(uuid.toString(), uuid == DE1::SERVICE_UUID ? " (DE1)" : ""));
    if (uuid == DE1::SERVICE_UUID) {
        m_service = m_controller->createServiceObject(uuid, this);
        if (m_service) {
            // Queued: on iOS the callbacks arrive on the CoreBluetooth thread.
            auto qc = Qt::QueuedConnection;
            connect(m_service, &QLowEnergyService::stateChanged,
                    this, &BleTransport::onServiceStateChanged, qc);
            connect(m_service, &QLowEnergyService::characteristicChanged,
                    this, &BleTransport::onCharacteristicChanged, qc);
            connect(m_service, &QLowEnergyService::characteristicRead,
                    this, &BleTransport::onCharacteristicRead, qc);
            connect(m_service, &QLowEnergyService::characteristicWritten,
                    this, [this](const QLowEnergyCharacteristic& c, const QByteArray& value) {
                        // Only the timestamp is taken on the emitting thread.
                        const qint64 signalAt = FirmwareWriteTiming::nowNs();
                        QMetaObject::invokeMethod(this, [this, c, value, signalAt]() {
                            onCharacteristicWritten(c, value, signalAt);
                        }, Qt::QueuedConnection);
                    }, Qt::DirectConnection);
            connect(m_service, &QLowEnergyService::descriptorWritten,
                    this, &BleTransport::onDescriptorWritten, qc);
            connect(m_service, &QLowEnergyService::errorOccurred,
                    this, [this](QLowEnergyService::ServiceError error) {
                const QString name = bleServiceErrorName(error);
                switch (error) {
                // OperationError is what every synchronous rejection sets, NOT
                // the per-operation errors below: qlowenergyservice.cpp in
                // discoverDetails (:581), readCharacteristic (:650),
                // writeCharacteristic (:724) and writeDescriptor. Unhandled, one
                // rejection held the slot for every device on the radio 5 s, or
                // 20 s during discovery.
                case QLowEnergyService::OperationError:
                case QLowEnergyService::CharacteristicWriteError:
                case QLowEnergyService::CharacteristicReadError:
                case QLowEnergyService::DescriptorWriteError: {
                    if (m_gattQueue->inFlightRequester() != this) {
                        log(QString("%1 with no operation of ours in flight — ignored").arg(name));
                        break;
                    }
                    // DescriptorWriteError is INFO because it is the #1819
                    // signal: CCCD writes rejected at +45 ms while a scale ran
                    // discovery, leaving a CONNECTED machine with no telemetry.
                    // A failed read or write is DEBUG; its exhaustion is the WARN.
                    const QString failed = QString("%1 on %2 — the operation failed and will be "
                                                   "retried if its budget allows")
                                               .arg(name, m_gattQueue->inFlightKey().toString().mid(1, 8));
                    if (error == QLowEnergyService::DescriptorWriteError)
                        info(failed);
                    else
                        log(failed);
                    // NOT a de1LinkFault: a single transient failure is normal
                    // even on capable hardware. Only exhaustion and teardown
                    // errors count toward the dual-HIGH signature (design D1).
                    m_operationTimeoutTimer.stop();
                    m_gattQueue->noteFailed(this);
                    break;
                }
                case QLowEnergyService::DescriptorReadError:
                    // Nothing here ever reads a descriptor, so this can only be
                    // a stack quirk about one we wrote. Genuinely noise.
                    log(QString("Descriptor read error (suppressed): %1").arg(name));
                    break;
                default:
                    // Logged as well as emitted, so the error a user reports is
                    // in the debug log they attach (#1586).
                    warn(QString("SERVICE ERROR: %1").arg(name));
                    emit errorOccurred(QString("Service error: %1").arg(name));
                    break;
                }
            }, qc);
            submitDiscovery();
        } else {
            warn("ERROR: createServiceObject() returned null for DE1 service UUID");
            emit errorOccurred("Failed to initialize DE1 service - try reconnecting");
        }
    }
}

void BleTransport::onServiceDiscoveryFinished() {
    if (!m_service) {
        // Android can return a stale cached service list. The reconnect ladder
        // retries the whole connect.
        warn(QStringLiteral("DE1 service not found after discovery"));
        emit errorOccurred(QStringLiteral("DE1 service not found. Try toggling Bluetooth off/on."));
        disconnect();
    } else {
        info(QStringLiteral("Service discovery complete — DE1 service found"));
    }
}

void BleTransport::onServiceStateChanged(QLowEnergyService::ServiceState state) {
    if (state == QLowEnergyService::InvalidService) {
        // Qt invalidates every service whenever an established link drops
        // (qlowenergycontroller_android.cpp:449-456), long after discovery
        // finished. That is the disconnect, already reported; only an
        // invalidation during our own discovery is a discovery failure.
        if (m_gattQueue->inFlightRequester() != this
            || m_gattQueue->inFlightKey() != DE1::SERVICE_UUID) {
            return;
        }
        // Definitive: otherwise discovery holds the whole radio for the full
        // DISCOVERY_TIMEOUT_MS.
        warn(QStringLiteral("DE1 service became invalid — characteristic discovery "
                            "cannot complete; the connection attempt will be retried"));
        m_operationTimeoutTimer.stop();
        m_gattQueue->noteFailed(this);
        return;
    }
    if (state == QLowEnergyService::RemoteServiceDiscovered) {
        completeOperation(DE1::SERVICE_UUID);
        emitQueueDrainedIfIdle();
        setupService();
        m_characteristicsReady = true;
        // INFO: its absence after "service found" is the fingerprint of a
        // half-open link.
        info(QString("Characteristics ready: %1 registered").arg(m_characteristics.size()));

#ifdef Q_OS_ANDROID
        // For the shutdown service: handles swipe-to-kill.
        if (m_controller) {
            storeDE1AddressForShutdown(m_controller->remoteAddress().toString());
        }
        // Start foreground service to prevent Samsung/OEM app killing
        startBleConnectionService();
        m_androidKeepalive = true;
#endif

        // connected() comes from the ready marker, once every subscription is
        // confirmed — see subscribeAll().
        subscribeAll();
    }
}

void BleTransport::onCharacteristicChanged(const QLowEnergyCharacteristic& c, const QByteArray& value) {
    m_notificationLiveness.restart();
    emit dataReceived(c.uuid(), value);
}

void BleTransport::onCharacteristicRead(const QLowEnergyCharacteristic& c, const QByteArray& value) {
    // Delivery first, so a consumer sees the value before anything else is
    // dispatched.
    onCharacteristicChanged(c, value);
    completeOperation(c.uuid());
    emitQueueDrainedIfIdle();
}

void BleTransport::onDescriptorWritten(const QLowEnergyDescriptor& descriptor, const QByteArray& value) {
    Q_UNUSED(value);
    // Ends the CCCD write holding the slot, and only that one: a late ACK for
    // an abandoned subscription would otherwise release whatever holds the slot
    // now, including another device's operation.
    if (descriptor != cccdFor(m_gattQueue->inFlightKey())) {
        // An unmatched CCCD ACK is what a stalled subscribe looks like from outside.
        log(QStringLiteral("Descriptor ACK did not match the subscribe in flight — ignored"));
        return;
    }
    completeOperation(m_gattQueue->inFlightKey());
    // main.cpp waits on this at exit to know the sleep and charger writes went
    // out. Last, because a consumer reached from a completion may enqueue.
    emitQueueDrainedIfIdle();
}

void BleTransport::onCharacteristicWritten(const QLowEnergyCharacteristic& c, const QByteArray& value,
                                            qint64 signalAtNs) {
    const qint64 enteredAt = FirmwareWriteTiming::nowNs();
    const bool measured = ownsInFlight(c.uuid())
        && c.uuid() == DE1::Characteristic::WRITE_TO_MMR
        && m_firmwareWriteTiming.acknowledged(value, signalAtNs ? signalAtNs : enteredAt, enteredAt);
    // Guarded: a late ACK for an already-abandoned write is precisely the
    // pattern of a sick link, and must not zero the consecutive-failure run.
    if (ownsInFlight(c.uuid())) noteWriteSucceeded();
    completeOperation(c.uuid());
    const qint64 releasedAt = measured ? FirmwareWriteTiming::nowNs() : 0;

    emit writeComplete(c.uuid(), value);
    const qint64 consumersFinishedAt = measured ? FirmwareWriteTiming::nowNs() : 0;
    emitQueueDrainedIfIdle();
    if (measured) {
        m_firmwareWriteTiming.callbackFinished(enteredAt, releasedAt, consumersFinishedAt,
                                                FirmwareWriteTiming::nowNs());
        if (m_firmwareWriteTiming.reportDue()) {
            const QString summary = m_firmwareWriteTiming.report(QStringLiteral("sample"));
            if (!summary.isEmpty()) log(summary);
        }
    }
}

// -- Private helpers --

void BleTransport::log(const QString& message) {
    DE1_LOG_TAGGED("BLE", message);
}

void BleTransport::info(const QString& message) {
    DE1_INFO_TAGGED("BLE", message);
}

void BleTransport::warn(const QString& message) {
    DE1_WARN_TAGGED("BLE", message);
}

bool BleTransport::setupController(const QBluetoothDeviceInfo& device) {
    m_controller = QLowEnergyController::createCentral(device, this);
    if (!m_controller) {
        warn("ERROR: Failed to create BLE controller!");
        emit errorOccurred("Failed to create BLE controller");
        return false;
    }

    // Queued: on iOS the callbacks arrive on the CoreBluetooth thread and
    // re-enter or crash.
    auto qc = Qt::QueuedConnection;
    connect(m_controller, &QLowEnergyController::connected,
            this, &BleTransport::onControllerConnected, qc);
    connect(m_controller, &QLowEnergyController::disconnected,
            this, &BleTransport::onControllerDisconnected, qc);
    connect(m_controller, &QLowEnergyController::errorOccurred,
            this, &BleTransport::onControllerError, qc);
    connect(m_controller, &QLowEnergyController::serviceDiscovered,
            this, &BleTransport::onServiceDiscovered, qc);
    connect(m_controller, &QLowEnergyController::discoveryFinished,
            this, &BleTransport::onServiceDiscoveryFinished, qc);
    // Qt's disconnected() fires only on Connected→Disconnected, NOT when an
    // attempt fails Connecting→Unconnected. Without the synthesized emission
    // DE1Device::m_connecting sticks at true and every later attempt bails
    // out as "already connecting" — the app never reconnects after a DE1 reboot.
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
        this->log(QString("Controller state: %1").arg(stateName));

        if (state == QLowEnergyController::ConnectingState) {
            m_connectWatchdogTimer.start();
        } else {
            m_connectWatchdogTimer.stop();
        }

        if (state == QLowEnergyController::UnconnectedState
            && !m_disconnectedEmittedForAttempt) {
            m_disconnectedEmittedForAttempt = true;
            this->log("Connection attempt failed — synthesizing disconnected()");
            emit disconnected();
        }
    }, qc);

    return true;
}

void BleTransport::setupService() {
    if (!m_service) return;

    const QList<QLowEnergyCharacteristic> chars = m_service->characteristics();
    // One line, not one per characteristic: the set is constant per firmware.
    //
    // 18 on a DE1+ running firmware v1358 (2026-08-30 SM-X210 session) — one
    // machine, not a protocol property. de1characteristics.h names only the 13
    // Decenza uses, so the device exposing more is expected.
    QStringList summary;
    summary.reserve(chars.size());
    for (const auto& c : chars) {
        m_characteristics[c.uuid()] = c;
        summary << QString("%1:%2")
                       .arg(c.uuid().toString().mid(1, 8))
                       .arg(static_cast<int>(c.properties()), 2, 16, QChar('0'));
    }
    log(QString("Chars (uuid:props) %1").arg(summary.join(u' ')));
}

void BleTransport::writeCharacteristic(const QBluetoothUuid& uuid, const QByteArray& data) {
    // Called only as a queued operation's issue step: every path out must reach
    // the platform or release the slot, or every device wedges.
    if (!linkAcceptsGattOperations(uuid, QStringLiteral("write"))) {
        m_gattQueue->noteFailed(this);
        return;
    }
    const bool firmwareChunk = uuid == DE1::Characteristic::WRITE_TO_MMR
        && DE1::Firmware::isChunk(data);
    if (uuid == DE1::Characteristic::FW_MAP_REQUEST)
        flushFirmwareWriteTiming(QStringLiteral("map-request"));
    if (firmwareChunk)
        m_firmwareWriteTiming.dispatched(data, FirmwareWriteTiming::nowNs(), m_gattQueue->pendingCount());
    m_service->writeCharacteristic(m_characteristics[uuid], data);
    if (firmwareChunk) m_firmwareWriteTiming.issued(FirmwareWriteTiming::nowNs());
}

void BleTransport::flushFirmwareWriteTiming(const QString& reason) {
    const QString summary = m_firmwareWriteTiming.report(reason);
    if (!summary.isEmpty()) log(summary);
    m_firmwareWriteTiming.reset();
}

bool BleTransport::linkAcceptsGattOperations(const QBluetoothUuid& uuid,
                                             const QString& verb) {
    if (!m_service || !m_characteristics.contains(uuid)) {
        log(QString("%1(%2) skipped - %3")
                .arg(verb, uuid.toString().mid(1, 8),
                     !m_service ? "no service" : "unknown characteristic"));
        return false;
    }
    // Controller state, not isConnected(), which also requires
    // m_characteristicsReady — connection-setup operations must still go through.
    // Handing anything to a torn-down QLowEnergyController crashes inside
    // DarwinBTCentralManager's write queue on the LE dispatch queue (iOS #1400,
    // symbolicated to the GATT write path).
    const auto controllerState = m_controller ? m_controller->state()
                                              : QLowEnergyController::UnconnectedState;
    if (controllerState != QLowEnergyController::ConnectedState
        && controllerState != QLowEnergyController::DiscoveredState) {
        log(QString("%1(%2) skipped - controller not connected (state %3)")
                .arg(verb, uuid.toString().mid(1, 8))
                .arg(static_cast<int>(controllerState)));
        return false;
    }
    return true;
}

void BleTransport::noteWriteAbandoned() {
    ++m_consecutiveWriteFailures;
    // The earliest evidence the link is not working: on an idle DE1 the 60 s
    // MMR keepalive is the only guaranteed write. Both episodes in debug-2.log
    // reached this line 22.5 s before Qt reported the controller Unconnected.
    evaluateLinkLiveness();
    if (m_consecutiveWriteFailures < WRITE_DEAD_LINK_THRESHOLD)
        return;

    if (m_writeDeadLinkReported) {
        if ((m_consecutiveWriteFailures - WRITE_DEAD_LINK_THRESHOLD) % WRITE_DEAD_LINK_RESTATE == 0) {
            warn(QString("DE1 link still not accepting writes: %1 consecutive "
                         "writes abandoned so far.")
                     .arg(m_consecutiveWriteFailures));
        }
        return;
    }

    m_writeDeadLinkReported = true;

    // Deliberately not corroborated against m_controller->state(). decaid
    // confirms with an OS connection-state query
    // (universal_ble_transport.dart:466-483), but Qt's state() reports only
    // what Qt believes, and Qt believing the link is up is the condition being
    // reported here.
    //
    // Written to stand alone: users and their AI assistants read these logs.
    warn(QString("DE1 link has stopped accepting writes: %1 consecutive writes "
                 "abandoned after exhausting their retries, while the link "
                 "still reports itself connected. Commands sent to the machine "
                 "are being discarded. If the DE1 also stops sending, the app "
                 "reconnects it automatically. While it is still sending, it "
                 "will not — reconnect the DE1 from the Connections page, or "
                 "over MCP with devices action=connect_machine.")
             .arg(m_consecutiveWriteFailures));
}

bool BleTransport::shouldRecoverAfterAbandonedWrite(qint64 silentMs) {
    // Two independent signals have to agree: a write has just exhausted its
    // retries (the only path here), and the DE1 has also stopped sending.
    //
    // No "leave it alone while the machine is busy" arm: its input would be
    // MachineState::phaseChanged, driven by the very notifications being
    // measured, so once the link went quiet the deferral would hold forever.
    return silentMs > NOTIFICATION_STALE_CORROBORATED_MS;
}

void BleTransport::evaluateLinkLiveness() {
    if (m_livenessTeardownStarted) return;
    if (!isConnected()) return;
    if (!m_notificationLiveness.isValid()) return;

    const qint64 silentMs = m_notificationLiveness.elapsed();
    if (!shouldRecoverAfterAbandonedWrite(silentMs)) return;

    warn(QString("DE1 has sent nothing for %1 ms and a write has just been abandoned, "
                 "while the link still reports itself connected. Reconnecting it — the "
                 "machine is not receiving commands in this state.")
             .arg(silentMs));
    // Deliberately NO de1LinkFault: it feeds the dual-HIGH scale-priority
    // latch, which persists across restarts and is KNOWN OVER-EAGER (#1691:
    // one keepalive exhaustion latched it on a desktop). A threshold on an
    // unmeasured cadence could permanently demote every scale to BALANCED.
    tearDownForReconnect();
}

void BleTransport::tearDownForReconnect() {
    m_livenessTeardownStarted = true;
    // Queued, never inline: this runs inside a GATT operation's failure
    // callback, and disconnect() tears down the controller it is unwinding from.
    QMetaObject::invokeMethod(this, [this]() {
        if (!isConnected()) {
            // The platform reported the drop first; its path owns the reconnect.
            log(QStringLiteral("teardown skipped — the link already went away on its own"));
            return;
        }
        disconnect();
        // No recovery line here: DE1Device::connectToDevice() builds a NEW
        // BleTransport per reconnect, and the reconnect is already at INFO.
    }, Qt::QueuedConnection);
}

void BleTransport::noteWriteSucceeded() {
    if (m_writeDeadLinkReported) {
        // INFO: the other half of a WARN the user has seen, carrying the peak.
        info(QString("DE1 link is accepting writes again. The run reached %1 "
                     "consecutive abandoned writes before recovering.")
                 .arg(m_consecutiveWriteFailures));
    }
    m_consecutiveWriteFailures = 0;
    m_writeDeadLinkReported = false;
}

void BleTransport::forgetWriteFailureState() {
    if (m_writeDeadLinkReported) {
        warn(QString("Link dropped while it had stopped accepting writes. The "
                     "run reached %1 consecutive abandoned writes.")
                 .arg(m_consecutiveWriteFailures));
    }
    m_consecutiveWriteFailures = 0;
    m_writeDeadLinkReported = false;
}

// -- The DE1's half of the shared GATT queue -----------------------------

QLowEnergyDescriptor BleTransport::cccdFor(const QBluetoothUuid& uuid) const {
    if (!m_service || !m_characteristics.contains(uuid)) return {};
    return m_characteristics[uuid].descriptor(
        QBluetoothUuid::DescriptorType::ClientCharacteristicConfiguration);
}

bool BleTransport::ownsInFlight(const QBluetoothUuid& uuid) const {
    return m_gattQueue->inFlightRequester() == this
           && m_gattQueue->inFlightKey() == uuid;
}

void BleTransport::completeOperation(const QBluetoothUuid& uuid) {
    if (!ownsInFlight(uuid)) return;
    m_operationTimeoutTimer.stop();
    m_gattQueue->noteSucceeded(this);
}

void BleTransport::emitQueueDrainedIfIdle() {
    if (m_gattQueue->inFlightRequester() == this) return;
    if (m_gattQueue->pendingCount(this) > 0) return;
    emit queueDrained();
}

BleGattQueue::Operation BleTransport::operationFor(const QBluetoothUuid& key,
                                                   const QString& verb,
                                                   std::function<void()> issue,
                                                   int timeoutMs) {
    BleGattQueue::Operation op;
    op.requester = this;
    op.key = key;
    op.label = QStringLiteral("%1 %2").arg(verb, key.toString().mid(1, 8));
    // Named, not positional: both fields are ints.
    op.policy.maxRetries = MAX_WRITE_RETRIES;
    op.policy.retryDelayMs = WRITE_RETRY_DELAY_MS;
    op.connectSetup = m_submittingConnectSetup;
    op.issue = [this, timeoutMs, ownedIssue = std::move(issue)]() {
        // Armed here so it covers retries too: the queue calls issue again for each.
        m_operationTimeoutTimer.start(timeoutMs);
        ownedIssue();
    };
    return op;
}

void BleTransport::submitWrite(const QBluetoothUuid& uuid, const QByteArray& data, bool toFront) {
    auto op = operationFor(uuid, QStringLiteral("write"), [this, uuid, data]() {
        writeCharacteristic(uuid, data);
    });
    op.onAbandoned = [this, uuid, data]() {
        m_operationTimeoutTimer.stop();
        warn(QString("Write FAILED after %1 retries (uuid=%2, %3 bytes)")
                 .arg(MAX_WRITE_RETRIES).arg(uuid.toString().mid(1, 8)).arg(data.size()));
        // No errorOccurred: the reconnect ladder takes over, and surfacing it
        // queued stale "Connection Error" modals behind the screensaver (#1423).
        //
        // Count BEFORE the emit: a synchronous de1LinkFault consumer reaching
        // disconnect() zeroes the counter.
        noteWriteAbandoned();
        flushFirmwareWriteTiming(QStringLiteral("write-abandoned"));
        emit writeAbandoned(uuid, data);
        emit de1LinkFault(QStringLiteral("write-failed"));
        emitQueueDrainedIfIdle();
    };
    if (toFront)
        m_gattQueue->submitFront(std::move(op));
    else
        m_gattQueue->submit(std::move(op));
}

void BleTransport::submitRead(const QBluetoothUuid& uuid) {
    // Queued, so a read after a write returns the post-write value.
    if (!m_service || !m_characteristics.contains(uuid)) {
        log(QString("read(%1) skipped - %2")
                .arg(uuid.toString().mid(1, 8), !m_service ? "no service" : "unknown characteristic"));
        return;
    }
    auto op = operationFor(uuid, QStringLiteral("read"), [this, uuid]() {
        // Re-checked at DISPATCH: the link can go down before the queued
        // forget() runs, and issuing then crashes inside DarwinBTCentralManager
        // (#1400/#1405).
        if (!linkAcceptsGattOperations(uuid, QStringLiteral("read"))) {
            m_gattQueue->noteFailed(this);
            return;
        }
        m_service->readCharacteristic(m_characteristics[uuid]);
    });
    op.onAbandoned = [this, uuid]() {
        m_operationTimeoutTimer.stop();
        // No de1LinkFault and no writeAbandoned: a lost read leaves a value
        // unknown; a lost write leaves the machine holding the wrong one.
        warn(QString("Read FAILED after %1 retries (uuid=%2)")
                 .arg(MAX_WRITE_RETRIES).arg(uuid.toString().mid(1, 8)));
        emitQueueDrainedIfIdle();
    };
    m_gattQueue->submit(std::move(op));
}

bool BleTransport::submitSubscribe(const QBluetoothUuid& uuid, bool required) {
    // Checked at submission, not at issue: the characteristic map is complete
    // before subscribeAll() runs, so these are permanent facts about this
    // connection. A failure HERE reaches failRequiredStream() before the ready
    // marker is queued, so the caller must stop on false or the machine
    // reports CONNECTED with STATE_INFO never enabled (#1819).
    if (!m_service || !m_characteristics.contains(uuid)) {
        // DEBUG: expected during teardown, and not a fault of the link.
        log(QString("subscribe(%1) skipped - %2")
                .arg(uuid.toString().mid(1, 8), !m_service ? "no service" : "unknown characteristic"));
        // Skipped streams count too, or the ready marker's list is false.
        m_streamsNotEnabled.append(uuid.toString().mid(1, 8));
        if (required) failRequiredStream(uuid);
        return false;
    }
    if (!cccdFor(uuid).isValid()) {
        warn(QString("subscribe(%1) FAILED - CCCD descriptor not found")
                 .arg(uuid.toString().mid(1, 8)));
        m_streamsNotEnabled.append(uuid.toString().mid(1, 8));
        if (required) failRequiredStream(uuid);
        return false;
    }

    auto op = operationFor(uuid, QStringLiteral("subscribe"), [this, uuid]() {
        // A CCCD enable IS a write, so the dead-link crash path applies.
        if (!linkAcceptsGattOperations(uuid, QStringLiteral("subscribe"))) {
            m_gattQueue->noteFailed(this);
            return;
        }
        m_service->writeDescriptor(cccdFor(uuid), QByteArray::fromHex("0100"));
    });
    op.onAbandoned = [this, uuid, required]() {
        m_operationTimeoutTimer.stop();
        warn(QString("Could not enable notifications for %1 after %2 retries")
                 .arg(uuid.toString().mid(1, 8)).arg(MAX_WRITE_RETRIES));
        m_streamsNotEnabled.append(uuid.toString().mid(1, 8));
        if (required) failRequiredStream(uuid);
        emitQueueDrainedIfIdle();
    };
    m_gattQueue->submit(std::move(op));
    return true;
}

void BleTransport::failRequiredStream(const QBluetoothUuid& uuid) {
    // Written to stand alone, for users and their AI assistants (#1819).
    warn(QString("DE1 connection failed: %1 is a stream the machine cannot be "
                 "used without, and notifications for it could not be enabled. "
                 "Without it there is no live chart, no shot detection and no "
                 "stop-at-weight, so the connection is being failed rather than "
                 "reported as working. Reconnecting is what clears this — from "
                 "the Connections page, or over MCP with devices action=connect_machine.")
             .arg(uuid.toString().mid(1, 8)));

    // evaluateBleWedge() needs a fault on record before it will act on a DE1
    // stuck mid-subscribe with a scale connected.
    emit de1LinkFault(QStringLiteral("subscribe-failed"));

    // Drops the ready marker with the rest, which is how "do not report
    // connected" is expressed.
    m_gattQueue->forget(this);
    // Valid once connected() has gone out or any notification has arrived. A failure
    // before both leaves the link up, never reported as connected.
    if (m_notificationLiveness.isValid()) tearDownForReconnect();
}

void BleTransport::submitDiscovery() {
    // Discovery occupies the same radio: in #1819 the DE1's rejected CCCD
    // writes ran against a peripheral in discovery. Keyed by the service,
    // which is what RemoteServiceDiscovered reports.
    const QScopedValueRollback<bool> setup(m_submittingConnectSetup, true);
    auto op = operationFor(DE1::SERVICE_UUID, QStringLiteral("discover"), [this]() {
        if (!m_service) {
            log(QStringLiteral("Characteristic discovery skipped - no service"));
            m_gattQueue->noteFailed(this);
            return;
        }
        log("Starting characteristic discovery for DE1 service");
        m_service->discoverDetails();
    }, BleGatt::DISCOVERY_TIMEOUT_MS);
    op.onAbandoned = [this]() {
        m_operationTimeoutTimer.stop();
        // Not a de1LinkFault: nothing was written and nothing was lost.
        warn(QStringLiteral("Characteristic discovery did not complete — the "
                            "connection attempt will be retried"));
        emitQueueDrainedIfIdle();
    };
    m_gattQueue->submit(std::move(op));
}

void BleTransport::submitReadyMarker() {
    BleGattQueue::Operation op;
    op.requester = this;
    op.label = QStringLiteral("de1 ready");
    op.connectSetup = true;
    op.issue = [this]() {
        if (m_streamsNotEnabled.isEmpty()) {
            info(QStringLiteral("DE1 telemetry live: state, shot samples, water level, "
                                "MMR responses, temperatures, calibration replies"));
        } else {
            info(QString("DE1 telemetry live except %1 — that stream will not update "
                         "until the next reconnect")
                     .arg(m_streamsNotEnabled.join(QStringLiteral(", "))));
        }
        // Baselined here so a link that never pushes a single notification
        // also ages out as a zombie.
        m_notificationLiveness.start();
        m_livenessTeardownStarted = false;
        emit connected();
        // Issues nothing to the platform, so nothing else will ever end it.
        m_gattQueue->noteSucceeded(this);
    };
    m_gattQueue->submit(std::move(op));
}
