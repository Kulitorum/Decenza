#include "difluidframe.h"

#include "aes128.h"
#include "refractometerdevice.h"
#include "../transport/scalebletransport.h"

#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <iterator>
#include <utility>

namespace DiFluidFrame {

namespace {

constexpr quint8 FRAME_START = 0xDA;
constexpr quint8 FRAME_END = 0x0A;
constexpr quint8 ESCAPE = 0xFA;
constexpr qsizetype HEADER_BYTES = 6;
constexpr qsizetype CRC_BYTES = 2;

bool needsEscape(int b) { return b == ESCAPE || b == FRAME_START || b == FRAME_END; }

void appendEscaped(QByteArray& out, quint8 b) {
    if (needsEscape(b)) out.append(char(ESCAPE));
    out.append(char(b));
}

std::nullopt_t fail(QString* whyNot, const QString& reason) {
    if (whyNot) *whyNot = reason;
    return std::nullopt;
}

// A frame's body between DA DA and 0A 0A, unescaped left to right so every escape pairs
// with the byte it escapes; a lone FA at the end can only be a bare checksum.
QByteArray unescapeBody(const QByteArray& wire) {
    QByteArray raw;
    raw.reserve(wire.size());
    const qsizetype end = wire.size() - 2;
    for (qsizetype i = 2; i < end; ++i) {
        if (quint8(wire[i]) == ESCAPE && i + 1 < end) ++i;
        raw.append(wire[i]);
    }
    return raw;
}

// ciphertext (16k) ‖ level ‖ checksum
bool bodyLengthIsWhole(qsizetype n) { return n >= 18 && (n - 2) % 16 == 0; }

QString latin1UpToNul(const QByteArray& bytes) {
    const qsizetype nul = bytes.indexOf('\0');
    return QString::fromLatin1(nul < 0 ? bytes : bytes.left(nul));
}

} // namespace

quint16 crc16Modbus(const char* data, qsizetype len) {
    quint16 crc = 0xFFFF;
    for (qsizetype i = 0; i < len; ++i) {
        crc ^= static_cast<quint8>(data[i]);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? quint16((crc >> 1) ^ 0xA001) : quint16(crc >> 1);
    }
    return crc;
}

QByteArray encode(const Message& message, const Cipher& cipher, quint8 levelByte) {
    const qsizetype used = HEADER_BYTES + message.payload.size() + CRC_BYTES;
    QByteArray pt(used + 16 - (used % 16), '\0');
    if (cipher.padding == Padding::ZeroThenPkcs7) {
        const qsizetype padFrom = (used + 7) / 8 * 8 + 1;
        const int pad = int(16 - (padFrom % 16));
        pt = QByteArray(padFrom + pad, '\0');
        std::fill(pt.begin() + padFrom, pt.end(), char(pad));
    }
    auto* p = reinterpret_cast<uchar*>(pt.data());
    p[0] = message.addr;
    p[1] = message.func;
    qToLittleEndian<quint16>(message.reg, p + 2);
    qToLittleEndian<quint16>(quint16(message.payload.size()), p + 4);
    std::copy(message.payload.cbegin(), message.payload.cend(), pt.begin() + HEADER_BYTES);
    const qsizetype crcAt = HEADER_BYTES + message.payload.size();
    qToLittleEndian<quint16>(crc16Modbus(pt.constData(), crcAt), p + crcAt);

    QByteArray body(pt.size(), Qt::Uninitialized);
    if (!decenza::aes128::encryptCbc(cipher.key, cipher.iv, p, reinterpret_cast<uint8_t*>(body.data()),
                                     size_t(pt.size())))
        return {};
    body.append(char(levelByte));

    QByteArray wire;
    wire.reserve(body.size() * 2 + 6);
    wire.append(char(FRAME_START)).append(char(FRAME_START));
    int sum = 0;
    for (const char c : std::as_const(body)) {
        appendEscaped(wire, quint8(c));
        sum += quint8(c);
    }
    // Mirrors the app: the escape test sees the unmasked sum (see the header).
    if (needsEscape(sum)) wire.append(char(ESCAPE));
    wire.append(char(sum & 0xFF));
    wire.append(char(FRAME_END)).append(char(FRAME_END));
    return wire;
}

QByteArray encodeAtLevel(const Message& message, const Cipher& cipher, quint8 keyLevel) {
    const quint8 random = quint8(QRandomGenerator::global()->bounded(256));
    return encode(message, cipher, quint8((random & 0xFC) | (keyLevel & 0x03)));
}

QByteArray encode(const Message& message, const Cipher& cipher) {
    return encodeAtLevel(message, cipher, KEY_LEVEL);
}

std::optional<quint8> keyLevelOf(const QByteArray& wire) {
    const qsizetype n = wire.size();
    if (n < 4 || quint8(wire[0]) != FRAME_START || quint8(wire[1]) != FRAME_START) return std::nullopt;
    const QByteArray raw = unescapeBody(wire);
    if (!bodyLengthIsWhole(raw.size())) return std::nullopt;
    return quint8(raw[raw.size() - 2]) & 0x03;
}

std::optional<Message> decode(const QByteArray& wire, const Cipher& cipher, QString* whyNot) {
    return decodeAtLevel(wire, cipher, KEY_LEVEL, whyNot);
}

std::optional<Message> decodeAtLevel(const QByteArray& wire, const Cipher& cipher, quint8 keyLevel,
                                     QString* whyNot) {
    const qsizetype n = wire.size();
    if (n < 4 || quint8(wire[0]) != FRAME_START || quint8(wire[1]) != FRAME_START
        || quint8(wire[n - 2]) != FRAME_END || quint8(wire[n - 1]) != FRAME_END) {
        return fail(whyNot, QStringLiteral("not a DA DA … 0A 0A frame"));
    }

    const QByteArray raw = unescapeBody(wire);
    if (!bodyLengthIsWhole(raw.size())) {
        return fail(whyNot, QStringLiteral("unescaped length %1 is not 16k+2").arg(raw.size()));
    }
    int sum = 0;
    for (qsizetype i = 0; i < raw.size() - 1; ++i) sum += quint8(raw[i]);
    if (quint8(sum & 0xFF) != quint8(raw.back())) {
        return fail(whyNot, QStringLiteral("frame checksum mismatch"));
    }
    const quint8 level = quint8(raw[raw.size() - 2]) & 0x03;
    if (level != keyLevel) {
        return fail(whyNot, QStringLiteral("unsupported key level %1").arg(level));
    }

    const qsizetype ctLen = raw.size() - 2;
    QByteArray pt(ctLen, Qt::Uninitialized);
    if (!decenza::aes128::decryptCbc(cipher.key, cipher.iv, reinterpret_cast<const uint8_t*>(raw.constData()),
                                     reinterpret_cast<uint8_t*>(pt.data()), size_t(ctLen))) {
        return fail(whyNot, QStringLiteral("decrypt failed"));
    }

    const char* p = pt.constData();
    const quint16 len = qFromLittleEndian<quint16>(p + 4);
    if (HEADER_BYTES + len + CRC_BYTES > pt.size()) {
        return fail(whyNot, QStringLiteral("declared length %1 exceeds the %2-byte plaintext")
                         .arg(len).arg(pt.size()));
    }
    if (crc16Modbus(p, HEADER_BYTES + len) != qFromLittleEndian<quint16>(p + HEADER_BYTES + len)) {
        return fail(whyNot, QStringLiteral("CRC mismatch after decrypt"));
    }

    Message m;
    m.addr = quint8(p[0]);
    m.func = quint8(p[1]);
    m.reg = qFromLittleEndian<quint16>(p + 2);
    m.payload = pt.mid(HEADER_BYTES, len);
    m.keyLevel = level;
    return m;
}

std::optional<DeviceProps> parseDeviceProps(const QByteArray& payload) {
    if (payload.size() < 66) return std::nullopt;
    DeviceProps props;
    props.serial = latin1UpToNul(payload.mid(0, 16));
    props.model = latin1UpToNul(payload.mid(22, 12));
    props.firmware = latin1UpToNul(payload.mid(34, 32));
    return props;
}

std::optional<DeviceProps> parseR2DeviceProps(const QByteArray& payload) {
    if (payload.size() < 124) return std::nullopt;
    DeviceProps props;
    props.firmware = latin1UpToNul(payload.mid(6, 32));
    props.serial = latin1UpToNul(payload.mid(38, 16));
    QByteArray qrcode = payload.mid(60, 64);
    while (!qrcode.isEmpty() && qrcode.front() == '\0') qrcode.remove(0, 1);
    props.model = latin1UpToNul(qrcode);
    return props;
}

std::optional<MeasResult> parseMeasResult(const QByteArray& payload) {
    if (payload.size() < 30) return std::nullopt;
    const char* p = payload.constData();
    MeasResult r;
    r.errorCode = quint8(p[0]);
    r.brix = qFromLittleEndian<float>(p + 1);
    r.temperatureC = qFromLittleEndian<float>(p + 10);
    r.errorFlags = qFromLittleEndian<quint32>(p + 14);
    r.refraction = qFromLittleEndian<float>(p + 18);
    return r;
}

QStringList errorReasons(quint32 errorFlags) {
    static const char* const kReasons[] = {
        "Algorithm not initialised",         // notInit
        "Parameter error",                   // arg
        "Boundary line not detected",        // noBorder
        "Adhesive not detected",             // noGlue
        RefractometerDevice::NO_LIQUID_ERROR,    // noLiquid
        "Formula calculation error",         // formula
        RefractometerDevice::BEYOND_RANGE_ERROR, // beyondRange
        "Camera image capture failed",       // camera
        "Prism temperature reading failed",  // prismTemp
        "PT100 reading failed",              // pt100Temp
    };
    QStringList out;
    if (errorFlags == 0xFFFF) return out;
    for (quint32 bit = 0; bit < std::size(kReasons); ++bit) {
        if (errorFlags & (1u << bit)) out.append(QString::fromLatin1(kReasons[bit]));
    }
    return out;
}

std::optional<BatteryStatus> parseBatteryStatus(const QByteArray& payload) {
    if (payload.size() < 6) return std::nullopt;
    const char* p = payload.constData();
    BatteryStatus b;
    b.percent = quint8(p[0]);
    if (b.percent > 100) return std::nullopt;
    b.millivolts = qFromLittleEndian<qint32>(p + 1);
    b.charging = p[5] != 0;
    return b;
}

QList<QByteArray> Assembler::feed(const QByteArray& chunk, QString* dropped) {
    Q_ASSERT(dropped);
    const bool startsFrame = chunk.size() >= 2 && quint8(chunk[0]) == FRAME_START
                             && quint8(chunk[1]) == FRAME_START;
    if (m_buffer.isEmpty() && !startsFrame) {
        *dropped = QStringLiteral("bytes outside a frame: %1").arg(describe(chunk));
        return {};
    }
    if (startsFrame && !m_buffer.isEmpty()) {
        *dropped = QStringLiteral("incomplete frame: %1").arg(describe(m_buffer));
        m_buffer.clear();
    }
    m_buffer.append(chunk);
    // The largest reply seen (an R2's 212-byte device info) is under 300 bytes escaped.
    if (m_buffer.size() > 1024) {
        *dropped = QStringLiteral("a frame that never ended after %1 bytes").arg(m_buffer.size());
        m_buffer.clear();
        return {};
    }
    QList<QByteArray> frames;
    static const QByteArray boundary = QByteArrayLiteral("\x0a\x0a\xda\xda");
    for (qsizetype at = m_buffer.indexOf(boundary); at >= 0; at = m_buffer.indexOf(boundary)) {
        frames.append(m_buffer.left(at + 2));
        m_buffer.remove(0, at + 2);
    }
    // A bare 0A checksum makes the frame end 0A 0A 0A; split after the first two, the body
    // is one byte short of 16k+2 and the last 0A is still to come.
    if (m_buffer.endsWith(QByteArrayLiteral("\x0a\x0a")) && bodyLengthIsWhole(unescapeBody(m_buffer).size()))
        frames.append(std::exchange(m_buffer, {}));
    return frames;
}

QString Assembler::describe(const QByteArray& bytes) const {
    return m_describe ? m_describe(bytes) : QString(bytes.toHex(' '));
}

QString loggableBytes(const QByteArray& bytes, const Cipher& cipher) {
    const QString withheld = QStringLiteral("%1 bytes, contents withheld").arg(bytes.size());
    if (bytes.size() < 4 || quint8(bytes[0]) != FRAME_START || quint8(bytes[1]) != FRAME_START)
        return withheld;  // a fragment: its blocks may decrypt to anything
    const QByteArray raw = unescapeBody(bytes + QByteArrayLiteral("\x0a\x0a"));
    if (raw.size() < 16) return withheld;
    uint8_t block[16];
    if (!decenza::aes128::decryptCbc(cipher.key, cipher.iv, reinterpret_cast<const uint8_t*>(raw.constData()),
                                     block, 16))
        return withheld;
    return isUpdateRegister(block[1]) ? withheld : QString(bytes.toHex(' '));
}

QString Channel::send(ScaleBleTransport& transport, const Command& command, const QByteArray& payload,
                      bool* sent) {
    return sendAtLevel(transport, command, payload, KEY_LEVEL, sent);
}

QString Channel::sendAtLevel(ScaleBleTransport& transport, const Command& command, const QByteArray& payload,
                             quint8 keyLevel, bool* sent) {
    Q_ASSERT(sent);
    *sent = false;
    const Cipher* cipher = keyLevel == KEY_LEVEL ? &m_cipher : (m_level2 ? &*m_level2 : nullptr);
    if (!cipher)
        return QStringLiteral("Not sent: no level-%1 key for FF01 func=%2 reg=%3")
            .arg(keyLevel).arg(command.func).arg(command.reg);
    const QByteArray wire = encodeAtLevel({ADDR_REQUEST, command.func, command.reg, payload}, *cipher, keyLevel);
    *sent = !wire.isEmpty();
    if (!*sent)
        return QStringLiteral("Not sent: encrypting FF01 func=%1 reg=%2 failed").arg(command.func).arg(command.reg);
    transport.writeCharacteristic(m_service, m_characteristic, wire);
    // A level-1 frame is readable by anyone with the app's key: log update frames by length.
    if (isUpdateRegister(command.func))
        return QStringLiteral("Write FF01 func=%1 reg=%2 level %3: %4 bytes")
            .arg(command.func).arg(command.reg).arg(keyLevel).arg(wire.size());
    return QStringLiteral("Write FF01 func=%1 reg=%2: %3")
        .arg(command.func).arg(command.reg).arg(QString(wire.toHex(' ')));
}

QList<Message> Channel::receive(const QByteArray& notification, QStringList* problems) {
    Q_ASSERT(problems);
    QString dropped;
    const QList<QByteArray> frames = m_assembler.feed(notification, &dropped);
    if (!dropped.isEmpty()) problems->append(QStringLiteral("FF01: dropping ") + dropped);
    QList<Message> messages;
    for (const QByteArray& frame : frames) {
        QString whyNot;
        const quint8 level = keyLevelOf(frame).value_or(KEY_LEVEL);
        const Cipher* cipher = level == OTA_KEY_LEVEL && m_level2 ? &*m_level2 : &m_cipher;
        if (auto message = decodeAtLevel(frame, *cipher, cipher == &m_cipher ? KEY_LEVEL : level, &whyNot))
            messages.append(std::move(*message));
        else
            problems->append(QStringLiteral("FF01: dropping frame (%1): %2")
                                 .arg(whyNot, loggableBytes(frame, m_cipher)));
    }
    return messages;
}

std::optional<int> heartbeatBatteryPercent(const QByteArray& payload) {
    if (payload.size() < 6) return std::nullopt;
    const int percent = quint8(payload[5]);
    if (percent > 100) return std::nullopt;
    return percent;
}

std::optional<R2Result> parseR2Result(const QByteArray& payload) {
    if (payload.size() < 101) return std::nullopt;
    const char* p = payload.constData();
    R2Result r;
    r.temperatureC = qFromLittleEndian<float>(p + 12);
    r.refraction = qFromLittleEndian<float>(p + 36);
    // 0 too: the all-zero "test started" frame is not a flat battery.
    r.battery = quint8(p[46]) >= 1 && quint8(p[46]) <= 100 ? quint8(p[46]) : -1;
    r.detResult = quint8(p[71]);
    r.errorCode = quint8(p[72]);
    // An averaged run fills avg_result; a single read leaves it 0.
    const float average = qFromLittleEndian<float>(p + 97);
    r.tds = average > 0 ? average : qFromLittleEndian<float>(p + 28);
    return r;
}

QString r2ErrorReason(const R2Result& result) {
    if (result.detResult == 2) {
        switch (result.errorCode) {
        case 1: return QStringLiteral("Measurement failed");
        case 2: return QStringLiteral("Calibration failed");
        case 3: return QString::fromLatin1(RefractometerDevice::NO_LIQUID_ERROR);
        case 4: return QString::fromLatin1(RefractometerDevice::BEYOND_RANGE_ERROR);
        }
    }
    if (result.detResult == 3)
        return QStringLiteral("Error 0x%1").arg(result.errorCode, 2, 16, QLatin1Char('0'));
    return QStringLiteral("Measurement failed (code %1/%2)").arg(result.detResult).arg(result.errorCode);
}

std::optional<SnAndMac> parseSnAndMac(const QByteArray& payload) {
    if (payload.size() < 22) return std::nullopt;
    SnAndMac out;
    out.serial = latin1UpToNul(payload.mid(0, 16));
    out.mac = QString::fromLatin1(payload.mid(16, 6).toHex()).toUpper();
    return out;
}

std::optional<QByteArray> fixedField(const QByteArray& bytes, qsizetype size) {
    if (bytes.size() > size) return std::nullopt;
    QByteArray out = bytes;
    out.append(QByteArray(size - bytes.size(), '\0'));
    return out;
}

std::optional<Level2Unlock> deriveLevel2(const QString& bleKey, const QString& random, Padding padding,
                                         QString* whyNot) {
    static const QRegularExpression kHex64(QStringLiteral("^[0-9A-Fa-f]{64}$"));
    if (!kHex64.match(bleKey).hasMatch()) {
        if (whyNot) *whyNot = QStringLiteral("bleKey is %1 characters, not 64 hex digits").arg(bleKey.size());
        return std::nullopt;
    }
    const QByteArray key = QByteArray::fromHex(bleKey.left(bleKey.size() / 2).toLatin1());
    const QByteArray iv = QByteArray::fromHex(
        QCryptographicHash::hash(random.toUtf8(), QCryptographicHash::Sha256).toHex().left(32));

    Level2Unlock out;
    out.cipher.padding = padding;
    std::copy(key.cbegin(), key.cend(), out.cipher.key.begin());
    std::copy(iv.cbegin(), iv.cend(), out.cipher.iv.begin());

    static const QByteArray kPlain = QByteArrayLiteral("000102030405060708090a0b0c0d0e0f");
    QByteArray encrypted(kPlain.size(), Qt::Uninitialized);
    if (!decenza::aes128::encryptCbc(out.cipher.key, out.cipher.iv,
                                     reinterpret_cast<const uint8_t*>(kPlain.constData()),
                                     reinterpret_cast<uint8_t*>(encrypted.data()), size_t(kPlain.size()))) {
        if (whyNot) *whyNot = QStringLiteral("encrypting the key proof failed");
        return std::nullopt;
    }
    out.proof = encrypted.left(16);
    return out;
}

std::optional<QByteArray> otaWifiConnectPayload(const QString& ssid, const QString& password,
                                                const QString& firmwareUrl) {
    QString url = firmwareUrl;
    if (url.startsWith(QLatin1String("https"), Qt::CaseInsensitive)) url.replace(0, 5, QStringLiteral("http"));
    const auto s = fixedField(ssid.toUtf8(), 32);
    const auto p = fixedField(password.toUtf8(), 64);
    const auto u = fixedField(url.toUtf8(), 256);
    if (!s || !p || !u) return std::nullopt;
    return *s + *p + *u;
}

OtaWifiState classifyOtaWifiState(quint8 value) {
    switch (value) {
    case 1:
    case 2: return OtaWifiState::Connecting;
    case 6: return OtaWifiState::Begun;
    case 3: return OtaWifiState::WifiFailed;
    default: return OtaWifiState::NetworkFailed;
    }
}

} // namespace DiFluidFrame
