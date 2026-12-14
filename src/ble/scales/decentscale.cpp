#include "decentscale.h"
#include "scalelogging.h"
#include "../protocol/de1characteristics.h"
#include "../protocol/decentscaleprotocol.h"
#include <algorithm>
#include <QDateTime>
#include <QTimer>

#define DECENT_LOG(msg)  SCALE_LOG("DecentScale", msg)
#define DECENT_INFO(msg) SCALE_INFO("DecentScale", msg)
#define DECENT_WARN(msg) SCALE_WARN("DecentScale", msg)

namespace {
// Used by the poll and the disconnect flush, which LogCollapse matches by text.
// Doubles as the collapse KEY — safe only while this is the file's one
// collapsed line.
inline QString batteryPollText() {
    return QStringLiteral("Polling battery (display-on refresh)");
}
}  // namespace

DecentScale::DecentScale(ScaleBleTransport* transport, QObject* parent)
    : ScaleDevice(parent)
    , m_transport(transport)
{
    if (m_transport) {
        m_transport->setParent(this);

        connect(m_transport, &ScaleBleTransport::connected,
                this, &DecentScale::onTransportConnected);
        connect(m_transport, &ScaleBleTransport::disconnected,
                this, &DecentScale::onTransportDisconnected);
        connect(m_transport, &ScaleBleTransport::error,
                this, &DecentScale::onTransportError);
        connect(m_transport, &ScaleBleTransport::notificationsIssued,
                this, &DecentScale::onNotificationsIssued);
        connect(m_transport, &ScaleBleTransport::serviceDiscovered,
                this, &DecentScale::onServiceDiscovered);
        connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
                this, &DecentScale::onServicesDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
                this, &DecentScale::onCharacteristicsDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicChanged,
                this, &DecentScale::onCharacteristicChanged);
    }
}

DecentScale::~DecentScale() {
    stopWatchdog();
    stopHeartbeat();
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
}

void DecentScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        DECENT_WARN("connectToDevice called with no transport");
        return;
    }

    // A connect over a live connection would otherwise leave the watchdog
    // running against cleared m_characteristicsReady, silently dropping
    // command writes while weight still flows.
    stopWatchdog();
    stopHeartbeat();

    m_name = device.name();
    m_serviceFound = false;
    m_characteristicsReady = false;

    m_transport->connectToDevice(device);
}

void DecentScale::onTransportConnected() {
    m_transport->discoverServices();
}

void DecentScale::onTransportDisconnected() {
    DECENT_LOG(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED);  // ScaleDevice reports the drop
    stopWatchdog();
    stopHeartbeat();
    // Blocks writes to a dead transport and keeps wake() (DE1 wake path) from
    // restarting the heartbeat/watchdog on a disconnected scale (#1519).
    m_serviceFound = false;
    m_characteristicsReady = false;
    if (m_checksumDisabled) {
        DECENT_LOG("Checksum validation re-enabled on disconnect");
    }
    m_consecutiveChecksumFailures = 0;
    m_checksumDisabled = false;
    if (!m_firmwareVersion.isEmpty()) {
        m_firmwareVersion.clear();
        emit firmwareVersionChanged();
    }
    m_lastBatteryByte = -1;
    m_ticksSinceBatteryPoll = 0;
    m_lcdOn = true;
    {
        const LogCollapse::Collapsed collapsed =
            m_pollLog.flush(batteryPollText(), QDateTime::currentMSecsSinceEpoch());
        if (collapsed.suppressed > 0)
            DECENT_LOG(batteryPollText() + LogCollapse::suffix(collapsed));
    }
    for (const auto& [shape, collapsed] :
         m_frameShapeLog.flushAll(QDateTime::currentMSecsSinceEpoch())) {
        DECENT_LOG(shape + LogCollapse::suffix(collapsed));
    }
    setConnected(false);
}

void DecentScale::onTransportError(const QString& message) {
    DECENT_WARN(QString("Transport error: %1").arg(message));
    // error() also covers transient per-operation failures on a live link.
    // Tearing down on every one parks the app on "disconnected" over a
    // streaming link that the scan-based ladder can't recover (a connected
    // peripheral doesn't advertise). isConnected() lags the async disconnect,
    // so it is not the dead-link detector — the watchdog is. Setup-phase
    // errors are bounded by BLEManager's 20s connection timeout (#1519).
    if (!m_transport || !m_transport->isConnected()) {
        onTransportDisconnected();
    }
}

