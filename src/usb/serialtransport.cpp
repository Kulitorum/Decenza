#include "usb/serialtransport.h"
#include "ble/de1logging.h"
#include "ble/protocol/de1characteristics.h"
#include "usb/serialstall.h"

#ifdef Q_OS_ANDROID
#include "usb/androidusbbridge.h"
#endif

#include <QDebug>
#include <QMetaEnum>

// Tag "Serial" so the DE1's serial link is distinguishable from the USB discovery that found it, while
// one [DE1] search still returns both.
#define SERIAL_LOG(msg)  DE1_LOG_TAGGED("Serial", msg)
#define SERIAL_INFO(msg) DE1_INFO_TAGGED("Serial", msg)
#define SERIAL_WARN(msg) DE1_WARN_TAGGED("Serial", msg)

SerialTransport::SerialTransport(const QString& portName, QObject* parent)
    : DE1Transport(parent)
    , m_portName(portName)
{
    m_clock.start();
#ifdef Q_OS_ANDROID
    connect(&m_readTimer, &QTimer::timeout, this, &SerialTransport::onAndroidReadTimer);
#else
    m_port = new QSerialPort(this);
    m_port->setBaudRate(115200);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setFlowControl(QSerialPort::NoFlowControl);

    // Once here, not in open(), so reconnects do not stack connections.
    connect(m_port, &QSerialPort::readyRead, this, &SerialTransport::onReadyRead);
    connect(m_port, &QSerialPort::errorOccurred, this, &SerialTransport::onErrorOccurred);
#endif
}

SerialTransport::~SerialTransport()
{
#ifdef Q_OS_ANDROID
    m_readTimer.stop();
    // Don't close androidUsbSerial here — USBManager manages the connection lifecycle
#else
    if (m_port && m_port->isOpen()) {
        m_port->close();
    }
#endif
}

// ===========================================================================
// DE1Transport interface
// ===========================================================================

void SerialTransport::write(const QBluetoothUuid& uuid, const QByteArray& data)
{
    // Notify the writer without raising a connection error dialog (#1658).
    if (!isConnected()) {
        SERIAL_WARN(QStringLiteral("Serial port not open — dropping write to %1")
                        .arg(uuid.toString()));
        emit writeAbandoned(uuid, data);
        return;
    }

    char letter = uuidToLetter(uuid);
    if (letter == '\0') {
        SERIAL_WARN(QStringLiteral("Unknown UUID for serial write: %1").arg(uuid.toString()));
        emit writeAbandoned(uuid, data);
        return;
    }

    // Before the write, so the reported gap excludes this command's own round trip.
    if (m_stall.shouldWarn(m_clock.elapsed())) {
        SERIAL_WARN(QStringLiteral(
                        "Port %1 is open and accepting writes but the DE1 has sent "
                        "nothing for %2 s — the machine is not notifying. Subscriptions "
                        "were written at open; nothing will report a disconnect because "
                        "the port never closed. Unplug and replug the USB cable, or "
                        "power-cycle the machine.")
                        .arg(m_portName)
                        .arg(m_stall.staleForMs(m_clock.elapsed()) / 1000));
    }

    QString command = QStringLiteral("<%1>%2\n").arg(QChar(letter), bytesToHexString(data));
    if (!sendCommand(command)) {
        emit writeAbandoned(uuid, data);
        emit queueDrained();
        return;
    }

    emit queueDrained();

    SERIAL_LOG(QStringLiteral("TX <%1> %2 bytes: %3")
                   .arg(QChar(letter))
                   .arg(data.size())
                   .arg(bytesToHexString(data)));

    // Serial writes are effectively synchronous (buffered by OS/USB). DE1Device
    // relies on this signal to track pending writes.
    emit writeComplete(uuid, data);
}

void SerialTransport::read(const QBluetoothUuid& uuid)
{
    // The serial protocol has no read command; data arrives only as notifications.
    if (!m_subscribed.contains(uuidToLetter(uuid))) {
        subscribe(uuid);
    }
}

void SerialTransport::subscribe(const QBluetoothUuid& uuid)
{
    if (!m_connected) {
        return;
    }

    char letter = uuidToLetter(uuid);
    if (letter == '\0') {
        SERIAL_WARN(QStringLiteral("Unknown UUID for serial subscribe: %1").arg(uuid.toString()));
        return;
    }

    if (m_subscribed.contains(letter)) {
        return;
    }

    QString command = QStringLiteral("<+%1>\n").arg(QChar(letter));
    if (!sendCommand(command)) return;
    m_subscribed.insert(letter);

    SERIAL_LOG(QStringLiteral("Subscribe %1 (UUID %2)").arg(QChar(letter), uuid.toString()));
}

