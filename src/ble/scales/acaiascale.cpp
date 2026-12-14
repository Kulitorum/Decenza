#include "acaiascale.h"
#include "../protocol/de1characteristics.h"
#include "scalelogging.h"
#include <cmath>

#define ACAIA_LOG(msg)  SCALE_LOG("AcaiaScale", msg)
#define ACAIA_INFO(msg) SCALE_INFO("AcaiaScale", msg)
#define ACAIA_WARN(msg) SCALE_WARN("AcaiaScale", msg)

AcaiaScale::AcaiaScale(ScaleBleTransport* transport, QObject* parent)
    : ScaleDevice(parent)
    , m_transport(transport)
{
    if (m_transport) {
        m_transport->setParent(this);

        connect(m_transport, &ScaleBleTransport::connected,
                this, &AcaiaScale::onTransportConnected);
        connect(m_transport, &ScaleBleTransport::disconnected,
                this, &AcaiaScale::onTransportDisconnected);
        connect(m_transport, &ScaleBleTransport::error,
                this, &AcaiaScale::onTransportError);
        connect(m_transport, &ScaleBleTransport::serviceDiscovered,
                this, &AcaiaScale::onServiceDiscovered);
        connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
                this, &AcaiaScale::onServicesDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
                this, &AcaiaScale::onCharacteristicsDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicChanged,
                this, &AcaiaScale::onCharacteristicChanged);
    }

    m_heartbeatTimer = new QTimer(this);
    connect(m_heartbeatTimer, &QTimer::timeout, this, &AcaiaScale::sendHeartbeat);

    m_initTimer = new QTimer(this);
    connect(m_initTimer, &QTimer::timeout, this, &AcaiaScale::onInitTimer);
}

AcaiaScale::~AcaiaScale() {
    stopAllTimers();
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
}

void AcaiaScale::stopAllTimers() {
    m_heartbeatTimer->stop();
    m_initTimer->stop();
}

void AcaiaScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        ACAIA_WARN("connectToDevice called with no transport");
        return;
    }

    // A stray scaleDiscovered must not run the reset below on a live link,
    // which would stop the heartbeat and block every write.
    //
    // A duplicate connect while the link is still coming up is NOT guarded here:
    // QtScaleBleTransport::connectToDevice debounces it on live controller state
    // (CoreBluetoothScaleBleTransport does not, so on iOS/macOS it still resets).
    // Guards read live transport state, never a latched flag — a latched one
    // refused every attempt for the life of the process (#1669). Decaid does the
    // same (acaia_scale.dart onConnect).
    if (isConnected()) {
        ACAIA_LOG("Already connected, ignoring duplicate request");
        return;
    }
    if (m_transport && m_transport->isConnected()) {
        // Linked but no weight ever arrived: the handshake is wedged. WARN, as a
        // repeat is the fingerprint of a scale that connects and stays mute.
        ACAIA_WARN("Connect requested while the link is up but no weight has arrived; "
                   "ignoring. Repeats here mean the handshake is wedged.");
        return;
    }

    stopAllTimers();

    m_isPyxis = false;
    m_pyxisServiceFound = false;
    m_ipsServiceFound = false;
    m_characteristicsReady = false;
    m_receivingNotifications = false;
    m_weightReceived = false;
    m_identRetryCount = 0;
    m_infoFrameCount = 0;
    m_resyncLogged = false;
    m_badBatteryLogged = false;
    m_buffer.clear();

    m_name = device.name();
    m_transport->connectToDevice(device);
}

void AcaiaScale::onTransportConnected() {
    ACAIA_LOG(DECENZA_BLE_MSG_TRANSPORT_CONNECTED);
    m_transport->discoverServices();
}

void AcaiaScale::onTransportDisconnected() {
    ACAIA_LOG(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED);  // ScaleDevice reports the drop
    stopAllTimers();
    m_weightReceived = false;
    m_characteristicsReady = false;
    m_buffer.clear();   // don't carry a partial frame into the next session
    setConnected(false);
}

void AcaiaScale::onTransportError(const QString& message) {
    ACAIA_WARN(QString("Transport error: %1").arg(message));
    stopAllTimers();
    m_buffer.clear();

    // Drop the link, not just our flag: both transports can emit error() with
    // the link still up (QtScaleBleTransport::onControllerError leaves
    // m_connected set, and Qt backfills no disconnected() in the Discovered
    // state), which would strand connectToDevice()'s guard as in #1669.
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
    setConnected(false);
}