void DecentScale::onServiceDiscovered(const QBluetoothUuid& uuid) {
    if (uuid == Scale::Decent::SERVICE) {
        m_serviceFound = true;
    }
}

void DecentScale::onServicesDiscoveryFinished() {
    if (!m_serviceFound) {
        DECENT_WARN("Decent Scale service not found");
        m_transport->disconnectFromDevice();
        // The Qt transport never emits disconnected() here — see
        // onWatchdogFired() (#1519).
        onTransportDisconnected();
        return;
    }
    m_transport->discoverCharacteristics(Scale::Decent::SERVICE);
}

void DecentScale::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (serviceUuid != Scale::Decent::SERVICE) return;
    if (m_characteristicsReady) {
        DECENT_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }

    DECENT_LOG("Characteristics discovered");
    m_characteristicsReady = true;

    // BEFORE setConnected(), whose connectedChanged() is SYNCHRONOUS
    // (scaledevice.cpp): main.cpp's handler re-enters wake() when
    // scaleLcdRestorePending is set. With the flag still false, wake() would
    // arm the watchdog ~300 ms before the notify-enable is even submitted; at
    // 1000 ms it expires, re-enables — the duplicate CCCD write #1885 removed
    // the 400 ms repeat to avoid — and ten of those force-disconnect a healthy
    // scale.
    m_watchdogArmPending = true;

    setConnected(true);

    startHeartbeat();

    // de1app's wake sequence; the second LCD command covers a dropped first.
    // de1app also re-enables notifications at 400ms "for reliability". Not
    // here: under the shared GATT queue it is a second CCCD write behind an
    // undispatched first. Measured on a tablet with the DE1 connecting
    // concurrently, the two enables dispatched 1161 ms and 1097 ms after
    // queuing — the session's only Bluetooth warning. An enable the scale
    // ignored is caught by the watchdog, which re-enables on each retry.

    DECENT_LOG("Starting de1app-style wake sequence");

    sendHeartbeat();

    // Both LCD steps are skipped while displayHeldOff() (a connect under the
    // screensaver).
    QTimer::singleShot(200, this, [this]() {
        if (!m_transport || !m_characteristicsReady || displayHeldOff()) return;
        DECENT_LOG("Sending wake/LCD command (200ms)");
        wake();
    });

    QTimer::singleShot(300, this, [this]() {
        if (!m_transport || !m_characteristicsReady) return;
        enableWeightNotifications("300ms");
        armWatchdogIfEnableNeverIssues();
    });

    QTimer::singleShot(500, this, [this]() {
        if (!m_transport || !m_characteristicsReady || displayHeldOff()) return;
        DECENT_LOG("Sending wake/LCD command again (500ms)");
        wake();
    });

    // The watchdog is NOT armed here but in onNotificationsIssued(): with the
    // DE1 connecting, the enable queues behind its connect burst (measured:
    // called at 7.221 s, dispatched at 8.483 s), so a watchdog armed here
    // expired 50 ms BEFORE the scale was asked anything.

    QTimer::singleShot(2000, this, [this]() {
        if (!m_transport || !m_characteristicsReady) return;
        DECENT_LOG("Sending heartbeat (2000ms)");
        sendHeartbeat();
    });
}

// An enable that fails BEFORE dispatch arms nothing: m_watchdogArmPending stays
// set, wake() is gated on it, and the watchdog never fires — the app believes a
// scale is connected that will never report a weight (#1519). Four paths in
// QtScaleBleTransport::enableNotifications fail without notificationsIssued
// (link not ready — live during the DE1's connect burst — service missing,
// characteristic invalid, no CCCD; CoreBluetooth likewise), plus an operation
// the queue never dispatches.
//
// TIMED FROM SUBMISSION, and generous: submitted at 300 ms with up to 1161 ms
// of queue wait means dispatch at ~1461 ms, and tripping early WARNs falsely
// and queues a second CCCD write. Past the transport's own operation clock
// (OPERATION_TIMEOUT_MS, 5 s) plus margin, the queue has abandoned the
// operation or is wedged.
void DecentScale::armWatchdogIfEnableNeverIssues() {
    QTimer::singleShot(kEnableIssueBudgetMs, this, [this]() {
        if (!m_transport || !m_characteristicsReady) return;
        if (!m_watchdogArmPending) return;  // the enable issued; nothing to do
        DECENT_WARN(QString("Notify-enable was never issued to the radio within %1 ms — "
                            "arming the watchdog anyway so its retry can re-enable")
                        .arg(kEnableIssueBudgetMs));
        m_watchdogArmPending = false;
        startWatchdog();
    });
}

