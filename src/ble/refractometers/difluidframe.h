#pragma once

#include "aes128.h"

#include <QBluetoothUuid>
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <functional>
#include <optional>

class ScaleBleTransport;

/**
 * DiFluid's encrypted frame protocol: the RS Extract's only channel, and the R2's FF01
 * channel beside its plaintext DF DF one on AA01. Framing, cipher and payload layouts.
 *
 * Recovered from DiFluid's CoffeeOS Android app (libapp.so, Dart AOT) and checked
 * against captured RS and R2 traces, where every frame decrypts and verifies. The
 * full account is in openspec/changes/add-difluid-rs-refractometer/design.md.
 *
 * Plaintext: [addr][func][reg lo][reg hi][len lo][len hi] payload CRC-16/MODBUS(LE),
 *   then padded to a 16-byte boundary the way the app pads for that model (Cipher).
 * Wire:      DA DA esc(AES-128-CBC(plaintext) ‖ level) checksum 0A 0A
 *   level    = random top six bits | key level (DeviceManager @0xd2e2dc)
 *   checksum = sum(ciphertext ‖ level) & 0xFF
 *   esc      = FA before every FA, DA or 0A (frame wrapper @0xd2ddb4)
 * The app escapes the checksum only when the UNMASKED sum is FA/DA/0A, so it is
 * usually sent bare; encode() does the same, and decode() reads both forms.
 *
 * There is no key exchange: each model has one key/IV pair, a constant of the app.
 */