void AcaiaScale::onServiceDiscovered(const QBluetoothUuid& uuid) {
    ACAIA_LOG(QString("Service discovered: %1").arg(uuid.toString()));

    // Newer Lunar 2021, Pyxis
    if (uuid == Scale::Acaia::SERVICE) {
        ACAIA_LOG("Found Pyxis service");
        m_pyxisServiceFound = true;
    }
    // Older Lunar, Pearl
    else if (uuid == Scale::AcaiaIPS::SERVICE) {
        ACAIA_LOG("Found IPS service");
        m_ipsServiceFound = true;
    }
}

void AcaiaScale::onServicesDiscoveryFinished() {
    ACAIA_LOG("Service discovery finished");

    QBluetoothUuid serviceToUse;
    if (m_pyxisServiceFound) {
        m_isPyxis = true;
        serviceToUse = Scale::Acaia::SERVICE;
        ACAIA_LOG("Using Pyxis protocol");
    } else if (m_ipsServiceFound) {
        m_isPyxis = false;
        serviceToUse = Scale::AcaiaIPS::SERVICE;
        ACAIA_LOG("Using IPS protocol");
    } else {
        ACAIA_WARN("No compatible service found!");
        return;
    }

    m_transport->discoverCharacteristics(serviceToUse);
}

void AcaiaScale::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (m_isPyxis && serviceUuid != Scale::Acaia::SERVICE) return;
    if (!m_isPyxis && serviceUuid != Scale::AcaiaIPS::SERVICE) return;
    if (m_characteristicsReady) {
        ACAIA_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }

    ACAIA_LOG(QString("Characteristics discovered, protocol: %1").arg(m_isPyxis ? "Pyxis" : "IPS"));

    m_characteristicsReady = true;
    m_receivingNotifications = false;

    int notifyDelay = m_isPyxis ? 500 : 100;

    QTimer::singleShot(notifyDelay, this, &AcaiaScale::enableNotifications);
    QTimer::singleShot(notifyDelay + 500, this, &AcaiaScale::startInitSequence);
}

void AcaiaScale::enableNotifications() {
    if (!m_transport || !m_characteristicsReady) return;

    ACAIA_LOG("Enabling notifications");

    if (m_isPyxis) {
        m_transport->enableNotifications(Scale::Acaia::SERVICE, Scale::Acaia::STATUS);
    } else {
        m_transport->enableNotifications(Scale::AcaiaIPS::SERVICE, Scale::AcaiaIPS::CHARACTERISTIC);
    }
}

void AcaiaScale::startInitSequence() {
    if (!m_transport || !m_characteristicsReady) return;

    ACAIA_LOG("Starting init sequence");
    m_identRetryCount = 0;

    m_initTimer->start(INIT_TIMER_INTERVAL_MS);
    onInitTimer();
}

void AcaiaScale::onInitTimer() {
    if (m_receivingNotifications) {
        ACAIA_LOG("Scale responded, stopping init sequence and starting heartbeat");
        m_initTimer->stop();

        sendConfig();
        QTimer::singleShot(1000, this, [this]() {
            if (m_transport && m_characteristicsReady) {
                sendHeartbeat();
            }
        });
        return;
    }

    if (m_identRetryCount >= MAX_IDENT_RETRIES) {
        // Drop the link: left connected, connectToDevice()'s guard would refuse
        // every tick of the 60s reconnect ladder forever, since this driver
        // never reached setConnected(true).
        //
        // infoFrames > 0: the scale is alive and rejecting our ident (wrong
        // protocol or write characteristic); zero: notifications never came up.
        ACAIA_WARN(QString("Init sequence failed after %1 retries "
                           "(infoFrames=%2, protocol=%3) — dropping the link so the "
                           "reconnect ladder can retry")
                       .arg(MAX_IDENT_RETRIES).arg(m_infoFrameCount)
                       .arg(m_isPyxis ? "Pyxis" : "IPS"));
        m_initTimer->stop();
        if (m_transport) {
            m_transport->disconnectFromDevice();
        }
        setConnected(false);
        return;
    }

    sendIdent();
    QTimer::singleShot(200, this, [this]() {
        if (m_transport && m_characteristicsReady && !m_receivingNotifications) {
            sendConfig();
        }
    });

    m_identRetryCount++;
    ACAIA_LOG(QString("Init attempt %1/%2").arg(m_identRetryCount).arg(MAX_IDENT_RETRIES));
}

void AcaiaScale::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value) {
    if (m_isPyxis && characteristicUuid == Scale::Acaia::STATUS) {
        parseResponse(value);
    } else if (!m_isPyxis && characteristicUuid == Scale::AcaiaIPS::CHARACTERISTIC) {
        parseResponse(value);
    }
}