void DecentScale::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid,
                                          const QByteArray& value) {
    if (characteristicUuid == Scale::Decent::READ) {
        // Only a DECODED frame feeds the watchdog: a scale sending frames we
        // can't read (e.g. ADS debug mode) must not look alive while the weight
        // is frozen and stop-at-weight never fires.
        if (parseWeightData(value))
            tickleWatchdog();
    }
}

void DecentScale::logFrameShapeOnce(const QString& shape, const QByteArray& data) {
    const QString line = scaleFrameShapeLine(m_frameShapeLog, shape, data,
                                             QDateTime::currentMSecsSinceEpoch());
    if (!line.isEmpty())
        DECENT_LOG(line);
}

bool DecentScale::parseWeightData(const QByteArray& data) {
    if (data.size() < 2) {
        logFrameShapeOnce(QString("Undersized frame, %1 bytes").arg(data.size()), data);
        return false;
    }

    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.constData());

    uint8_t command = d[1];

    // Dispatch on LENGTH before checksum, so an undecodable frame never spends
    // the v1 auto-disable budget. One notification is exactly one frame, hence
    // the exact form (notifiedFrameLength() suits the USB stream framer).
    const qsizetype frameLen = DecentScaleProtocol::notifiedFrameLengthExact(command, data.size());
    if (frameLen == 0) {
        logFrameShapeOnce(QString("Undecodable frame, type 0x%1, %2 bytes")
                              .arg(command, 2, 16, QChar('0'))
                              .arg(data.size()),
                          data);
        return false;
    }
    if (command == DecentScaleProtocol::TypeAdsDebug) {
        // Not decoded; logged because ADS debug mode persists until cleared or
        // reboot, so Decenza can meet a scale already in it.
        logFrameShapeOnce(QStringLiteral("ADS debug frame (type 0x25)"), data);
        return false;
    }

    // LED response (0x0A) uses all 7 bytes for data, leaving no room for a checksum.
    // See: https://github.com/Kulitorum/Decenza/issues/560
    // Original Decent Scale (v1) does not compute checksums correctly — auto-disable
    // after consecutive failures. See: https://github.com/Kulitorum/Decenza/issues/630
    if (command != DecentScaleProtocol::TypeLedResponse && !m_checksumDisabled) {
        if (!DecentScaleProtocol::checksumMatches(data, frameLen)) {
            m_consecutiveChecksumFailures++;
            if (m_consecutiveChecksumFailures >= kChecksumFailureThreshold) {
                m_checksumDisabled = true;
                DECENT_WARN("Checksum validation disabled — scale may be original Decent Scale (non-HDS)");
            } else {
                DECENT_WARN(QString("Invalid checksum on type 0x%1, dropping packet (%2/%3)")
                            .arg(command, 2, 16, QChar('0'))
                            .arg(m_consecutiveChecksumFailures)
                            .arg(kChecksumFailureThreshold));
                return false;
            }
        } else {
            m_consecutiveChecksumFailures = 0;
        }
    }

    if (command == DecentScaleProtocol::TypeWeight || command == DecentScaleProtocol::TypeWeightAlt) {
        int16_t weightRaw = (static_cast<int16_t>(d[2]) << 8) | d[3];
        double weight = weightRaw / 10.0;  // Weight in grams
        setWeight(weight);
    } else if (command == DecentScaleProtocol::TypeLedResponse && d[0] == DecentScaleProtocol::PacketHeader) {
        // LED response packet (openscale/HDS format):
        // [0]=0x03 header, [1]=0x0A type, [2-3]=weight, [4]=battery, [5-6]=firmware version
        // Battery: 0-100 = percentage, 0xFF = charging
        uint8_t battByte = d[4];
        if (battByte <= 100) {
            setCharging(false);
            setBatteryLevel(battByte);
        } else if (battByte == 0xFF) {
            setCharging(true);
            setBatteryLevel(100);  // Keep "100" reporting so existing UI bindings don't regress
        }
        // Raw packet logged on first sight and on change, so a "battery looks
        // wrong" report can be diagnosed.
        const int battInt = static_cast<int>(battByte);
        if (m_lastBatteryByte != battInt) {
            const QString packet = QStringLiteral("%1 %2 %3 %4 %5 %6 %7")
                .arg(d[0], 2, 16, QLatin1Char('0'))
                .arg(d[1], 2, 16, QLatin1Char('0'))
                .arg(d[2], 2, 16, QLatin1Char('0'))
                .arg(d[3], 2, 16, QLatin1Char('0'))
                .arg(d[4], 2, 16, QLatin1Char('0'))
                .arg(d[5], 2, 16, QLatin1Char('0'))
                .arg(d[6], 2, 16, QLatin1Char('0'));
            if (m_lastBatteryByte < 0) {
                DECENT_LOG(QString("Battery byte d[4]=0x%1 (%2) — LED response raw: %3")
                           .arg(battByte, 2, 16, QLatin1Char('0'))
                           .arg(battInt)
                           .arg(packet));
            } else {
                // DEBUG: 62 -> 61 is routine discharge, not a fault.
                DECENT_LOG(QString("Battery byte changed: 0x%1 -> 0x%2 (%3 -> %4) — LED response raw: %5")
                            .arg(m_lastBatteryByte, 2, 16, QLatin1Char('0'))
                            .arg(battByte, 2, 16, QLatin1Char('0'))
                            .arg(m_lastBatteryByte)
                            .arg(battInt)
                            .arg(packet));
            }
            m_lastBatteryByte = battInt;
        }
        // Firmware version: bytes [5-6], encoded per openscale (HDS)
        // include/decent_protocol.h buildLedResponsePacket — byte [5] is
        // BCD-packed major (00..99), byte [6] is (minor << 4) | patch. A patch
        // above 15 corrupts the minor nibble (3.1.17 reads as 3.1.1);
        // HdsFirmwareUpdateController resolves that against the catalog.
        // Source `FW: 3.0.9` → 0x03 0x09.
        const QString version = DecentScaleProtocol::decodeHdsFirmwareVersion(d[5], d[6]);
        if (m_firmwareVersion != version) {
            DECENT_LOG(QString("Firmware version: %1 (raw 0x%2 0x%3)")
                           .arg(version)
                           .arg(d[5], 2, 16, QLatin1Char('0'))
                           .arg(d[6], 2, 16, QLatin1Char('0')));
            m_firmwareVersion = version;
            emit firmwareVersionChanged();
        }
    } else if (command == 0xAA) {
        int button = d[2];
        emit buttonPressed(button);
    } else {
        // A validly checksummed frame we don't read: not evidence the feed is alive.
        logFrameShapeOnce(QString("Unhandled frame type 0x%1")
                              .arg(command, 2, 16, QChar('0')),
                          data);
        return false;
    }
    return true;
}