namespace DiFluidFrame {

// How the app pads the plaintext, per model, as seen in the captured traces. Readers
// ignore padding, so this only matters for what we send.
enum class Padding {
    Zeros,          // RS: zeros to the next boundary, always at least one byte
    ZeroThenPkcs7,  // R2: zeros to a multiple of 8, one more zero, then PKCS#7
};

struct Cipher {
    decenza::aes128::Key key;
    decenza::aes128::Iv iv;
    Padding padding;
};

// CoffeeOS object pool hex strings, each confirmed by decrypting a captured trace.
constexpr Cipher RS_CIPHER = {   // pp+0x58980 / pp+0x58988
    {0x7a, 0x3f, 0xe9, 0x1c, 0x8b, 0x5d, 0x2a, 0x6e, 0x4c, 0x91, 0xf7, 0x38, 0xb2, 0x64, 0xd5, 0x0a},
    {0x9e, 0x2b, 0x7c, 0x45, 0x1f, 0x8a, 0x3d, 0x6b, 0xe4, 0x57, 0x92, 0x0c, 0x8f, 0x3a, 0x6d, 0xb1},
    Padding::Zeros};
constexpr Cipher R2_CIPHER = {   // pp+0x58918 / pp+0x58920
    {0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0},
    {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f},
    Padding::ZeroThenPkcs7};

// Header byte 0: requests are 0, the device answers with 1 and the same func/reg.
constexpr quint8 ADDR_REQUEST = 0;
constexpr quint8 ADDR_RESPONSE = 1;

// Key level 1 is the only one the R3 commands use (r3_config.dart, DFCmdModel keyLevel).
constexpr quint8 KEY_LEVEL = 1;
// The OTA commands use level 2, under a key the device's owner gets from DiFluid's cloud
// for one session (Level2Unlock below).
constexpr quint8 OTA_KEY_LEVEL = 2;

struct Command {
    quint8 func;
    quint16 reg;
};

// r3_config.dart `_cmds`.
constexpr Command DEVICE_PROPS{5, 2};   // R3_DEVICE_PROPS
constexpr Command MEAS_SINGLE{3, 18};   // R3_DET_REG_MEAS_SINGLE
constexpr Command MEAS_AVG{3, 19};      // R3_DET_REG_MEAS_AVG — same result layout
constexpr Command BATTERY_STATUS{3, 15}; // R3_DET_REG_BATTERY_STATUS — the app never sends it
// R3_DET_REG_SETTING_POWEROFF_TIME: one byte, the auto-off option, stored on the device. The
// app's field is "timeout_seconds" but it sends the option's deviceValue (pp+0x5ac28):
// 1 = 3 min, 2 = 5 min, 3 = 10 min. There is no command to power off immediately.
constexpr Command POWEROFF_TIME{3, 24};
constexpr quint8 POWEROFF_3_MIN = 1;
// Heartbeat, shared by DiFluid models (M_HEART_REG_GET in balance_config.dart). On the R2
// reply byte 5 is the battery percent: 0x60 in a trace where DiFluid's app showed 96 %.
constexpr Command HEARTBEAT{10, 0};
// R2_DET_REG_DET_RESULT (r2_config.dart): the R2 reports every run step here once FF01
// notifications are on, and stops reporting on its DF DF channel.
constexpr Command R2_DET_RESULT{3, 6};
// The R2's commands on FF01 (r2_config.dart `_cmds`, request models in brackets).
constexpr Command R2_START_SINGLE{3, 0};       // DET_REG_START_TYPE_MEAS  [none]
constexpr Command R2_START_AVERAGE{3, 2};      // DET_REG_START_TYPE_AVG   [count u8]
constexpr Command R2_BUTTON_TEST_COUNT{3, 12}; // DET_REG_BTN_MEAS_TIMES   [count u16]
constexpr Command R2_TEMP_UNIT{5, 19};         // DEVINFO_REG_TEMP_UNIT    [u8, 0 = °C]
constexpr Command R2_AUTO_TEST{5, 20};         // DEVINFO_REG_AUTO_CHECK   [u8, 1 = on]
// WiFi firmware update, the same on the R2 and RS (common_config.dart `_cmdsReverseAddr`).
// The first three are level 1, the last two level 2. Request models in brackets.
constexpr Command GET_SN_AND_MAC{6, 0};          // [none] -> sn char[16], mac[6]
constexpr Command VERIFICATION_RANDOM{6, 2};     // [random char[16]] -> cipher char[16]
constexpr Command CHECK_2_LEVEL_KEY{6, 4};       // [val char[16]] -> state u8
constexpr Command OTA_WIFI_WITH_CONNECT{0, 7};   // [ssid char[32], password char[64], url char[256]]
constexpr Command OTA_WIFI_ASK_STATE{0, 6};      // [none] -> val u8 (OtaWifiState)
// Where the three level-1 unlock steps answer (RS and R2, live 2026-11-29).
constexpr Command SN_AND_MAC_REPLY{6, 1};
constexpr Command CHALLENGE_ANSWER_REPLY{6, 3};  // carries the cloud challenge's answer
constexpr Command KEY_CHECK_REPLY{6, 6};
// Function codes whose frames carry update secrets (WiFi password, cloud challenge and its
// answer). Their contents stay out of every log.
constexpr bool isUpdateRegister(quint8 func) { return func == 0 || func == 6; }

// The product codes DiFluid's cloud knows each model by (device/config.dart
// bluetoothDeviceConfigs). Not the model a device reports: the RS reports "R3", and the
// cloud answers "nothing to update" for that, live 2026-11-29.
constexpr auto R2_PRODUCT_CODE = "DFT-R102";
constexpr auto RS_PRODUCT_CODE = "ZG301-C";

struct Message {
    quint8 addr = ADDR_REQUEST;
    quint8 func = 0;
    quint16 reg = 0;
    QByteArray payload;
    quint8 keyLevel = KEY_LEVEL; // what decode() found; encode() takes the level separately

    bool is(const Command& c) const { return func == c.func && reg == c.reg; }
};

quint16 crc16Modbus(const char* data, qsizetype len);

// `levelByte` is exposed so a test can reproduce a captured frame byte for byte;
// its low two bits are the key level. The other forms draw the top bits at random,
// as the app does.
QByteArray encode(const Message& message, const Cipher& cipher, quint8 levelByte);
QByteArray encode(const Message& message, const Cipher& cipher);
QByteArray encodeAtLevel(const Message& message, const Cipher& cipher, quint8 keyLevel);

// The key level a complete frame declares, or nullopt if it is not a whole frame.
std::optional<quint8> keyLevelOf(const QByteArray& wire);

// A complete wire frame, DA DA through 0A 0A. Returns nullopt, with the reason in
// `whyNot`, for anything that is not a frame, fails a checksum, or declares a key level
// other than `keyLevel` (KEY_LEVEL in the first form).
std::optional<Message> decode(const QByteArray& wire, const Cipher& cipher, QString* whyNot = nullptr);
std::optional<Message> decodeAtLevel(const QByteArray& wire, const Cipher& cipher, quint8 keyLevel,
                                     QString* whyNot);

// Splits and joins notifications into frames. A notification is normally one whole frame,
// but the R2 has sent two in one (a 152-byte notification, live); one that does not end
// in 0A 0A is held until the rest arrives. Inside a frame every 0A is escaped except a
// bare checksum, so a frame ends at 0A 0A DA DA, or at a final 0A 0A once its body
// unescapes to 16k+2 bytes.
class Assembler {
public:
    using Describer = std::function<QString(const QByteArray& bytes)>;
    // How discarded bytes are written into `dropped`; hex when unset.
    void setDescriber(Describer describe) { m_describe = std::move(describe); }