QByteArray AcaiaScale::encodePacket(uint8_t msgType, const QByteArray& payload) {
    QByteArray packet;
    packet.append(static_cast<char>(0xEF));  // Header 1
    packet.append(static_cast<char>(0xDD));  // Header 2
    packet.append(static_cast<char>(msgType));
    packet.append(payload);
    return packet;
}

void AcaiaScale::sendIdent() {
    ACAIA_LOG(QString("Sending ident, receivingNotifications: %1").arg(m_receivingNotifications ? "true" : "false"));

    // Ident message: type 0x0B with "01234567890123" + checksum
    QByteArray payload = QByteArray::fromHex("3031323334353637383930313233349A6D");
    QByteArray packet = encodePacket(0x0B, payload);
    sendCommand(packet);
}

void AcaiaScale::sendConfig() {
    ACAIA_LOG("Sending config");

    // Config message: type 0x0C with notification settings
    QByteArray payload = QByteArray::fromHex("0900010102020103041106");
    QByteArray packet = encodePacket(0x0C, payload);
    sendCommand(packet);
}

void AcaiaScale::sendHeartbeat() {
    QByteArray payload = QByteArray::fromHex("02000200");
    QByteArray packet = encodePacket(0x00, payload);
    sendCommand(packet);

    // Config only until the first weight arrives.
    if (!m_weightReceived) {
        QTimer::singleShot(1000, this, &AcaiaScale::sendConfig);
    }

    m_heartbeatTimer->start(3000);
}

void AcaiaScale::sendCommand(const QByteArray& command) {
    if (!m_transport || !m_characteristicsReady) return;

    // IPS and Pyxis REQUIRE different write types, as in de1app
    // (ble_write_type_no_response vs ble_write_type_default).
    if (m_isPyxis) {
        m_transport->writeCharacteristic(Scale::Acaia::SERVICE, Scale::Acaia::CMD, command,
                                         ScaleBleTransport::WriteType::WithResponse);
    } else {
        // IPS reads and writes one characteristic.
        m_transport->writeCharacteristic(Scale::AcaiaIPS::SERVICE, Scale::AcaiaIPS::CHARACTERISTIC, command,
                                         ScaleBleTransport::WriteType::WithoutResponse);
    }
}

