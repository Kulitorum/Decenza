#include "timemorescale.h"
#include "../protocol/de1characteristics.h"
#include "scalelogging.h"
#include <QtEndian>

#define TIMEMORE_LOG(msg)  SCALE_LOG("TimemoreScale", msg)
#define TIMEMORE_INFO(msg) SCALE_INFO("TimemoreScale", msg)
#define TIMEMORE_WARN(msg) SCALE_WARN("TimemoreScale", msg)

// Timemore's published protocol, "Black Mirror SCALE BLE Protocol" v1.0.3
// (github.com/TIMEMORE-COFFEE/open-scale-protocol), in which the Dot is device type 01.
// Frame: A5 5A, opcode, cmd, big-endian payload length, payload, CRC-16 (init
// 0xFFFF, reflected polynomial 0xA001, high byte first).
namespace {
    constexpr qsizetype kHeaderSize = 6;
    constexpr qsizetype kCrcSize = 2;
    constexpr qsizetype kMaxPayload = 64;  // the longest documented payload is 16 bytes

    constexpr uint8_t kOpWrite = 0x03;
    constexpr uint8_t kCmdWeight = 0x01;
    constexpr uint8_t kCmdBattery = 0x05;
    constexpr uint8_t kCmdUnit = 0x06;

    const QByteArray CMD_TARE         = QByteArray::fromHex("A55A030D000064D1");
    const QByteArray CMD_TIMER_START  = QByteArray::fromHex("A55A03020001011867");
    const QByteArray CMD_TIMER_STOP   = QByteArray::fromHex("A55A03020001021927");
    const QByteArray CMD_TIMER_RESET  = QByteArray::fromHex("A55A0302000103D9E6");
    const QByteArray CMD_UNIT_GRAMS   = QByteArray::fromHex("A55A0306000100E8A7");
    const QByteArray CMD_READ_BATTERY = QByteArray::fromHex("A55A020500005A51");
    // Cmd 0x08 is not in the published table. Timemore's own app writes it (HCI
    // snoop) and the Dot accepts it (Sofronio/decaid-timemore-dot, on hardware).
    const QByteArray CMD_MODE_STANDARD = QByteArray::fromHex("A55A030800020100EB31");

    // Not constData()[i]: that can point at QByteArray's 1-byte _empty
    // (qbytearray.h:663-670), and GCC under ASan then rejects a constant index
    // past it as -Werror=array-bounds. at() reads the buffer itself (:646-647).
    quint8 byteAt(const QByteArray& bytes, qsizetype i) { return quint8(bytes.at(i)); }
}

TimemoreScale::TimemoreScale(ScaleBleTransport* transport, QObject* parent)
    : ScaleDevice(parent)
    , m_transport(transport)
{
    if (m_transport) {
        m_transport->setParent(this);

        connect(m_transport, &ScaleBleTransport::connected,
                this, &TimemoreScale::onTransportConnected);
        connect(m_transport, &ScaleBleTransport::disconnected,
                this, &TimemoreScale::onTransportDisconnected);
        connect(m_transport, &ScaleBleTransport::error,
                this, &TimemoreScale::onTransportError);
        connect(m_transport, &ScaleBleTransport::serviceDiscovered,
                this, &TimemoreScale::onServiceDiscovered);
        connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
                this, &TimemoreScale::onServicesDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
                this, &TimemoreScale::onCharacteristicsDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicChanged,
                this, &TimemoreScale::onCharacteristicChanged);
        connect(m_transport, &ScaleBleTransport::notificationsIssued,
                this, &TimemoreScale::onNotificationsIssued);
    }
}

TimemoreScale::~TimemoreScale() {
    m_watchdog.stop();
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
}

void TimemoreScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        TIMEMORE_WARN("connectToDevice called with no transport");
        return;
    }

    m_name = device.name();
    m_serviceFound = false;
    resetLinkState();

    TIMEMORE_LOG(QString("Connecting to %1 (%2)")
                 .arg(device.name())
                 .arg(device.address().toString()));

    m_transport->connectToDevice(device);
}

void TimemoreScale::onTransportConnected() {
    TIMEMORE_LOG(DECENZA_BLE_MSG_TRANSPORT_CONNECTED);
    m_transport->discoverServices();
}