    // The frames completed by this chunk, in order. Anything discarded is described in `dropped`.
    QList<QByteArray> feed(const QByteArray& chunk, QString* dropped);
    void clear() { m_buffer.clear(); }

private:
    QString describe(const QByteArray& bytes) const;

    QByteArray m_buffer;
    Describer m_describe;
};

// Bytes from an encrypted channel, as they may appear in a log: hex, unless the frame is
// on an update register or cannot be identified. A level-1 frame is encrypted with the
// app's public key, so its hex is as readable as plaintext.
QString loggableBytes(const QByteArray& bytes, const Cipher& cipher);

// One encrypted characteristic: the RS's only channel, the R2's FF01. It does not log —
// a driver logs what it returns, under its own tag — so the wording is written once.
class Channel {
public:
    Channel(const Cipher& cipher, const QBluetoothUuid& service, const QBluetoothUuid& characteristic)
        : m_cipher(cipher), m_service(service), m_characteristic(characteristic) {
        m_assembler.setDescriber([cipher](const QByteArray& bytes) { return loggableBytes(bytes, cipher); });
    }

    // Encodes and writes a request; returns the line to log, and false in `sent`
    // when encryption failed and nothing was written. A level-2 send needs the
    // session cipher set; without it nothing is written.
    QString send(ScaleBleTransport& transport, const Command& command, const QByteArray& payload,
                 bool* sent);
    QString sendAtLevel(ScaleBleTransport& transport, const Command& command, const QByteArray& payload,
                        quint8 keyLevel, bool* sent);
    // The messages a notification completes, in order, each carrying its key level.
    // Each discarded frame or byte run is described in `problems`.
    QList<Message> receive(const QByteArray& notification, QStringList* problems);
    // The level-2 cipher for one update session.
    void setLevel2Cipher(const Cipher& cipher) { m_level2 = cipher; }
    void clearLevel2Cipher() { m_level2.reset(); }
    void clear() { m_assembler.clear(); m_level2.reset(); }
    Padding padding() const { return m_cipher.padding; }

private:
    Cipher m_cipher;
    std::optional<Cipher> m_level2;
    QBluetoothUuid m_service;
    QBluetoothUuid m_characteristic;
    Assembler m_assembler;
};

// The battery percent in a heartbeat reply, if the payload carries one.
std::optional<int> heartbeatBatteryPercent(const QByteArray& payload);

// DET_REG_DET_RESULT (r2_config.dart, 101 bytes packed little-endian). Offsets used:
// temperature_prism f32 @12, concentration_model_display0 f32 @28, refra_display f32 @36,
// bat_power u8 @46, det_result u8 @71, det_error_code u8 @72, avg_result f32 @97.
// A live single read of 1.52 % TDS (V230) carried 1.521 in model_display0, 0 in avg_result.
struct R2Result {
    quint8 detResult = 0;
    quint8 errorCode = 0;
    float tds = 0;
    float temperatureC = 0;
    float refraction = 0;
    int battery = -1;