void AcaiaScale::parseResponse(const QByteArray& data) {
    m_buffer.append(data);

    // One notification can carry several concatenated frames — commonly a weight
    // frame with a 0x08 settings frame behind it. Decode every complete frame and
    // keep the trailing partial, as pyacaia (`bytes[messageEnd:]`), Beanconqueror
    // (`bytes.slice(messageEnd)`) and Decaid (`sublist(msgLen)`) do. de1app
    // clears its buffer after one frame (bluetooth.tcl acaia_parse_response).
    while (true) {
        const uint8_t* buf = reinterpret_cast<const uint8_t*>(m_buffer.constData());

        qsizetype msgStart = -1;
        for (qsizetype i = 0; i + 1 < m_buffer.size(); i++) {
            if (buf[i] == 0xEF && buf[i + 1] == 0xDD) {
                msgStart = i;
                break;
            }
        }

        if (msgStart < 0) {
            // No header in flight. A trailing 0xEF may be the first byte of a
            // header split across two notifications, so hold it back.
            if (!m_buffer.isEmpty() && static_cast<uint8_t>(m_buffer.back()) == 0xEF) {
                m_buffer = m_buffer.right(1);
            } else {
                m_buffer.clear();
            }
            return;
        }

        if (msgStart > 0) {
            m_buffer = m_buffer.mid(msgStart);
            buf = reinterpret_cast<const uint8_t*>(m_buffer.constData());
        }

        if (m_buffer.size() < ACAIA_METADATA_LEN + 1) return;

        uint8_t msgType = buf[2];
        uint8_t length = buf[3];
        uint8_t eventType = buf[4];

        // msgType 7 is an info message, not a notification.
        if (msgType != 7) {
            m_receivingNotifications = true;
        } else {
            // Counted, not logged: the scale spams these hardest when the
            // handshake is failing, and the log ring drops on overflow.
            m_infoFrameCount++;
        }

        // A bogus length would park the buffer forever. 64 is de1app's ceiling
        // too (bluetooth.tcl acaia_scan_buffer_for_msg), but it skips by the
        // untrusted length; we resync by 2, as skipping by a rejected length
        // turns one corrupt byte into a permanent desync. Warned once: a
        // sustained run presents as "connects, no weight".
        if (length > MAX_ACAIA_PAYLOAD_LEN) {
            if (!m_resyncLogged) {
                m_resyncLogged = true;
                ACAIA_WARN(QString("Frame resync: length %1 exceeds the %2-byte ceiling "
                                   "(msgType=%3, buffered=%4)")
                               .arg(length).arg(MAX_ACAIA_PAYLOAD_LEN)
                               .arg(msgType).arg(m_buffer.size()));
            }
            m_buffer = m_buffer.mid(2);
            continue;
        }

        const qsizetype msgEnd = ACAIA_METADATA_LEN + length;
        if (m_buffer.size() < msgEnd) return;   // wait for the rest of the frame

        // Bound reads by msgEnd, not m_buffer.size(): a short length byte would
        // otherwise read the next frame's bytes into a garbage weight, which
        // feeds stop-at-weight.
        if (msgType == 0x0C && eventType == 5) {
            if (msgEnd >= ACAIA_METADATA_LEN + 6) {
                decodeWeight(m_buffer.left(msgEnd), ACAIA_METADATA_LEN);
            }
        } else if (msgType == 0x0C && eventType == 11) {
            // Heartbeat response. buf[7] (payload[2] counting from buf[5], the
            // base this file's weight path uses) selects the body: 5 = weight,
            // 7 = timer. de1app and Decaid decode the weight unconditionally;
            // pyacaia and Beanconqueror check the selector. A timer body decoded
            // as a weight is garbage, so follow the stricter pair.
            if (msgEnd > 7 && buf[7] == 5 && msgEnd >= ACAIA_METADATA_LEN + 3 + 6) {
                decodeWeight(m_buffer.left(msgEnd), ACAIA_METADATA_LEN + 3);
            }
        }

        // Settings response (msgType 0x08), in absolute offsets (the weight
        // path numbers from buf[5]):
        //   buf[3] = the frame length, already consumed as `length` above
        //   buf[4] = battery
        //   buf[5] = units (2 = grams, 5 = ounces) — misread as battery in #1670
        // pyacaia (`Settings(bytes[messageStart+3:])`, `payload[1] & 0x7F`),
        // Beanconqueror (`parseSettings(bytes.slice(messageStart+3))`,
        // `payload[1] & 127`) and Decaid (`_commandBuffer[4]`, unmasked) agree.
        if (msgType == 0x08) {
            // 101..127 means buf[4] is not a battery byte — the offset is wrong
            // for this model (the evidence #1670 lacked). Warned once.
            const int batteryLevel = buf[4] & 0x7F;
            if (batteryLevel <= 100) {
                setBatteryLevel(batteryLevel);
            } else if (!m_badBatteryLogged) {
                m_badBatteryLogged = true;
                ACAIA_WARN(QString("Battery byte out of range: %1 (buf[3..5]=%2 %3 %4, "
                                   "protocol=%5) — payload offset likely wrong for this model")
                               .arg(batteryLevel).arg(buf[3]).arg(buf[4]).arg(buf[5])
                               .arg(m_isPyxis ? "Pyxis" : "IPS"));
            }
        }

        m_buffer = m_buffer.mid(msgEnd);
    }
}

void AcaiaScale::decodeWeight(const QByteArray& data, int payloadOffset) {
    if (data.size() < payloadOffset + 6) return;

    const uint8_t* payload = reinterpret_cast<const uint8_t*>(data.constData()) + payloadOffset;

    int32_t value = ((payload[2] & 0xFF) << 16) |
                    ((payload[1] & 0xFF) << 8) |
                    (payload[0] & 0xFF);

    uint8_t unit = payload[4] & 0xFF;
    double weight = value / std::pow(10.0, unit);

    bool isNegative = payload[5] > 1;
    if (isNegative) {
        weight = -weight;
    }

    // Connected only once the first weight proves the handshake completed.
    if (!m_weightReceived) {
        m_weightReceived = true;
        ACAIA_INFO(DECENZA_BLE_MSG_CONNECTED("first weight frame"));
        setConnected(true);
    }

    setWeight(weight);
}

void AcaiaScale::sendKeepAlive() {
    // The 3s heartbeat keeps the link alive; periodic CCCD re-writes risk
    // AuthorizationError disconnects.
}

void AcaiaScale::sendTareCommand() {
    QByteArray payload(17, 0);
    QByteArray packet = encodePacket(0x04, payload);
    sendCommand(packet);
}

void AcaiaScale::tare() {
    // Acaia Lunar scales are notoriously unreliable with single tare commands.
    // The Decent app sends 3-4 tares at shot start.
    ACAIA_LOG("Sending multiple tares (Acaia workaround)");

    sendTareCommand();
    QTimer::singleShot(100, this, [this]() {
        if (m_transport && m_characteristicsReady) {
            sendTareCommand();
        }
    });
    QTimer::singleShot(200, this, [this]() {
        if (m_transport && m_characteristicsReady) {
            sendTareCommand();
        }
    });
}