void TimemoreScale::onTransportDisconnected() {
    TIMEMORE_LOG(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED);  // ScaleDevice reports the drop
    resetLinkState();
    setConnected(false);
}

void TimemoreScale::onTransportError(const QString& message) {
    TIMEMORE_WARN(QString("Transport error: %1").arg(message));
    // error() also covers one failed operation on a live link. Tearing down then
    // would drop every later command, tare included; the watchdog supervises the feed.
    if (!m_transport || !m_transport->isConnected())
        onTransportDisconnected();
}

void TimemoreScale::resetLinkState() {
    m_watchdog.stop();
    m_watchdogArmPending = false;
    m_characteristicsReady = false;
    m_buffer.clear();
    m_unitIsOunces = false;
    m_badBatteryLogged = false;
    m_resyncBeforeFrameLogged = false;
    m_resyncAfterFrameLogged = false;
    m_seenFrameKinds.clear();
}

void TimemoreScale::onServiceDiscovered(const QBluetoothUuid& uuid) {
    TIMEMORE_LOG(QString("Service discovered: %1").arg(uuid.toString()));
    if (uuid == Scale::Generic::SERVICE) {
        TIMEMORE_LOG("Found Timemore service (FFF0)");
        m_serviceFound = true;
    }
}

void TimemoreScale::onServicesDiscoveryFinished() {
    TIMEMORE_LOG(QString("Service discovery finished, service found: %1").arg(m_serviceFound));
    if (!m_serviceFound) {
        TIMEMORE_WARN(QString("Timemore service %1 not found!").arg(Scale::Generic::SERVICE.toString()));
        return;
    }
    m_transport->discoverCharacteristics(Scale::Generic::SERVICE);
}

void TimemoreScale::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (serviceUuid != Scale::Generic::SERVICE) return;
    if (m_characteristicsReady) {
        TIMEMORE_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }

    TIMEMORE_LOG("Characteristics discovered");
    m_characteristicsReady = true;
    // The watchdog starts once the enable reaches the radio: the shared queue can
    // hold it past the watchdog's 1 s retry. An enable that never goes out leaves
    // the scale unconnected, which BLEManager's connection timeout tears down.
    m_watchdogArmPending = true;
    enableNotifications();
}

void TimemoreScale::enableNotifications() {
    if (!m_transport || !m_characteristicsReady) return;
    TIMEMORE_LOG("Enabling notifications");
    m_transport->enableNotifications(Scale::Generic::SERVICE, Scale::Generic::STATUS);
}

void TimemoreScale::onNotificationsIssued(const QBluetoothUuid& characteristicUuid) {
    if (characteristicUuid != Scale::Generic::STATUS) return;
    TIMEMORE_LOG("Sending init (grams, standard mode, battery read)");
    sendCommand(CMD_UNIT_GRAMS);  // handleFrame() reads the weight field as grams
    sendCommand(CMD_MODE_STANDARD);
    sendCommand(CMD_READ_BATTERY);
    if (m_watchdogArmPending) {
        m_watchdogArmPending = false;
        m_watchdog.start();  // reports connected on the first weight frame
    }
}

void TimemoreScale::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid,
                                            const QByteArray& value) {
    if (characteristicUuid != Scale::Generic::STATUS) return;

    // The link is a UART pass-through, so a notification is not a frame: carry a
    // partial frame over and take every complete one.
    m_buffer.append(value);
    while (m_buffer.size() >= kHeaderSize) {
        const qsizetype payloadSize = (byteAt(m_buffer, 4) << 8) | byteAt(m_buffer, 5);
        if (byteAt(m_buffer, 0) != 0xA5 || byteAt(m_buffer, 1) != 0x5A || payloadSize > kMaxPayload) {
            // Once before the first frame, where joining mid-frame is harmless, and
            // once after it, where a skip means frames that differ from the spec.
            const bool afterFirstFrame = !m_seenFrameKinds.isEmpty();
            bool& logged = afterFirstFrame ? m_resyncAfterFrameLogged : m_resyncBeforeFrameLogged;
            if (!logged) {
                logged = true;
                TIMEMORE_LOG(QString("Skipping bytes that do not start a frame (%1): %2")
                                 .arg(afterFirstFrame ? QStringLiteral("after a good frame")
                                                      : QStringLiteral("before the first frame"),
                                      QString::fromLatin1(m_buffer.left(24).toHex(' '))));
            }
            m_buffer.remove(0, 1);  // resync on the next header
            continue;
        }
        const qsizetype frameSize = kHeaderSize + payloadSize + kCrcSize;
        if (m_buffer.size() < frameSize) return;

        // Detached first: setWeight() emits, and a slot may reach back into this driver.
        const QByteArray frame = m_buffer.left(frameSize);
        m_buffer.remove(0, frameSize);
        handleFrame(frame);
    }
}