void SerialTransport::subscribeAll()
{
    subscribe(DE1::Characteristic::STATE_INFO);       // N (0xA00E)
    subscribe(DE1::Characteristic::SHOT_SAMPLE);      // M (0xA00D)
    subscribe(DE1::Characteristic::WATER_LEVELS);     // Q (0xA011)
    subscribe(DE1::Characteristic::SHOT_SETTINGS);    // K (0xA00B)
    subscribe(DE1::Characteristic::READ_FROM_MMR);    // E (0xA005)
    subscribe(DE1::Characteristic::FW_MAP_REQUEST);   // I (0xA009)
    subscribe(DE1::Characteristic::TEMPERATURES);     // J (0xA00A)
}

void SerialTransport::disconnect()
{
#ifdef Q_OS_ANDROID
    m_readTimer.stop();
    androidUsbSerial.close();
#else
    if (m_port && m_port->isOpen()) {
        m_port->close();
    }
#endif

    bool wasConnected = m_connected;
    m_connected = false;
    m_subscribed.clear();
    m_stall.disarm();
    m_buffer.clear();

    if (wasConnected) {
        SERIAL_INFO(QStringLiteral("Disconnected: %1").arg(m_portName));
        emit disconnected();
    }
}

bool SerialTransport::isConnected() const
{
    return m_connected;
}

QString SerialTransport::portName() const
{
    return m_portName;
}

QString SerialTransport::serialNumber() const
{
    return m_serialNumber;
}

void SerialTransport::setSerialNumber(const QString& sn)
{
    m_serialNumber = sn;
}

void SerialTransport::open()
{
    if (m_connected) {
        return;
    }

#ifdef Q_OS_ANDROID
    // USBManager's probe already opened it.
    if (!androidUsbSerial.isOpen()) {
        SERIAL_WARN(QStringLiteral("Android USB connection not open — connect aborted"));
        return;
    }

    m_connected = true;
    m_buffer.clear();
    m_subscribed.clear();

    // 50 Hz polling against ~5 Hz shot data.
    m_readTimer.start(20);

    SERIAL_INFO(QStringLiteral("Android USB connection active"));
#else
    m_port->setPortName(m_portName);

    if (!m_port->open(QIODevice::ReadWrite)) {
        // Log-only: USBManager has just probed this port, so an open failure is a
        // narrow race — except PermissionError, the recurring Linux dialout-group
        // case, so the log names that remedy. USBManager discards the transport and
        // re-arms discovery. (#1658)
        SERIAL_WARN(QStringLiteral("Failed to open serial port %1: %2")
                        .arg(m_portName, m_port->errorString()));
        if (m_port->error() == QSerialPort::PermissionError) {
            SERIAL_WARN(QStringLiteral(
                            "*** ADVISORY: the OS refused access to %1 — on Linux add your "
                            "user to the 'dialout' group (sudo usermod -aG dialout $USER) and "
                            "log out and back in. Otherwise another application is holding "
                            "the port.")
                            .arg(m_portName));
        }
        return;
    }

    // DE1 serial protocol requires DTR and RTS off
    m_port->setDataTerminalReady(false);
    m_port->setRequestToSend(false);

    m_connected = true;
    m_buffer.clear();
    m_subscribed.clear();

    SERIAL_INFO(QStringLiteral("Port opened: %1 (115200 8N1)").arg(m_portName));
#endif

    m_stall.arm(m_clock.elapsed());

    subscribeAll();

    emit connected();

    // 0x02 = Idle
    write(DE1::Characteristic::REQUESTED_STATE, QByteArray::fromHex("02"));

    char versionLetter = uuidToLetter(DE1::Characteristic::VERSION);
    if (versionLetter != '\0') {
        QString cmd = QStringLiteral("<%1>\n").arg(QChar(versionLetter));
        if (sendCommand(cmd))
            SERIAL_LOG(QStringLiteral("Requested version (<%1>)").arg(QChar(versionLetter)));
    }
}

#ifdef Q_OS_ANDROID

void SerialTransport::onAndroidReadTimer()
{
    if (!androidUsbSerial.isOpen()) {
        // Log-only: the cable came out, and the machineStatus widget already shows
        // the DE1 offline. (#1658)
        SERIAL_WARN(QStringLiteral("Android USB connection lost"));
        disconnect();
        return;
    }

    QByteArray data = androidUsbSerial.readAvailable();
    if (data.isEmpty()) return;

    m_buffer.append(data);
    processBuffer();
}

#else // Desktop

void SerialTransport::onReadyRead()
{
    m_buffer.append(m_port->readAll());
    processBuffer();
}