    // Seen live: 11 "test started", 0 a reading, 2 a failure. The app also treats 6 and 9
    // as final readings and 3 as a failure (isR2MeasureFinalSuccessPayload,
    // isR2MeasureErrorPayload).
    bool succeeded() const { return detResult == 0 || detResult == 6 || detResult == 9; }
    bool failed() const { return detResult == 2 || detResult == 3; }
};
std::optional<R2Result> parseR2Result(const QByteArray& payload);

// What a failed R2 result means. det_result 2 carries DFDetError codes 1-4, the same
// four failures the DF DF protocol reports as class 2 (a live dry read gave 2/3); 3 is
// a hardware fault, worded as the R2's screen shows it (3/1 live = "error 0x01").
QString r2ErrorReason(const R2Result& result);

// R3_DEVICE_PROPS response (66 bytes): sn char[16], mac[6], product_model char[12],
// version char[32].
struct DeviceProps {
    QString serial;
    QString model;
    QString firmware;
};
std::optional<DeviceProps> parseDeviceProps(const QByteArray& payload);
// The R2's DEVICE_PROPS (common_config.dart, 212 bytes seen): mac[6], version char[32],
// sn char[16], m_mac_addr[6], qrcode char[64] — the model is the text in qrcode.
std::optional<DeviceProps> parseR2DeviceProps(const QByteArray& payload);

// DET_REG_MEAS_RESULT (30 bytes, packed little-endian): error_code u8, brix f32,
// brix_avg f32, count u8, temperature f32, error_flags u32, refraction f32,
// x_pos_glue f32, x_pos_liquid f32. The app shows `brix` as the TDS
// (tds_measure_payload.dart parseR3TdsMeasurePayload).
struct MeasResult {
    quint8 errorCode = 0;
    float brix = 0;
    float temperatureC = 0;
    quint32 errorFlags = 0;
    float refraction = 0;

    // tds_measure_payload.dart isR3MeasureErrorPayload.
    bool failed() const { return errorCode != 0 || errorFlags != 0; }
};
std::optional<MeasResult> parseMeasResult(const QByteArray& payload);

// What went wrong, one entry per set error flag, in the app's wording (i18n/config/en.dart)
// except where RefractometerDevice already words the same failure. R3DetErrorCodeUtil::fromFlags tests
// each reason's mask; the masks are not in the decompiled output, so bit = enum index
// (r3_enum.dart localName order) is assumed. 0xFFFF, the app's "unknown", yields nothing.
QStringList errorReasons(quint32 errorFlags);

// R3_DET_REG_BATTERY_STATUS: soc_percent u8, voltage_mv i32, is_charging u8.
struct BatteryStatus {
    int percent = 0;
    int millivolts = 0;
    bool charging = false;
};
std::optional<BatteryStatus> parseBatteryStatus(const QByteArray& payload);

// ---- WiFi firmware update (dev_ota.dart DFDeviceOta) ----

// GET_SN_AND_MAC reply. `mac` is upper-case hex without separators: the app strips the
// colons from its MAC string before sending it to the cloud; the case is unverified.
struct SnAndMac {
    QString serial;
    QString mac;
};
std::optional<SnAndMac> parseSnAndMac(const QByteArray& payload);

// A char[N] request field: the bytes, zero-filled to N. nullopt if they do not fit.
std::optional<QByteArray> fixedField(const QByteArray& bytes, qsizetype size);

// The level-2 session key and the proof CHECK_2_LEVEL_KEY carries (checkCipher @0x1374360,
// AES128CBC.encryptAndReturnHex @0x1373f28 in libapp.so):
//   key   = hex-decode(the first half of the cloud's bleKey string)
//   iv    = hex-decode(the first 32 hex digits of sha256(utf8(random)))
//   proof = the first 16 bytes of AES-CBC(key, iv, ASCII "000102030405060708090a0b0c0d0e0f")
// The request field is 16 bytes; under CBC the first block does not depend on padding.
struct Level2Unlock {
    Cipher cipher;
    QByteArray proof;
};
// nullopt, with the reason in `whyNot` (never the secret), if bleKey is not 64 hex digits.
std::optional<Level2Unlock> deriveLevel2(const QString& bleKey, const QString& random, Padding padding,
                                         QString* whyNot);

// OTA_REG_WIFI_WITH_CONNECT. The app rewrites the firmware URL's scheme from https to
// http (startWifiUpgrade @0x13731bc); the device downloads over plain HTTP. nullopt if a
// field is too long for its slot.
std::optional<QByteArray> otaWifiConnectPayload(const QString& ssid, const QString& password,
                                                const QString& firmwareUrl);

// OTA_REG_WIFI_ASK_STATE values, as dev_ota.dart's polling closure (0x13735fc) treats them.
enum class OtaWifiState {
    Connecting,        // 1, 2
    Begun,             // 6: the device reached the network and is updating on its own
    WifiFailed,        // 3: shown by the app as "Wrong password."
    NetworkFailed,     // anything else: "Cannot provide internet connection."
};
OtaWifiState classifyOtaWifiState(quint8 value);

} // namespace DiFluidFrame