// The CRC is not checked: the Dot sends 00 00 there on notifications
// (Sofronio/decaid-timemore-dot, observed on hardware).
void TimemoreScale::handleFrame(const QByteArray& frame) {
    const quint8 opcode = byteAt(frame, 2);
    const quint8 cmd = byteAt(frame, 3);
    const auto payload = [&frame](qsizetype i) { return byteAt(frame, kHeaderSize + i); };
    const qsizetype payloadSize = frame.size() - kHeaderSize - kCrcSize;

    // The first frame of each kind, once per connection, records what this Dot
    // really sends, the commands the driver ignores included.
    const quint16 kind = quint16(opcode << 8 | cmd);
    if (!m_seenFrameKinds.contains(kind)) {
        m_seenFrameKinds.insert(kind);
        TIMEMORE_LOG(QString("First frame of opcode %1 cmd %2: %3")
                         .arg(opcode, 2, 16, QChar('0')).arg(cmd, 2, 16, QChar('0'))
                         .arg(QString::fromLatin1(frame.toHex(' '))));
    }

    // Weight and battery by cmd alone: battery comes as a notify and as a read
    // reply, and neither has a write.
    if (cmd == kCmdWeight && payloadSize >= 4) {
        if (m_unitIsOunces) return;  // unfed: the watchdog re-enables, and init sends grams again
        m_watchdog.feed();
        const qint32 tenthsOfGram = qFromBigEndian<qint32>(frame.cbegin() + kHeaderSize);
        setWeight(tenthsOfGram / 10.0);
    } else if (cmd == kCmdBattery && payloadSize >= 2) {
        const quint8 percent = payload(1);  // payload(0) is the bar count
        if (percent <= 100) {
            setBatteryLevel(percent);
        } else if (!m_badBatteryLogged) {
            m_badBatteryLogged = true;
            TIMEMORE_WARN(QString("Battery byte out of range: %1 (frame %2)")
                              .arg(percent).arg(QString::fromLatin1(frame.toHex(' '))));
        }
    } else if (cmd == kCmdUnit && payloadSize >= 1) {
        // A write's reply is 01 on success, and the only unit write sent is grams.
        const bool isWriteReply = opcode == kOpWrite;
        const bool inGrams = isWriteReply ? payload(0) == 0x01 : payload(0) == 0x00;
        if (inGrams && m_unitIsOunces) {
            TIMEMORE_INFO("Scale back in grams");
            m_unitIsOunces = false;
        } else if (!inGrams && !isWriteReply && !m_unitIsOunces) {
            TIMEMORE_INFO("Scale switched to ounces, setting it back to grams");
            m_unitIsOunces = true;
            sendCommand(CMD_UNIT_GRAMS);
        }
    }
}

void TimemoreScale::sendCommand(const QByteArray& cmd) {
    if (!m_transport || !m_characteristicsReady) return;
    m_transport->writeCharacteristic(Scale::Generic::SERVICE, Scale::Generic::CMD, cmd,
                                     ScaleBleTransport::WriteType::WithoutResponse);
}

void TimemoreScale::sendKeepAlive() {
    sendCommand(CMD_READ_BATTERY);  // weight streams unpolled; this only refreshes the level
}

void TimemoreScale::tare() {
    TIMEMORE_LOG("Sending tare command");
    sendCommand(CMD_TARE);
}

void TimemoreScale::startTimer() {
    TIMEMORE_LOG("Sending timer start command");
    sendCommand(CMD_TIMER_START);
}

void TimemoreScale::stopTimer() {
    TIMEMORE_LOG("Sending timer stop command");
    sendCommand(CMD_TIMER_STOP);
}

void TimemoreScale::resetTimer() {
    TIMEMORE_LOG("Sending timer reset command");
    sendCommand(CMD_TIMER_RESET);
}