void SerialTransport::onErrorOccurred(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError) {
        return;
    }

    QString errorStr = m_port->errorString();
    // Enumerator name, not a bare int: diagnosed from user-submitted logs.
    const char* errorName =
        QMetaEnum::fromType<QSerialPort::SerialPortError>().valueToKey(error);
    SERIAL_WARN(QStringLiteral("Port error: %1 (%2) %3")
                    .arg(errorName ? QLatin1String(errorName) : QLatin1String("Unknown"))
                    .arg(static_cast<int>(error))
                    .arg(errorStr));

    // Log-only: a fatal error drops the DE1 offline, which the connection indicator
    // shows; anything else is a transient the link rides out. (#1658)
    if (error == QSerialPort::ResourceError
        || error == QSerialPort::DeviceNotFoundError
        || error == QSerialPort::PermissionError) {
        SERIAL_WARN(QStringLiteral("Serial port lost: %1").arg(errorStr));
        disconnect();
    }
}

#endif // Q_OS_ANDROID

bool SerialTransport::sendCommand(const QString& command)
{
    const QByteArray bytes = command.toLatin1();
    const qint64 written = writeRaw(bytes);
    if (written == bytes.size()) return true;
    SERIAL_WARN(QStringLiteral("USB write incomplete (%1 of %2 bytes)").arg(written).arg(bytes.size()));
    return false;
}

qint64 SerialTransport::writeRaw(const QByteArray& data)
{
#ifdef Q_OS_ANDROID
    return androidUsbSerial.write(data);
#else
    return m_port && m_port->isOpen() ? m_port->write(data) : -1;
#endif
}

void SerialTransport::processBuffer()
{
    while (true) {
        qsizetype idx = m_buffer.indexOf('\n');
        if (idx == -1) {
            break;
        }

        QString line = QString::fromLatin1(m_buffer.left(idx)).trimmed();
        m_buffer.remove(0, idx + 1);

        if (!line.isEmpty()) {
            processLine(line);
        }
    }

    // Garbage data must not grow the buffer without bound.
    if (m_buffer.size() > 4096) {
        SERIAL_WARN(QStringLiteral("Buffer overflow, discarding %1 bytes").arg(m_buffer.size()));
        m_buffer.clear();
    }
}

void SerialTransport::processLine(const QString& line)
{
    // Before the parse: an unparseable answer is a different fault from no answer,
    // and only the second is a stall.
    if (m_stall.noteInbound(m_clock.elapsed())) {
        SERIAL_INFO(QStringLiteral("Inbound traffic resumed"));
    }

    // [X] alone is valid: the hex data may be empty.
    if (line.length() < 3 || line[0] != QLatin1Char('[') || line[2] != QLatin1Char(']')) {
        SERIAL_LOG(QStringLiteral("RX unknown: %1").arg(line));
        return;
    }

    char letter = line[1].toLatin1();
    QBluetoothUuid uuid = letterToUuid(letter);
    if (uuid.isNull()) {
        SERIAL_LOG(QStringLiteral("RX unknown letter: %1").arg(QChar(letter)));
        return;
    }

    QString hexData = line.mid(3);
    QByteArray data = hexStringToBytes(hexData);

    // No per-frame RX line: the periodically-notifying characteristics (ShotSample
    // alone runs ~5 Hz — docs/CLAUDE_MD/BLE_PROTOCOL.md) put it at ~20 lines a second,
    // ~600 per shot, and the parsed values already prove a frame arrived.
    emit dataReceived(uuid, data);
}

char SerialTransport::uuidToLetter(const QBluetoothUuid& uuid)
{
    // DE1 UUIDs are 0000XXXX-0000-1000-8000-00805F9B34FB, with or without braces.
    QString uuidStr = uuid.toString();

    int hexStart = uuidStr.startsWith(QLatin1Char('{')) ? 5 : 4;

    bool ok;
    uint16_t shortUuid = uuidStr.mid(hexStart, 4).toUInt(&ok, 16);
    if (!ok || shortUuid < 0xA001 || shortUuid > 0xA013) {
        return '\0';
    }

    return static_cast<char>('A' + (shortUuid - 0xA001));
}

QBluetoothUuid SerialTransport::letterToUuid(char letter)
{
    if (letter < 'A' || letter > 'S') {
        return QBluetoothUuid();
    }

    uint16_t shortUuid = 0xA001 + static_cast<uint16_t>(letter - 'A');
    return QBluetoothUuid(
        QStringLiteral("0000%1-0000-1000-8000-00805F9B34FB")
            .arg(shortUuid, 4, 16, QLatin1Char('0')));
}

QByteArray SerialTransport::hexStringToBytes(const QString& hex)
{
    return QByteArray::fromHex(hex.toLatin1());
}

QString SerialTransport::bytesToHexString(const QByteArray& data)
{
    return QString::fromLatin1(data.toHex());
}