void DecentScale::sendKeepAlive() {
    // The 1s heartbeat is the keep-alive; the watchdog detects stale data.
}

void DecentScale::onNotificationsIssued(const QBluetoothUuid& characteristicUuid) {
    if (characteristicUuid != Scale::Decent::READ) return;

    if (m_watchdogArmPending) {
        // startWatchdog() resets the retry counter: right once per sequence.
        m_watchdogArmPending = false;
        startWatchdog();
        return;
    }

    // A later enable (the watchdog's own retry): restart the countdown, but not
    // via startWatchdog(), whose counter reset would let it retry forever.
    if (m_watchdogTimer && m_watchdogTimer->isActive()) {
        m_watchdogTimer->start(m_watchdogUpdatesSeen ? kWatchdogTickleTimeoutMs
                                                     : kWatchdogFirstTimeoutMs);
    }
}

void DecentScale::enableWeightNotifications(const QString& reason) {
    if (!m_transport || !m_characteristicsReady) return;
    DECENT_LOG(QString("Enabling notifications (%1)").arg(reason));
    m_transport->enableNotifications(Scale::Decent::SERVICE, Scale::Decent::READ);
}

void DecentScale::startWatchdog() {
    // Already running: leave it alone. A second arm would restore the whole
    // retry budget and forget weight had been seen. Build 3574's log shows two
    // arms 198 ms apart: the enable issued at 5.040 s, then the 500 ms wake()
    // armed again at 5.238 s (reachable since #1885). Guarded here, not per
    // caller, because there are three callers.
    if (m_watchdogTimer && m_watchdogTimer->isActive()) return;

    if (!m_watchdogTimer) {
        m_watchdogTimer = new QTimer(this);
        m_watchdogTimer->setSingleShot(true);
        connect(m_watchdogTimer, &QTimer::timeout, this, &DecentScale::onWatchdogFired);
    }
    m_watchdogUpdatesSeen = false;
    m_watchdogRetries = 0;
    m_watchdogTimer->start(kWatchdogFirstTimeoutMs);
    DECENT_LOG(QString("Watchdog started (initial %1ms timeout)").arg(kWatchdogFirstTimeoutMs));
}

void DecentScale::stopWatchdog() {
    if (m_watchdogTimer) {
        m_watchdogTimer->stop();
    }
    m_watchdogUpdatesSeen = false;
    m_watchdogRetries = 0;
    // Else a later sequence's enable would arm for a connection that is gone.
    m_watchdogArmPending = false;
}

void DecentScale::tickleWatchdog() {
    // A stray notification after stopWatchdog() must not resurrect supervision:
    // on a sleeping scale it would exhaust its retries and force-disconnect.
    if (!m_watchdogTimer || !m_watchdogTimer->isActive()) return;
    m_watchdogUpdatesSeen = true;
    m_watchdogRetries = 0;
    m_watchdogTimer->start(kWatchdogTickleTimeoutMs);
}

void DecentScale::onWatchdogFired() {
    if (!m_transport || !m_characteristicsReady) {
        DECENT_WARN("Watchdog fired but transport/characteristics not ready — stopping watchdog");
        stopWatchdog();
        return;
    }

    m_watchdogRetries++;

    if (!m_watchdogUpdatesSeen) {
        DECENT_WARN(QString("Watchdog: no initial weight data (retry %1/%2)")
                    .arg(m_watchdogRetries).arg(kWatchdogMaxRetries));
    } else {
        DECENT_WARN(QString("Watchdog: weight data stale for >%1ms (retry %2/%3)")
                    .arg(kWatchdogTickleTimeoutMs).arg(m_watchdogRetries).arg(kWatchdogMaxRetries));
    }

    if (m_watchdogRetries >= kWatchdogMaxRetries) {
        DECENT_WARN("Watchdog: max retries exhausted, disconnecting scale for reconnection");
        stopWatchdog();
        stopHeartbeat();
        m_transport->disconnectFromDevice();
        // The Qt transport's disconnectFromDevice() never emits disconnected()
        // (it severs the controller's signals first), so run the handling
        // directly: main.cpp's reconnect ladder is gated on connectedChanged,
        // and without it the scale stays "connected" forever (#1519).
        // CoreBluetooth DOES deliver a late disconnected(), so this must stay
        // idempotent.
        onTransportDisconnected();
        return;
    }

    enableWeightNotifications(QString("watchdog retry %1").arg(m_watchdogRetries));
    if (m_watchdogTimer) {
        m_watchdogTimer->start(m_watchdogUpdatesSeen ? kWatchdogTickleTimeoutMs : kWatchdogFirstTimeoutMs);
    }
}

void DecentScale::sendCommand(const QByteArray& command) {
    if (!m_transport || !m_characteristicsReady) {
        // A dropped tare/timer command is invisible in the UI.
        DECENT_LOG(QString("Command 0x%1 dropped - not connected")
                   .arg(command.isEmpty() ? 0 : static_cast<uint8_t>(command[0]),
                        2, 16, QChar('0')));
        return;
    }

    QByteArray packet(7, 0);
    packet[0] = 0x03;  // Model byte

    for (int i = 0; i < std::min(command.size(), qsizetype(5)); i++) {
        packet[i + 1] = command[i];
    }

    packet[6] = DecentScaleProtocol::calculateXor(packet);

    m_transport->writeCharacteristic(Scale::Decent::SERVICE, Scale::Decent::WRITE, packet);
}

void DecentScale::tare() {
    sendCommand(QByteArray::fromHex("0F0100"));
}

void DecentScale::startTimer() {
    sendCommand(QByteArray::fromHex("0B0300"));
}

void DecentScale::stopTimer() {
    sendCommand(QByteArray::fromHex("0B0000"));
}

void DecentScale::resetTimer() {
    sendCommand(QByteArray::fromHex("0B0200"));
}

void DecentScale::startFirmwareUpdate(const QString& targetVersion) {
    if (!supportsFirmwareUpdate()) {
        DECENT_WARN(DecentScaleProtocol::firmwareUpdateUnknownVersionMessage());
        return;
    }
    // The version is required: a bare command starts the scale's own picker.
    // See DecentScaleProtocol::buildTargetedFirmwareUpdateCommand.
    const QByteArray command = DecentScaleProtocol::buildTargetedFirmwareUpdateCommand(targetVersion);
    if (command.isEmpty()) {
        DECENT_WARN(DecentScaleProtocol::firmwareUpdateBadTargetMessage(targetVersion));
        return;
    }
    DECENT_INFO(DecentScaleProtocol::firmwareUpdateStartingMessage(targetVersion));
    // Padding to 7 bytes is fine: one write reaches one handler, which reads
    // data[2..4] for a targeted 0x1B (openscale include/ble.h), and its length
    // check is a minimum (include/decent_protocol.h, decentRequireLength `>=`).
    sendCommand(command);
}

void DecentScale::sleep() {
    stopWatchdog();
    stopHeartbeat();
    m_lcdOn = false;
    if (!m_transport || !m_characteristicsReady) {
        emit sleepCompleted();
        return;
    }
    connect(m_transport, &ScaleBleTransport::characteristicWritten,
            this, [this]() { emit sleepCompleted(); },
            Qt::SingleShotConnection);
    sendCommand(QByteArray::fromHex("0A0200"));
}

void DecentScale::wake() {
    // LCD on, grams mode. Must match de1app: 03 0A 01 01 00 01 [xor]
    sendCommand(QByteArray::fromHex("0A01010001"));
    m_lcdOn = true;

    if (m_characteristicsReady) {
        startHeartbeat();
        // Not while an enable is still on its way: in the CONNECT sequence
        // (200 ms and 500 ms) that clock would time an LCD command. Measured on
        // a tablet: armed at 6.412 by the 500 ms wake, expired at 7.412, the
        // enable reached the radio at 7.690 — 278 ms too early.
        if (!m_watchdogArmPending) startWatchdog();
    }
}

void DecentScale::disableLcd() {
    // Unlike sleep(), keeps the scale powered.
    if (m_lcdOn)
        DECENT_LOG("LCD-off command requested (scale stays powered)");
    sendCommand(QByteArray::fromHex("0A0000"));
    m_lcdOn = false;
}

void DecentScale::sendHeartbeat() {
    // From de1app.
    sendCommand(QByteArray::fromHex("0A03FFFF"));
}

void DecentScale::startHeartbeat() {
    // The connect sequence also calls this from each wake() (200 ms, 500 ms);
    // restarting would falsely log and reset the battery-poll count.
    if (m_heartbeatTimer && m_heartbeatTimer->isActive()) return;

    if (!m_heartbeatTimer) {
        m_heartbeatTimer = new QTimer(this);
        m_heartbeatTimer->setInterval(1000);  // de1app's rate
        connect(m_heartbeatTimer, &QTimer::timeout, this, [this]() {
            // No pause during DE1 discovery (#1176): both sides are queued
            // operations, so the write waits its turn.
            if (!m_characteristicsReady) return;
            sendHeartbeat();
            // Heartbeat alone never produces the LED-response battery reply.
            if (++m_ticksSinceBatteryPoll >= kBatteryPollHeartbeatTicks) {
                m_ticksSinceBatteryPoll = 0;
                if (m_lcdOn) {
                    // Only the line is collapsed (m_pollLog), never the command.
                    const QString pollText = batteryPollText();
                    LogCollapse::Collapsed collapsed;
                    if (m_pollLog.shouldLog(pollText, pollText,
                                            QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
                        DECENT_LOG(pollText + LogCollapse::suffix(collapsed));
                    }
                    sendCommand(QByteArray::fromHex("0A01010001"));
                }
            }
        });
    }
    DECENT_LOG("Starting heartbeat timer");
    m_ticksSinceBatteryPoll = 0;
    m_heartbeatTimer->start();
}

void DecentScale::stopHeartbeat() {
    if (m_heartbeatTimer) {
        DECENT_LOG("Stopping heartbeat timer");
        m_heartbeatTimer->stop();
    }
}

