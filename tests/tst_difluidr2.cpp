#include <QtTest>
#include <QSignalSpy>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QtEndian>

#include "ble/refractometers/difluidr2.h"
#include "ble/refractometers/difluidrs.h"
#include "ble/refractometers/refractometermodel.h"
#include "ble/scales/scalefactory.h"
#include "ble/refractometers/difluidframe.h"
#include "ble/refractometers/refractometerproxy.h"
#include "ble/protocol/de1characteristics.h"
#include "mocks/MockScaleBleTransport.h"
#include "mocks/ScriptedNetworkAccessManager.h"
#include "messagecapture.h"
#include "core/difluidcloudclient.h"
#include "core/difluidfirmwareupdatecontroller.h"
#include "core/appsettings.h"
#include "ble/refractometerrecovery.h"
#include "remote/shotreviewsessions.h"

class RecoveryDiscoveryReplay : public QObject {
    Q_OBJECT
public:
    bool hunt = true;
    bool connected = false;
    bool disabled = false;
    bool flashing = false;
    bool scanning = false;
    int scans = 0;
    bool isRefractometerHunt() const { return hunt; }
    bool isRefractometerConnected() const { return connected; }
    bool isDisabled() const { return disabled; }
    bool firmwareUpdateActive() const { return flashing; }
    void setFlashing(bool active) {
        flashing = active;
        if (active) {
            scanning = false;
            emit disconnectRefractometerRequested();
        } else if (hunt) {
            scan();
        }
        emit firmwareUpdateActiveChanged();
    }
    void scan() { scanning = true; ++scans; }
signals:
    void refractometerConnectedChanged();
    void refractometerHuntChanged(bool active);
    void disabledChanged();
    void firmwareUpdateActiveChanged();
    void disconnectRefractometerRequested();
};

// Test DiFluid R2 refractometer BLE packet parsing, checksum validation,
// and device name matching.
//
// Protocol: header 0xDF 0xDF, func, cmd, datalen, data, additive checksum.
// Func 3 = Device Action. Pack 0 = status, Pack 1 = temperature, Pack 2 = TDS, Pack 3 = average TDS.

// A refractometer that implements nothing beyond the pure virtuals, standing in for a
// device without the R2's optional features (the R1). Lets the base-class defaults be
// tested without dragging another driver's dependencies into this binary.
class MinimalRefractometer : public RefractometerDevice {
    Q_OBJECT
public:
    bool isConnected() const override { return true; }
    double tds() const override { return 0.0; }
    double temperature() const override { return 0.0; }
    bool isMeasuring() const override { return false; }
    QString name() const override { return QStringLiteral("stub"); }
    void connectToDevice(const QBluetoothDeviceInfo&) override {}
    void disconnectFromDevice() override {}
    void requestMeasurement() override { ++m_singleRequests; }

    int m_singleRequests = 0;
};

// DiFluid RS against frames captured from a physical RS (firmware V003-018, SN
// L21016C11A05018) talking to DiFluid's own app. Three are app requests, two the
// device's replies. Reproducing the requests byte for byte pins the cipher, the
// padding rule, the escaping and both checksums; frame kTimezone ends in a bare
// FA checksum, the app quirk the codec has to mirror.

namespace {

// R3_DEVICE_PROPS request, level byte FD.
const QByteArray kPropsRequest = QByteArray::fromHex("dada62f8c69f0352e37f2d6f19f851fa0a57b1fd830a0a");
// Its reply: 66-byte payload, one escaped 0A in the ciphertext.
const QByteArray kPropsReply = QByteArray::fromHex(
    "dada9598a0de910b8757c5b3ca836afa0a6745bad345439648bea28d0ced994e72fcd06e3d27"
    "0530c1aec04e7d623545fda8ed2caaa230b9d5bc439402cce1fdf59bb17ef3a06e2be6997b17"
    "99d61e8d8694b6491b0a0a");
const QByteArray kPropsPayload = QByteArray::fromHex(
    "4c323130313643313141303530313800a0f26273d0d45233000000000000000000005630303"
    "32d303138000000000000000000000000000000000000000000000000");
// func 4 / reg 2, payload F2 (the app setting UTC-7), level 4D, bare FA checksum.
const QByteArray kTimezone = QByteArray::fromHex("dada0b54bfb31c756e6df366db2af678c9db4dfa0a0a");
// func 4 / reg 1, an 8-byte payload, so a whole block of padding. Level 4D.
const QByteArray kTimeSync = QByteArray::fromHex(
    "dada9c40b13707eebe777cf0606494537bfdbd56a4205584f2dc2bea2c62dde4f5194dba0a0a");
const QByteArray kTimePayload = QByteArray::fromHex("b84d0b6b00000000");

// DiFluid's app sending an R2 (DFT-R102, V230) a heartbeat on FF01 under the R2 key.
const QByteArray kR2HeartbeatRequest = QByteArray::fromHex("dada7b20bfc045a5e1759274d5f9949e729459bf0a0a");
// Its timezone write: 9 bytes before padding, the case that shows the R2's odd padding.
const QByteArray kR2Timezone = QByteArray::fromHex(
    "dada701eb34e1f45baf6246e1e2f642beb8970a139d9cb7fb7915408bc0f8a41ac3549560a0a");

// A reading a live RS (V003-018) sent: 0.08 % TDS at 20.5 °C, RI 1.33313. The firmware
// sends 39 bytes, nine more than the documented 30-byte layout.
const QByteArray kCapturedMeasurement = QByteArray::fromHex(
    "00d5cea13dd5cea13d014cafa34100000000faa3aa3f77771343f3ada6448502919dc83d015085");

QByteArray measResultPayload(quint8 errorCode, float brix, float tempC, quint32 errorFlags = 0) {
    QByteArray p(39, '\0');
    auto* b = reinterpret_cast<uchar*>(p.data());
    b[0] = errorCode;
    qToLittleEndian<float>(brix, b + 1);
    qToLittleEndian<float>(tempC, b + 10);
    qToLittleEndian<quint32>(errorFlags, b + 14);
    qToLittleEndian<float>(1.3412f, b + 18);
    return p;
}

QByteArray rsDeviceFrame(const DiFluidFrame::Command& c, const QByteArray& payload) {
    return DiFluidFrame::encode({DiFluidFrame::ADDR_RESPONSE, c.func, c.reg, payload}, DiFluidFrame::RS_CIPHER);
}


// --- WiFi firmware update fixtures ---

const QString kBleKey = QStringLiteral("00112233445566778899aabbccddeeff0123456789abcdef0123456789abcdef");
const QString kRandom = QStringLiteral("abcdefghijklmnop");
const QString kChallengeAnswer = QStringLiteral("ZYXWVUTSRQPONMLK");
// The serial L21016C11A05018 and MAC A0:F2:62:73:D0:D4, as the device's 6/1 reply carries them.
const QByteArray kSnAndMacReply = QByteArray("L21016C11A05018").leftJustified(16, '\0') + QByteArray::fromHex("a0f26273d0d4");
// deriveLevel2(kBleKey, kRandom)'s proof, checked against openssl in deriveLevel2's own test.
const QByteArray kKeyProofHex = "533b169735e31667e5947af80045815a";
const QString kPassword = QStringLiteral("hunter2-secret");
const QString kAccessToken = QStringLiteral("test-access-token-7f3a");

QByteArray cloudReply(const QJsonValue& data, int code = 200, const QString& msg = QStringLiteral("success")) {
    return QJsonDocument(QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), msg},
                                     {QStringLiteral("data"), data}}).toJson(QJsonDocument::Compact);
}

QByteArray versionReply(bool needsUpdate) {
    return cloudReply(QJsonObject{{QStringLiteral("isNeedUpdate"), needsUpdate},
                                  {QStringLiteral("deviceVersion"), QStringLiteral("V003-019")},
                                  {QStringLiteral("deviceBinUrl"), QStringLiteral("https://fw.example/rs.bin")},
                                  {QStringLiteral("updateDescList"), QJsonArray{QStringLiteral("Fix A"), QStringLiteral("Fix B")}}});
}

} // namespace

class tst_DiFluidR2 : public QObject {
    Q_OBJECT

private:
    // Build an R2 packet with valid additive checksum
    // Protocol: DF DF <func> <cmd> <datalen> <data...> <checksum>
    // Checksum = sum of all preceding bytes (0 to N-2 in final packet), mod 256
    static QByteArray buildR2Packet(uint8_t func, uint8_t cmd, const QByteArray& data) {
        QByteArray pkt;
        pkt.append(static_cast<char>(0xDF));  // Header
        pkt.append(static_cast<char>(0xDF));  // Header
        pkt.append(static_cast<char>(func));  // Function
        pkt.append(static_cast<char>(cmd));   // Command
        pkt.append(static_cast<char>(data.size()));  // DataLen

        pkt.append(data);

        // Additive checksum of all bytes so far (before appending checksum byte)
        uint8_t checksum = 0;
        for (qsizetype i = 0; i < pkt.size(); ++i) {
            checksum += static_cast<uint8_t>(pkt[i]);
        }
        pkt.append(static_cast<char>(checksum));
        return pkt;
    }

    // Build a TDS packet: Func=3, Cmd=0, PackNo=2, TDS raw = tds * 100
    static QByteArray buildTdsPacket(double tds) {
        uint16_t raw = static_cast<uint16_t>(qRound(tds * 100.0));
        QByteArray data;
        data.append(static_cast<char>(0x02));  // PackNo = 2 (TDS result)
        data.append(static_cast<char>((raw >> 8) & 0xFF));
        data.append(static_cast<char>(raw & 0xFF));
        return buildR2Packet(0x03, 0x00, data);
    }

    // Build an average TDS packet: Func=3, Cmd=0, PackNo=3, TDS raw = tds * 100
    static QByteArray buildAverageTdsPacket(double tds) {
        uint16_t raw = static_cast<uint16_t>(qRound(tds * 100.0));
        QByteArray data;
        data.append(static_cast<char>(0x03));  // PackNo = 3 (average TDS result)
        data.append(static_cast<char>((raw >> 8) & 0xFF));
        data.append(static_cast<char>(raw & 0xFF));
        return buildR2Packet(0x03, 0x00, data);
    }

    // Build a full TDS packet incl. refractive index: PackNo=2,
    // Data1-2 = tds*100, Data3-6 = ri*100000 (big-endian)
    static QByteArray buildTdsPacketWithRi(double tds, double ri) {
        uint16_t tdsRaw = static_cast<uint16_t>(qRound(tds * 100.0));
        uint32_t riRaw = static_cast<uint32_t>(qRound(ri * 100000.0));
        QByteArray data;
        data.append(static_cast<char>(0x02));  // PackNo = 2 (TDS result)
        data.append(static_cast<char>((tdsRaw >> 8) & 0xFF));
        data.append(static_cast<char>(tdsRaw & 0xFF));
        data.append(static_cast<char>((riRaw >> 24) & 0xFF));
        data.append(static_cast<char>((riRaw >> 16) & 0xFF));
        data.append(static_cast<char>((riRaw >> 8) & 0xFF));
        data.append(static_cast<char>(riRaw & 0xFF));
        return buildR2Packet(0x03, 0x00, data);
    }

    // Build a device-model response: Func=0, Cmd=1, Data = ASCII model string
    static QByteArray buildDeviceModelPacket(const QByteArray& model) {
        return buildR2Packet(0x00, 0x01, model);
    }

    // Build a temperature packet: Func=3, Cmd=0, PackNo=1
    // Prism temp = temp * 10, tank temp = temp * 10, both in the DEVICE's unit.
    // unit: -1 omits Data5 entirely (firmware predating the unit byte, dataLen 5),
    //        0 = °C, 1 = °F.
    static QByteArray buildTemperaturePacket(double temp, int unit = -1,
                                            double tankTemp = -999.0) {
        // Prism and tank default to DIFFERENT values, so swapping the two reads in the
        // driver cannot pass. DiFluid's worked example is 79.1 prism / 78.8 tank.
        uint16_t raw = static_cast<uint16_t>(qRound(temp * 10.0));
        uint16_t tankRaw = static_cast<uint16_t>(
            qRound((tankTemp > -900.0 ? tankTemp : temp - 0.3) * 10.0));
        QByteArray data;
        data.append(static_cast<char>(0x01));  // PackNo = 1 (temperature)
        data.append(static_cast<char>((raw >> 8) & 0xFF));      // Prism temp high
        data.append(static_cast<char>(raw & 0xFF));              // Prism temp low
        data.append(static_cast<char>((tankRaw >> 8) & 0xFF));  // Tank temp high
        data.append(static_cast<char>(tankRaw & 0xFF));          // Tank temp low
        if (unit >= 0)
            data.append(static_cast<char>(unit));            // Data5: 0 = °C, 1 = °F
        return buildR2Packet(0x03, 0x00, data);
    }

    // Build a status packet: Func=3, Cmd=0, PackNo=0, Data1=status
    static QByteArray buildStatusPacket(uint8_t status) {
        QByteArray data;
        data.append(static_cast<char>(0x00));  // PackNo = 0 (status)
        data.append(static_cast<char>(status));
        return buildR2Packet(0x03, 0x00, data);
    }

    // Build an error response: Func=3, Cmd=254, Data=errClass+errCode
    static QByteArray buildErrorPacket(uint8_t errClass, uint8_t errCode) {
        QByteArray data;
        data.append(static_cast<char>(errClass));
        data.append(static_cast<char>(errCode));
        return buildR2Packet(0x03, 0xFE, data);
    }

    // RS: walks a fresh driver to the point where it has sent its device-info query.
    static void bringToAwaitingIdentity(DiFluidRS& rs) {
        rs.onTransportConnected();
        rs.onCharacteristicsDiscoveryFinished(Refractometer::DiFluidRS::SERVICE);
        rs.onNotificationsEnabled(Refractometer::DiFluidRS::CHARACTERISTIC);
        emit rs.m_transport->characteristicWritten(Refractometer::DiFluidRS::CHARACTERISTIC);
    }

    static void bringToReady(DiFluidRS& rs) {
        bringToAwaitingIdentity(rs);
        rs.onCharacteristicChanged(Refractometer::DiFluidRS::CHARACTERISTIC, kPropsReply);
        QVERIFY(rs.isConnected());
    }


    // A connected RS with the update controller following it, and the version check
    // answered. Timers are shortened so a test runs in milliseconds.
    struct UpdateRig {
        MockScaleBleTransport* transport = new MockScaleBleTransport;
        DiFluidRS rs{transport};
        ScriptedNam nam;
        RefractometerProxy proxy;
        DiFluidFirmwareUpdateController controller{&nam};
    };

    static void bringUpdateRigToAvailable(UpdateRig& rig) {
        // Polls are driven by hand (onPollTick) so no wait can starve the device of replies.
        rig.controller.m_pollTimer.setInterval(60000);
        rig.controller.m_replyTimer.setInterval(2000);
        rig.controller.setToken(kAccessToken);
        rig.nam.responses.append({versionReply(true)});
        bringToReady(rig.rs);
        rig.proxy.setTarget(&rig.rs);
        rig.controller.setRefractometer(&rig.proxy);
        QTRY_VERIFY(rig.controller.updateAvailable());
    }

    static std::optional<DiFluidFrame::Message> lastWrite(const UpdateRig& rig) {
        const QByteArray wire = rig.transport->m_writes.last();
        if (DiFluidFrame::keyLevelOf(wire) == DiFluidFrame::OTA_KEY_LEVEL) {
            const auto unlock = DiFluidFrame::deriveLevel2(kBleKey, kRandom, DiFluidFrame::Padding::Zeros, nullptr);
            return DiFluidFrame::decodeAtLevel(wire, unlock->cipher, DiFluidFrame::OTA_KEY_LEVEL, nullptr);
        }
        return DiFluidFrame::decode(wire, DiFluidFrame::RS_CIPHER);
    }

    static void reply(UpdateRig& rig, const DiFluidFrame::Command& c, const QByteArray& payload, bool level2 = false) {
        QByteArray wire;
        if (level2) {
            const auto unlock = DiFluidFrame::deriveLevel2(kBleKey, kRandom, DiFluidFrame::Padding::Zeros, nullptr);
            wire = DiFluidFrame::encodeAtLevel({DiFluidFrame::ADDR_RESPONSE, c.func, c.reg, payload},
                                               unlock->cipher, DiFluidFrame::OTA_KEY_LEVEL);
        } else {
            wire = rsDeviceFrame(c, payload);
        }
        rig.rs.onCharacteristicChanged(Refractometer::DiFluidRS::CHARACTERISTIC, wire);
    }

    // Walks a started session through the cloud and key steps to the WiFi request.
    static void unlockSession(UpdateRig& rig) {
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("random"), kRandom}})});
        rig.nam.responses.append({cloudReply(kBleKey)});  // a bare string, the other accepted form
        rig.controller.startUpdate(QStringLiteral("CafeNet"), kPassword);
        QVERIFY(lastWrite(rig)->is(DiFluidFrame::GET_SN_AND_MAC));
        reply(rig, DiFluidFrame::SN_AND_MAC_REPLY,
              kSnAndMacReply);
        QTRY_VERIFY(lastWrite(rig)->is(DiFluidFrame::VERIFICATION_RANDOM));
        QCOMPARE(lastWrite(rig)->payload, kRandom.toUtf8());
        reply(rig, DiFluidFrame::CHALLENGE_ANSWER_REPLY, kChallengeAnswer.toLatin1());
        QTRY_VERIFY(lastWrite(rig)->is(DiFluidFrame::CHECK_2_LEVEL_KEY));
        QCOMPARE(lastWrite(rig)->payload.toHex(), kKeyProofHex);
        reply(rig, DiFluidFrame::KEY_CHECK_REPLY, QByteArray(1, '\1'));
        QVERIFY(lastWrite(rig)->is(DiFluidFrame::OTA_WIFI_WITH_CONNECT));
        QCOMPARE(rig.controller.stateName(), QStringLiteral("connecting"));
    }

private slots:
    void proxyTargetAnnouncementsAreNotMeasurementReadings() {
        RefractometerProxy proxy;
        MinimalRefractometer device;
        QSignalSpy propertyChanges(&proxy, &RefractometerProxy::tdsChanged);
        QSignalSpy readings(&proxy, &RefractometerProxy::measurementReading);
        QSignalSpy starts(&proxy, &RefractometerProxy::measurementStarted);
        QSignalSpy finishes(&proxy, &RefractometerProxy::measurementFinished);
        QSignalSpy complete(&proxy, &RefractometerProxy::measurementComplete);
        proxy.setTarget(&device);
        QCOMPARE(propertyChanges.count(), 1);
        QCOMPARE(readings.count(), 0);
        emit device.tdsChanged(7.5);
        emit device.measurementComplete();
        QCOMPARE(readings.count(), 1);
        QCOMPARE(readings.first().first().toDouble(), 7.5);
        QCOMPARE(complete.count(), 1);
        proxy.setTarget(nullptr);
        QCOMPARE(propertyChanges.count(), 3);
        QCOMPARE(readings.count(), 1);
        QCOMPARE(starts.count(), 0);
        QCOMPARE(finishes.count(), 0);
    }

    void init() {
        QTest::failOnWarning();
        AppSettings().remove(QStringLiteral("difluid"));  // the update controller's sign-in
    }

    void firmwareResumeRestoresRecoveryAfterScanError()
    {
        RecoveryDiscoveryReplay discovery;
        QTimer timer;
        timer.setSingleShot(true);
        int attempt = 3;
        connectRefractometerRecovery(&discovery, &timer, &timer, attempt, 5,
                                    [] { return true; }, [] {});
        QObject::connect(&discovery, &RecoveryDiscoveryReplay::disconnectRefractometerRequested,
                         &timer, &QTimer::stop);
        QObject::connect(&timer, &QTimer::timeout, &discovery, [&] { discovery.scan(); });
        timer.start(60000);
        discovery.setFlashing(true);
        QVERIFY(!timer.isActive());
        QCOMPARE(attempt, 0);

        // The browser hunt stays open; no huntChanged signal will rescue it.
        discovery.setFlashing(false);
        QCOMPARE(discovery.scans, 1);
        QVERIFY(timer.isActive());
        QCOMPARE(timer.interval(), 5);
        discovery.scanning = false; // onScanError ends the immediate scan chain
        QTRY_COMPARE(discovery.scans, 2);
        QVERIFY(discovery.scanning);
    }

    void firmwareResumeRespectsRecoveryGates_data()
    {
        QTest::addColumn<bool>("paired");
        QTest::addColumn<bool>("hunt");
        QTest::addColumn<bool>("connected");
        QTest::addColumn<bool>("disabled");
        QTest::newRow("forgotten") << false << true << false << false;
        QTest::newRow("review closed") << true << false << false << false;
        QTest::newRow("already connected") << true << true << true << false;
        QTest::newRow("BLE disabled") << true << true << false << true;
    }

    void firmwareResumeRespectsRecoveryGates()
    {
        QFETCH(bool, paired);
        QFETCH(bool, hunt);
        QFETCH(bool, connected);
        QFETCH(bool, disabled);
        RecoveryDiscoveryReplay discovery;
        QTimer timer;
        timer.setSingleShot(true);
        int attempt = 2;
        connectRefractometerRecovery(&discovery, &timer, &timer, attempt, 60000,
                                    [&] { return paired; }, [] {});
        discovery.setFlashing(true);
        discovery.hunt = hunt;
        discovery.connected = connected;
        discovery.disabled = disabled;
        discovery.setFlashing(false);
        QVERIFY(!timer.isActive());
        QCOMPARE(attempt, 0);
    }

    void recoveryEventsPreserveAnActiveBackoff()
    {
        RecoveryDiscoveryReplay discovery;
        QTimer timer;
        timer.setSingleShot(true);
        int attempt = 3;
        connectRefractometerRecovery(&discovery, &timer, &timer, attempt, 5000,
                                    [] { return true; }, [] {});
        timer.start(60000);
        emit discovery.refractometerConnectedChanged();
        emit discovery.refractometerHuntChanged(true);
        emit discovery.disabledChanged();
        QCOMPARE(attempt, 3);
        QCOMPARE(timer.interval(), 60000);
    }

    void physicalStartFreezesOwnerBeforeAnyReading_data() {
        QTest::addColumn<int>("status");
        QTest::newRow("average") << 4;
        QTest::newRow("loop") << 7;
        QTest::newRow("single") << 11;
    }

    void physicalStartFreezesOwnerBeforeAnyReading() {
        QFETCH(int, status);
        auto* transport = new MockScaleBleTransport;
        DiFluidR2 r2(transport);
        r2.m_connected = true;
        r2.m_characteristicsReady = true;
        RefractometerProxy proxy;
        proxy.setTarget(&r2);
        ShotReviewSessions sessions;
        const QString remote = QStringLiteral("00000000-0000-4000-8000-000000000001");
        const QString native = QStringLiteral("00000000-0000-4000-8000-000000000002");
        const QString a = QStringLiteral("00000000-0000-4000-8000-000000000101");
        const QString b = QStringLiteral("00000000-0000-4000-8000-000000000102");
        sessions.openClient(remote);
        sessions.openClient(native, true);
        sessions.hold(remote, a, 101);
        sessions.hold(native, b, 102);
        QVERIFY(sessions.setActive(remote, a, true));
        connect(&proxy, &RefractometerProxy::measurementStarted, this,
                [&sessions] { sessions.noteMeasurementStarted(); });
        connect(&proxy, &RefractometerProxy::measurementFinished, this,
                [&sessions] { sessions.finishMeasurement(); });
        QString readingOwner, completedOwner;
        connect(&proxy, &RefractometerProxy::measurementReading, this,
                [&sessions, &readingOwner](double) { readingOwner = sessions.measurementOwner(); });
        connect(&proxy, &RefractometerProxy::measurementComplete, this,
                [&sessions, &completedOwner] { completedOwner = sessions.measurementOwner(); });
        QSignalSpy starts(&proxy, &RefractometerProxy::measurementStarted);

        r2.handlePacket(buildStatusPacket(static_cast<uint8_t>(status)));
        QCOMPARE(starts.count(), 1);
        QVERIFY(sessions.measuring());
        QVERIFY(r2.m_measurementTimer.isActive());
        // Preserve the driver's request-side property while exposing actual runs.
        QVERIFY(!r2.isMeasuring());
        QVERIFY(sessions.setActive(native, b, true));
        QCOMPARE(sessions.measurementOwner(), a);
        QVERIFY(!sessions.beginMeasurement(native, b));
        proxy.requestMeasurement();
        proxy.requestAveragedMeasurement(3);
        QVERIFY(transport->m_writes.isEmpty());

        r2.handlePacket(buildLoopRunPacket(2, tdsPayload(7.5)));
        QCOMPARE(readingOwner, a);
        r2.handlePacket(buildLoopRunPacket(0, QByteArray(1, char(9))));
        QCOMPARE(completedOwner, a);
        QCOMPARE(starts.count(), 1);
        QVERIFY(!sessions.measuring());
        QCOMPARE(sessions.measurementOwner(), b);
        QVERIFY(!r2.m_measurementTimer.isActive());
        QVERIFY(sessions.beginMeasurement(native, b));
        proxy.requestMeasurement();
        QCOMPARE(transport->m_writes.size(), 1);
    }

    void physicalRunAbortsReleaseOwnership_data() {
        QTest::addColumn<QString>("end");
        for (const char* end : {"timeout", "deviceError", "disconnect", "explicitDisconnect",
                                "transportError", "runCeiling"})
            QTest::newRow(end) << QString::fromLatin1(end);
    }

    void physicalRunAbortsReleaseOwnership() {
        QFETCH(QString, end);
        DiFluidR2 r2(nullptr);
        RefractometerProxy proxy;
        proxy.setTarget(&r2);
        ShotReviewSessions sessions;
        connect(&proxy, &RefractometerProxy::measurementStarted, this,
                [&sessions] { sessions.noteMeasurementStarted(); });
        connect(&proxy, &RefractometerProxy::measurementFinished, this,
                [&sessions] { sessions.finishMeasurement(); });
        QSignalSpy finishes(&proxy, &RefractometerProxy::measurementFinished);
        QSignalSpy complete(&proxy, &RefractometerProxy::measurementComplete);
        r2.handlePacket(buildStatusPacket(7));
        QVERIFY(sessions.measuring());
        if (end == QLatin1String("timeout")) {
            r2.handlePacket(buildLoopRunPacket(2, tdsPayload(7.5)));
            r2.m_measurementTimer.start(20);
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Measurement timeout"));
            QTRY_COMPARE(finishes.count(), 1);
        } else if (end == QLatin1String("deviceError")) {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("No liquid .*class=2 code=3"));
            r2.handlePacket(buildErrorPacket(2, 3));
        } else if (end == QLatin1String("disconnect")) {
            QTest::ignoreMessage(QtInfoMsg, QRegularExpression("Transport disconnected"));
            r2.onTransportDisconnected();
        } else if (end == QLatin1String("explicitDisconnect")) {
            r2.disconnectFromDevice();
        } else if (end == QLatin1String("transportError")) {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Transport error"));
            r2.onTransportError(QStringLiteral("link lost"));
        } else {
            r2.m_maxRunMs = 0;
            QTest::qWait(2);
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("still reporting progress"));
            r2.handlePacket(buildStatusPacket(8));
        }
        QCOMPARE(finishes.count(), 1);
        QCOMPARE(complete.count(), 0);
        QVERIFY(!sessions.measuring());
        QVERIFY(!r2.m_runInFlight);
        QVERIFY(!r2.m_measurementTimer.isActive());
        // A trailing terminal notification does not invent another run boundary.
        r2.handlePacket(buildStatusPacket(9));
        QCOMPARE(finishes.count(), 1);
    }

    // === Checksum validation ===

    void checksumValidForCorrectPacket() {
        DiFluidR2 r2(nullptr);
        QByteArray pkt = buildTdsPacket(8.50);
        QVERIFY(r2.validateChecksum(pkt));
    }

    void checksumInvalidForCorruptedPacket() {
        DiFluidR2 r2(nullptr);
        QByteArray pkt = buildTdsPacket(8.50);
        // Corrupt one data byte
        pkt[5] = static_cast<char>(static_cast<uint8_t>(pkt[5]) ^ 0xFF);
        QVERIFY(!r2.validateChecksum(pkt));
    }

    void checksumInvalidForShortPacket() {
        DiFluidR2 r2(nullptr);
        QByteArray pkt;
        pkt.append(static_cast<char>(0xDF));
        pkt.append(static_cast<char>(0xDF));
        QVERIFY(!r2.validateChecksum(pkt));
    }

    void checksumValidForMinimumPacket() {
        // 6-byte packet with dataLen=0 should pass validation
        DiFluidR2 r2(nullptr);
        QByteArray pkt = buildR2Packet(0x01, 0x00, QByteArray());
        QCOMPARE(pkt.size(), 6);
        QVERIFY(r2.validateChecksum(pkt));
    }

    // === TDS packet parsing ===

    void parseTdsPacketEmitsSignal() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::tdsChanged);

        QByteArray pkt = buildTdsPacket(8.50);
        r2.handlePacket(pkt);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), 8.50);
        QCOMPARE(r2.tds(), 8.50);
    }

    void parseTdsPacketEmitsMeasurementComplete() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::measurementComplete);

        r2.handlePacket(buildTdsPacket(10.25));

        QCOMPARE(spy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    void parseTdsPacketZero() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::tdsChanged);

        r2.handlePacket(buildTdsPacket(0.0));

        QCOMPARE(spy.count(), 1);
        QCOMPARE(r2.tds(), 0.0);
    }

    void parseTdsPacketHighValue() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::tdsChanged);

        r2.handlePacket(buildTdsPacket(15.75));

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), 15.75);
    }

    // === Average TDS packet parsing (pack 3) ===

    void parseAverageTdsPacket() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);

        r2.handlePacket(buildAverageTdsPacket(9.25));

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(tdsSpy.at(0).at(0).toDouble(), 9.25);
        QCOMPARE(r2.tds(), 9.25);
        QCOMPARE(completeSpy.count(), 1);
    }

    // === Instrumentation: refractive index + device model (Brix-vs-TDS diagnosis) ===

    // A full pack-2 with the refractive-index sub-field still parses TDS correctly,
    // and the RI is logged for cross-checking whether concentration is TDS or Brix.
    void parseTdsPacketWithRefractiveIndex() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("Refractive index: 1\\.35520 \\(raw=135520\\)"));
        r2.handlePacket(buildTdsPacketWithRi(8.50, 1.35520));

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(tdsSpy.at(0).at(0).toDouble(), 8.50);
        QCOMPARE(r2.tds(), 8.50);
    }

    // Genuine R2 Extract reports model "DFT-R102" — logged as TDS-bearing.
    void parseDeviceModelGenuineExtract() {
        DiFluidR2 r2(nullptr);
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("Device model: \"DFT-R102\".*genuine R2 Extract"));
        r2.handlePacket(buildDeviceModelPacket("DFT-R102"));
    }

    // Any other model (Brix variant / rebrand / clone) is flagged so a Brix-as-TDS
    // reading is diagnosable from the log.
    void parseDeviceModelNonExtractFlagged() {
        DiFluidR2 r2(nullptr);
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("Device model: \"ATOM-R2X\".*NOT a standard R2 Extract"));
        r2.handlePacket(buildDeviceModelPacket("ATOM-R2X"));
    }

    // === Out-of-range sentinel rejection (regression) ===
    //
    // Field incident: a failed R2 measurement put raw 0xFFE5 (65509 → 655.09%)
    // in the TDS field one packet before an `R2 error class=0 code=2` storm.
    // The well-formed-but-impossible value passed the checksum, was emitted as
    // a real reading, and got autosaved onto the shot (EY 1342.9%). It must
    // never reach a consumer. Pack 2 is shared by the app "Read TDS" button
    // (single test) and the physical R2 Start button, so one gate covers both.

    void rejectsImplausiblyHighTds() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);

        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("TDS out of range.*raw=65509"));
        r2.handlePacket(buildTdsPacket(655.09));  // raw = 65509 = 0xFFE5

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(completeSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
        QCOMPARE(r2.tds(), 0.0);  // m_tds left untouched, no garbage retained
    }

    void rejectsImplausiblyHighAverageTds() {
        // Same gate must apply to the averaged result (pack 3).
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);

        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Average TDS out of range"));
        r2.handlePacket(buildAverageTdsPacket(655.09));

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(completeSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    void acceptsTdsAtTopOfDeviceRange() {
        // 30% is unusually strong but within the R2's physical range — the
        // guard must not reject real (if rare) readings.
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        r2.handlePacket(buildTdsPacket(30.00));

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(tdsSpy.at(0).at(0).toDouble(), 30.00);
        QCOMPARE(r2.tds(), 30.00);
    }

    // === Temperature packet parsing ===

    void parseTemperaturePacket() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::temperatureChanged);

        r2.handlePacket(buildTemperaturePacket(23.50));

        QCOMPARE(spy.count(), 1);
        // Temperature is prism temp / 10.0, encoded as tempC * 10
        QCOMPARE(spy.at(0).at(0).toDouble(), 23.50);
        QCOMPARE(r2.temperature(), 23.50);
    }

    // Data5 = 0: the device is already reporting Celsius, pass through unchanged.
    void parseTemperaturePacketCelsiusUnit() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::temperatureChanged);

        r2.handlePacket(buildTemperaturePacket(23.50, /*unit=*/0));

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), 23.50);
        QCOMPARE(r2.temperature(), 23.50);
    }

    // Data5 = 1: the device is reporting Fahrenheit and the driver must convert.
    // Values are DiFluid's own worked example from protocolR2.md (79.1 °F prism).
    // Before Data5 was honoured this surfaced as "79.1 °C".
    void parseTemperaturePacketFahrenheitConverted() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::temperatureChanged);

        r2.handlePacket(buildTemperaturePacket(79.1, /*unit=*/1));

        QCOMPARE(spy.count(), 1);
        const double expectedC = (79.1 - 32.0) * 5.0 / 9.0;  // ≈ 26.17
        QVERIFY(qAbs(spy.at(0).at(0).toDouble() - expectedC) < 0.001);
        QVERIFY(qAbs(r2.temperature() - expectedC) < 0.001);
        // Guard the actual regression: never report the raw Fahrenheit number.
        QVERIFY(qAbs(r2.temperature() - 79.1) > 1.0);
    }

    // The R2 echoes a settings write back (Func 1, Cmd 0 = temperature unit).
    // That echo is log-only — it must not be mistaken for measurement data.
    void settingsEchoIsNotTreatedAsMeasurement() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tempSpy(&r2, &DiFluidR2::temperatureChanged);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        QByteArray data;
        data.append(static_cast<char>(0x00));  // 0 = °C
        r2.handlePacket(buildR2Packet(0x01, 0x00, data));

        QCOMPARE(tempSpy.count(), 0);
        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(r2.temperature(), 0.0);
        QCOMPARE(r2.tds(), 0.0);
    }

    // === Status packet parsing ===

    void parseStatusFinished() {
        DiFluidR2 r2(nullptr);
        // Status 0 = "Test finished" — no signals emitted, just logged
        r2.handlePacket(buildStatusPacket(0x00));
        // No crash, no error
    }

    void parseStatusStarted() {
        DiFluidR2 r2(nullptr);
        // Status 11 = "Test started" — no signals emitted, just logged
        r2.handlePacket(buildStatusPacket(0x0B));
        // No crash, no error
    }

    // === Error response parsing (Func=3, Cmd=254) ===

    void parseErrorNoLiquid() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("No liquid .*class=2 code=3"));
        r2.handlePacket(buildErrorPacket(2, 3));  // errClass=2, errCode=3 = no liquid

        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(errorSpy.at(0).at(0).toString().contains("liquid"));
    }

    void parseErrorBeyondRange() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Beyond range .*class=2 code=4"));
        r2.handlePacket(buildErrorPacket(2, 4));  // errClass=2, errCode=4 = beyond range

        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(errorSpy.at(0).at(0).toString().contains("range"));
    }

    void parseErrorUnknown() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);

        // Cmd=255 = unknown error: non-actionable, so it is logged but NOT
        // surfaced to the UI (errorOccurred is wired to the error dialog —
        // surfacing unknown/benign device errors spams it). Measuring state is
        // still cleared so the UI doesn't hang.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("R2 unknown error"));
        r2.handlePacket(buildR2Packet(0x03, 0xFF, QByteArray()));

        QCOMPARE(errorSpy.count(), 0);
        QCOMPARE(measSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    void parseErrorNonActionableNotSurfaced() {
        // Regression: the R2 emits a benign `class=0 code=2` error around a
        // SUCCESSFUL read. It carries no useful info (the data already arrived),
        // so it must be logged but NOT surfaced — before this gate it spammed
        // the error dialog once errorOccurred was wired to the UI. Only the
        // class-2 measurement failures (no-liquid / beyond-range) surface.
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);

        QTest::ignoreMessage(QtDebugMsg,
                             QRegularExpression("benign device status .*class=0 code=2"));
        r2.handlePacket(buildErrorPacket(0, 2));

        QCOMPARE(errorSpy.count(), 0);
        // Not surfaced, but the measuring state is still cleared so the UI
        // doesn't hang on a benign status error.
        QCOMPARE(measSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    // === Auto Test ===
    //
    // The device starts a measurement itself when the sample is loaded. The setting
    // lives on the R2 and persists there, so Decenza reads it back rather than storing
    // a preference of its own.

    void autoTestDefaultsOffAndIsSupported() {
        DiFluidR2 r2(nullptr);
        QVERIFY(r2.supportsAutoTest());
        // Never assumed: until the device answers, we report the factory default.
        QVERIFY(!r2.autoTest());
    }

    void autoTestStateFollowsTheDeviceEcho() {
        DiFluidR2 r2(nullptr);
        QSignalSpy spy(&r2, &DiFluidR2::autoTestChanged);

        QByteArray on;
        on.append(static_cast<char>(0x01));
        r2.handlePacket(buildR2Packet(0x01, 0x01, on));
        QVERIFY(r2.autoTest());
        QCOMPARE(spy.count(), 1);

        QByteArray off;
        off.append(static_cast<char>(0x00));
        r2.handlePacket(buildR2Packet(0x01, 0x01, off));
        QVERIFY(!r2.autoTest());
        QCOMPARE(spy.count(), 2);

        // A redundant echo is not a change.
        r2.handlePacket(buildR2Packet(0x01, 0x01, off));
        QCOMPARE(spy.count(), 2);
    }

    void autoTestEchoIsNotTreatedAsMeasurement() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy tempSpy(&r2, &DiFluidR2::temperatureChanged);

        QByteArray on;
        on.append(static_cast<char>(0x01));
        r2.handlePacket(buildR2Packet(0x01, 0x01, on));

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(tempSpy.count(), 0);
    }

    void autoTestEchoDisagreeingWithTheRequestIsVisible() {
        // Settings holds the intent and is pushed on connect; the device's echo is the
        // only evidence it landed. If they diverge the log has to say so — a dropped
        // write and a device that is simply off otherwise produce the same line, and
        // nobody greps for the absence of one.
        //
        // This test previously never issued a write, so it passed against a driver with
        // no divergence detection at all while its name claimed the opposite.
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy logSpy(r2.data(), &DiFluidR2::logMessage);

        QByteArray off;
        off.append(static_cast<char>(0x00));
        r2->handlePacket(buildR2Packet(0x01, 0x01, off));  // the status read on connect
        r2->setAutoTest(true);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Auto Test write did not take"));
        r2->handlePacket(buildR2Packet(0x01, 0x01, off));

        bool stated = false;
        for (const auto& e : logSpy)
            if (e.at(0).toString().contains(QLatin1String("did not take"))) stated = true;
        QVERIFY2(stated, "a write that the device did not honour was reported as normal");
        QVERIFY(!r2->autoTest());
    }

    void autoTestEchoMatchingTheRequestIsNotAWarning() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy logSpy(r2.data(), &DiFluidR2::logMessage);

        r2->handlePacket(buildR2Packet(0x01, 0x01, QByteArray(1, '\0')));  // reads off
        r2->setAutoTest(true);
        QByteArray on;
        on.append(static_cast<char>(0x01));
        r2->handlePacket(buildR2Packet(0x01, 0x01, on));

        QVERIFY(r2->autoTest());
        for (const auto& e : logSpy)
            QVERIFY2(!e.at(0).toString().contains(QLatin1String("did not take")),
                     "a write the device honoured was reported as a failure");
    }

    void deviceTestCountEchoDistinguishesAveragedFromSingle() {
        // This setting governs runs the DEVICE starts (physical button, Auto Test).
        // A log reader needs to be able to tell which mode a reading came from.
        DiFluidR2 r2(nullptr);
        QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);

        QByteArray three;
        three.append(static_cast<char>(0x03));
        r2.handlePacket(buildR2Packet(0x01, 0x03, three));

        QByteArray one;
        one.append(static_cast<char>(0x01));
        r2.handlePacket(buildR2Packet(0x01, 0x03, one));

        bool sawAveraged = false, sawSingle = false;
        for (const auto& e : logSpy) {
            const QString s = e.at(0).toString();
            if (s.contains(QLatin1String("count is now 3")) && s.contains(QLatin1String("averaged")))
                sawAveraged = true;
            if (s.contains(QLatin1String("count is now 1")) && s.contains(QLatin1String("single")))
                sawSingle = true;
        }
        QVERIFY2(sawAveraged, "a device test count above 1 was not reported as averaged");
        QVERIFY2(sawSingle, "a device test count of 1 was not reported as single");
    }

    void deviceTestCountEchoIsNotTreatedAsMeasurement() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy tempSpy(&r2, &DiFluidR2::temperatureChanged);

        QByteArray three;
        three.append(static_cast<char>(0x03));
        r2.handlePacket(buildR2Packet(0x01, 0x03, three));

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(tempSpy.count(), 0);
    }

    void deviceTestCountWriteRequiresAConnectedDevice() {
        DiFluidR2 r2(nullptr);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot set the device test count"));
        r2.setDeviceTestCount(3);
    }

    void autoTestWriteRequiresAConnectedDevice() {
        // The setting is written to the device, so there is nothing to do without one.
        // Silently no-oping would leave the user believing they had changed it.
        DiFluidR2 r2(nullptr);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot change Auto Test"));
        r2.setAutoTest(true);
        QVERIFY(!r2.autoTest());
    }

    void baseRefractometerDeclinesAutoTest() {
        // A device without the feature (the R1) must report that rather than pretend.
        // Exercised through the base defaults so this test does not drag the R1's
        // crypto dependencies into this binary.
        MinimalRefractometer plain;
        QVERIFY(!plain.supportsAutoTest());
        QVERIFY(!plain.autoTest());
        plain.setAutoTest(true);   // no-op, must not crash
        QVERIFY(!plain.autoTest());
    }

    void baseAveragedMeasurementFallsBackToASingleOne() {
        // Devices that cannot average still owe the caller a reading.
        MinimalRefractometer plain;
        plain.requestAveragedMeasurement(5);
        QCOMPARE(plain.m_singleRequests, 1);
    }

    // === Averaged measurement ===
    //
    // The R2 emits a full packet set per constituent test of an averaged run, so the
    // single-test result packet arrives once per test carrying THAT test's value. Which
    // packet is the real reading depends on the action code the response belongs to.
    // Packet shapes follow DiFluid's worked Average Test example in protocolR2.md.

    // Result packets under the Average Test action (Func 3, Cmd 1).
    static QByteArray buildAveragedRunPacket(uint8_t packNo, const QByteArray& payload) {
        QByteArray data;
        data.append(static_cast<char>(packNo));
        data.append(payload);
        return buildR2Packet(0x03, 0x01, data);
    }

    static QByteArray tdsPayload(double tds) {
        const quint16 raw = static_cast<quint16>(qRound(tds * 100.0));
        QByteArray p;
        p.append(static_cast<char>((raw >> 8) & 0xFF));
        p.append(static_cast<char>(raw & 0xFF));
        return p;
    }

    // Pack 4 under an averaged run: avg prism, avg tank, tests done, tests total.
    static QByteArray buildAverageProgressPacket(uint8_t completed, uint8_t total) {
        QByteArray p;
        p.append(QByteArray(4, '\0'));               // averaged prism + tank temps
        p.append(static_cast<char>(completed));
        p.append(static_cast<char>(total));
        return buildAveragedRunPacket(4, p);
    }

    static QByteArray buildAveragedRunStatusPacket(uint8_t status) {
        QByteArray p;
        p.append(static_cast<char>(status));
        return buildAveragedRunPacket(0, p);
    }

    // The R2 answers a heartbeat on its encrypted FF01 channel; byte 5 is the battery.
    // Reply captured from DiFluid's app while it showed 96 %. The RS key cannot open
    // it, so the two ciphers cannot be swapped unnoticed.
    void encryptedHeartbeatReportsBattery() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy battery(r2.data(), &RefractometerDevice::batteryChanged);
        r2->requestHeartbeat();
        const auto sent = DiFluidFrame::decode(transport->m_writes.last(), DiFluidFrame::R2_CIPHER);
        QVERIFY(sent);
        QVERIFY(sent->is(DiFluidFrame::HEARTBEAT));

        const QByteArray reply = QByteArray::fromHex(
            "dada491c26fdece27a9a058b0b9478bb9285251531b7ab4ab285d0a4819632a6c2be3aad42e4a83f6d6cb"
            "fd26e735805133cc1c00a0a");
        QVERIFY(!DiFluidFrame::decode(reply, DiFluidFrame::RS_CIPHER));
        r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC, reply);
        QCOMPARE(battery.count(), 1);
        QCOMPARE(r2->batteryLevel(), 96);
    }

    // With FF01 on, the R2 reports runs there. A live dry read sent "test started"
    // (det_result 11) and then det_result 2 / code 3, which is no liquid.
    static QByteArray r2Result(const QByteArray& payload) {
        return DiFluidFrame::encode({DiFluidFrame::ADDR_RESPONSE, DiFluidFrame::R2_DET_RESULT.func,
                                     DiFluidFrame::R2_DET_RESULT.reg, payload}, DiFluidFrame::R2_CIPHER);
    }

    void encryptedDryReadReportsNoLiquid() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy started(r2.data(), &RefractometerDevice::measurementStarted);
        QSignalSpy errors(r2.data(), &RefractometerDevice::errorOccurred);
        QSignalSpy tds(r2.data(), &RefractometerDevice::tdsChanged);
        const auto ch = Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC;

        r2->onCharacteristicChanged(ch, r2Result(QByteArray::fromHex("00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000b000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000")));
        QCOMPARE(started.count(), 1);
        QCOMPARE(r2->batteryLevel(), -1);  // the all-zero start frame is not a flat battery

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Measurement failed: No liquid detected"));
        r2->onCharacteristicChanged(ch, r2Result(QByteArray::fromHex(
            "13870b6b0000000048e1dc41ae47ab417b14ac4100000000000000000000000000000000000000000000000064115fe087163e000080bff4872543b5e2f142000080bf000000000203007d06990364000004006419c9c775be0000bea3bdbe00000000000000000000000000000000000000000000000000")));
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.first().first().toString(), QString::fromLatin1(RefractometerDevice::NO_LIQUID_ERROR));
        QCOMPARE(tds.count(), 0);
        QCOMPARE(r2->batteryLevel(), 95);
    }

    // Read TDS on FF01 (live, V230): the R2 answered with two frames in one 152-byte
    // notification. Each must be decoded; dropping the pair loses the run's start.
    void encryptedNotificationCarryingTwoFramesYieldsBoth() {
        const QByteArray notification = QByteArray::fromHex(
            "dadae6d7f781db25a55e08929ffadab75acb78d630fb230d47ccd0f6d6a463d4979f9c906d47db1e91e7fbdf4407"
            "38198aac2a21fafa63316bb8e33413493273ff8c9e79431c08fe9b1aff25fdf76f7f71c742bb2215574570c1a2eb"
            "c23d493c6287ad5a4cb20db5ec2b9ad6f595d22a9988c5e665892ecc74ec46602ea23fa0bf280f35c9c70a0adada"
            "fa0a8145be6463903c7ccd0fbd1441648975ed0a0a");
        DiFluidFrame::Assembler assembler;
        QString dropped;
        const QList<QByteArray> frames = assembler.feed(notification, &dropped);
        QVERIFY2(dropped.isEmpty(), qPrintable(dropped));
        QCOMPARE(frames.size(), 2);
        for (const QByteArray& frame : frames) {
            QString whyNot;
            QVERIFY2(DiFluidFrame::decode(frame, DiFluidFrame::R2_CIPHER, &whyNot), qPrintable(whyNot));
        }

    }

    // A live single read the R2's screen showed as 1.52: det_result 0, the TDS in
    // concentration_model_display0, avg_result left at 0.
    void encryptedResultDeliversTds() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy tds(r2.data(), &RefractometerDevice::tdsChanged);
        QSignalSpy complete(r2.data(), &RefractometerDevice::measurementComplete);
        r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC, r2Result(QByteArray::fromHex(
            "77870b6b00000000ae47e7417b14ac41ae47ab419cc4f03f3937fd3f21b0c23f0000000098f7aa3f33fcaa3f64115f9da51f3eb43f253f40722543bac8ee42ca6fa3445332ea4200000062040d071b050009006419c9c775be0000bda3bc6f00000000000000000000000000000000000000000000000000")));
        QCOMPARE(tds.count(), 1);
        QCOMPARE(tds.first().first().toDouble(), 1.52);
        QCOMPARE(complete.count(), 1);
        QVERIFY(qAbs(r2->temperature() - 21.51) < 0.01);
        QCOMPARE(r2->batteryLevel(), 95);
    }

    // An R2 with FF01 is driven entirely there: it reports on the channel that last
    // spoke to it, and Auto Test set on DF DF did not start runs in that mode.
    void encryptedR2IsCommandedOnFf01() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        r2->m_encrypted = true;
        const auto lastSent = [&] {
            return DiFluidFrame::decode(transport->m_writes.last(), DiFluidFrame::R2_CIPHER);
        };

        const auto reply = [&](const DiFluidFrame::Command& c, const QByteArray& payload) {
            r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC,
                DiFluidFrame::encode({DiFluidFrame::ADDR_RESPONSE, c.func, c.reg, payload},
                                     DiFluidFrame::R2_CIPHER));
        };

        // Identity comes from DEVICE_PROPS, laid out as the 212-byte reply in the trace.
        QByteArray props(212, '\0');
        props.replace(6, 7, "V230-EN");
        props.replace(38, 15, "321314829A03053");
        props.replace(61, 8, "DFT-R102");
        reply(DiFluidFrame::DEVICE_PROPS, props);
        QCOMPARE(r2->m_serialNumber, QStringLiteral("321314829A03053"));
        QCOMPARE(r2->m_deviceModel, QStringLiteral("DFT-R102"));

        reply(DiFluidFrame::R2_AUTO_TEST, QByteArray(1, '\0'));  // the read: off
        r2->setAutoTest(true);
        auto sent = lastSent();
        QVERIFY(sent);
        QVERIFY(sent->is(DiFluidFrame::R2_AUTO_TEST));
        QCOMPARE(sent->payload, QByteArray(1, '\x01'));

        QSignalSpy autoTest(r2.data(), &RefractometerDevice::autoTestChanged);
        reply(DiFluidFrame::R2_AUTO_TEST, QByteArray(1, '\x01'));
        QCOMPARE(autoTest.count(), 1);
        QVERIFY(r2->autoTest());

        r2->requestMeasurement();
        sent = lastSent();
        QVERIFY(sent);
        QVERIFY(sent->is(DiFluidFrame::R2_START_SINGLE));
        QVERIFY(sent->payload.isEmpty());
    }

    // A DET_RESULT payload with only the fields the driver reads set.
    static QByteArray r2ResultPayload(quint8 detResult, float tds, float average = 0) {
        QByteArray p(101, '\0');
        auto* b = reinterpret_cast<uchar*>(p.data());
        qToLittleEndian<float>(21.0f, b + 12);
        qToLittleEndian<float>(tds, b + 28);
        b[71] = detResult;
        qToLittleEndian<float>(average, b + 97);
        return p;
    }

    // Toggled while a write is in flight, the newer choice goes out once the R2 echoes
    // the first; an echo that contradicts the write is reported and not retried.
    void encryptedAutoTestChangedMidWriteIsApplied() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        r2->m_encrypted = true;
        const auto echo = [&](char value) {
            r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC,
                DiFluidFrame::encode({DiFluidFrame::ADDR_RESPONSE, DiFluidFrame::R2_AUTO_TEST.func,
                                      DiFluidFrame::R2_AUTO_TEST.reg, QByteArray(1, value)},
                                     DiFluidFrame::R2_CIPHER));
        };
        const auto lastPayload = [&] {
            return DiFluidFrame::decode(transport->m_writes.last(), DiFluidFrame::R2_CIPHER)->payload;
        };

        echo('\0');  // the connect-time read: off
        r2->setAutoTest(true);
        const qsizetype writes = transport->m_writes.size();
        r2->setAutoTest(false);
        QCOMPARE(transport->m_writes.size(), writes);  // held behind the write in flight
        echo('\x01');
        QCOMPARE(transport->m_writes.size(), writes + 1);
        QCOMPARE(lastPayload(), QByteArray(1, '\0'));

        echo('\0');  // the second write took; nothing more to send
        QCOMPARE(transport->m_writes.size(), writes + 1);

        r2->setAutoTest(true);
        QCOMPARE(transport->m_writes.size(), writes + 2);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Auto Test write did not take"));
        echo('\0');
        QCOMPARE(transport->m_writes.size(), writes + 2);
    }

    // Only a start status opens a run: a calibration status must not arm the
    // "stopped responding" watchdog.
    void encryptedNonStartStatusOpensNoRun() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        QSignalSpy started(r2.data(), &RefractometerDevice::measurementStarted);
        r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC,
                                    r2Result(r2ResultPayload(12, 0)));
        QCOMPARE(started.count(), 0);
        QVERIFY(!r2->m_measurementTimer.isActive());
    }

    // An averaged run over FF01: the count goes in the request, and the result's
    // avg_result is the reading rather than the last single value.
    void encryptedAveragedRun() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));
        r2->m_encrypted = true;
        QSignalSpy tds(r2.data(), &RefractometerDevice::tdsChanged);
        r2->requestAveragedMeasurement(3);
        const auto sent = DiFluidFrame::decode(transport->m_writes.last(), DiFluidFrame::R2_CIPHER);
        QVERIFY(sent);
        QVERIFY(sent->is(DiFluidFrame::R2_START_AVERAGE));
        QCOMPARE(sent->payload, QByteArray(1, '\x03'));

        r2->onCharacteristicChanged(Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC,
                                    r2Result(r2ResultPayload(0, 1.4f, 1.47f)));
        QCOMPARE(tds.count(), 1);
        QCOMPARE(tds.first().first().toDouble(), 1.47);
        QVERIFY(!r2->isMeasuring());
    }

    // Put a driver in the state a connected one is in, so the bytes it writes can be
    // asserted. Previously these tests built the expected bytes and compared them to a
    // literal without ever calling the driver, which verified only their own arithmetic.
    static DiFluidR2* connectedDriver(MockScaleBleTransport* transport) {
        auto* r2 = new DiFluidR2(transport);
        r2->m_connected = true;
        r2->m_linkReachedReady = true;
        r2->m_characteristicsReady = true;
        return r2;
    }

    // An R2 that has FF01 is driven there from the first command: discovering the
    // characteristic selects it, and every connect-time request goes out encrypted.
    void encryptedChannelIsChosenAtDiscovery() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(new DiFluidR2(transport));
        emit transport->characteristicDiscovered(Refractometer::DiFluidR2::SERVICE,
                                                 Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC, 0);
        r2->m_characteristicsReady = true;
        r2->m_initTimer.start(0);
        QTRY_VERIFY(r2->isConnected());

        QList<DiFluidFrame::Command> sent;
        for (const QByteArray& wire : std::as_const(transport->m_writes)) {
            const auto m = DiFluidFrame::decode(wire, DiFluidFrame::R2_CIPHER);
            QVERIFY2(m, qPrintable(QString::fromLatin1(wire.toHex(' '))));  // nothing on DF DF
            sent.append({m->func, m->reg});
        }
        const auto has = [&](const DiFluidFrame::Command& c) {
            return std::any_of(sent.cbegin(), sent.cend(),
                               [&](const DiFluidFrame::Command& s) { return s.func == c.func && s.reg == c.reg; });
        };
        QVERIFY(has(DiFluidFrame::DEVICE_PROPS));
        QVERIFY(has(DiFluidFrame::R2_AUTO_TEST));
        QVERIFY(has(DiFluidFrame::R2_TEMP_UNIT));
        QVERIFY(has(DiFluidFrame::HEARTBEAT));
    }

    // A dropped link reports the transport error first and the disconnect second.
    // The error clears m_connected, so a disconnect line reading it called every drop
    // a failed connect — on a field log, right after "Connected and ready".
    void droppedLinkIsNotReportedAsFailedConnect() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(new DiFluidR2(transport));
        r2->m_characteristicsReady = true;
        r2->m_initTimer.start(0);  // the real path to ready
        QTRY_VERIFY(r2->isConnected());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Transport error: link lost$"));
        r2->onTransportError("link lost");
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("Transport disconnected$"));
        r2->onTransportDisconnected();

        DiFluidR2 neverReady(nullptr);
        QTest::ignoreMessage(QtInfoMsg,
            QRegularExpression("Transport disconnected \\(connect attempt never reached ready\\)$"));
        neverReady.onTransportDisconnected();
    }

    void averagedRequestSendsTheDocumentedBytes() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        r2->requestAveragedMeasurement(3);

        // DF DF 03 01 01 03 C6 — verbatim from protocolR2.md's Average Test example.
        QVERIFY(!transport->m_writes.isEmpty());
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf03010103c6"));
    }

    void averagedTestCountIsClampedToTheDeviceRange() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("outside the device range"));
        r2->requestAveragedMeasurement(25);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf0301010acd"));  // 10

        r2->handlePacket(buildTdsPacket(7.5));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("outside the device range"));
        r2->requestAveragedMeasurement(0);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf03010101c4"));  // 1
    }

    void singleTestRequestSendsTheDocumentedBytes() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        r2->requestMeasurement();

        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf030000c1"));
    }

    void deviceTestCountSendsTheDocumentedBytes() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        r2->setDeviceTestCount(1);
        // DF DF 01 03 01 01 C4 — protocolR2.md's Set Number of Tests example.
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf01030101c4"));

        r2->setDeviceTestCount(99);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf0103010acd"));  // clamped to 10
    }

    void autoTestSendsTheDocumentedBytes() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        r2->handlePacket(buildR2Packet(0x01, 0x01, QByteArray(1, '\0')));  // reads off
        r2->setAutoTest(true);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf01010101c2"));
        r2->handlePacket(buildR2Packet(0x01, 0x01, QByteArray(1, '\1')));  // echo: on
        r2->setAutoTest(false);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf01010100c1"));
    }

    // Decenza's setting is applied on connect before the status read answers; the R2
    // is written only once that read shows a different value.
    void autoTestIsWrittenOnlyWhenTheDeviceDiffers() {
        auto* transport = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> r2(connectedDriver(transport));

        r2->setAutoTest(true);
        QVERIFY(transport->m_writes.isEmpty());
        r2->handlePacket(buildR2Packet(0x01, 0x01, QByteArray(1, '\0')));  // reads off
        QCOMPARE(transport->m_writes.size(), 1);
        QCOMPARE(transport->m_writes.last().toHex(), QByteArray("dfdf01010101c2"));

        auto* same = new MockScaleBleTransport;
        QScopedPointer<DiFluidR2> matching(connectedDriver(same));
        matching->setAutoTest(true);
        matching->handlePacket(buildR2Packet(0x01, 0x01, QByteArray(1, '\1')));  // already on
        QVERIFY(same->m_writes.isEmpty());
    }

    void aNonProgressStatusDoesNotKeepTheRunAlive() {
        // r2StatusIsProgress could `return true` unconditionally and every other test
        // still passes — which would defeat the watchdog entirely, the one thing the
        // no-timers-as-guards exception was granted to preserve.
        DiFluidR2 r2(nullptr);
        beginMeasuringWithShortWatchdog(r2, 60);

        QTest::qWait(40);
        r2.handlePacket(buildStatusPacket(1));  // Calibration finished — not progress

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Measurement timeout"));
        QTest::qWait(200);
        QVERIFY2(!r2.isMeasuring(), "a non-progress status kept the watchdog alive");
    }

    void perTestResultDuringAveragedRunIsNotAReading() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        beginMeasuringWithShortWatchdog(r2, 500);

        // Pack 2 under Cmd 1: one test of several, not the answer.
        r2.handlePacket(buildAveragedRunPacket(2, tdsPayload(9.99)));

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(completeSpy.count(), 0);
        QVERIFY2(r2.isMeasuring(), "an individual test ended the averaged run");
    }

    void singleTestResultIsStillTerminal() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        beginMeasuringWithShortWatchdog(r2, 500);

        r2.handlePacket(buildTdsPacket(8.50));  // Func 3, Cmd 0, pack 2

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(completeSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    void unrecognisedActionCodeStillDeliversAReading() {
        // A physical-button read is Cmd 0 (verified on hardware), so it already lands
        // on the single-test path. This covers codes we have not seen — and it is not
        // hypothetical: Cmd 3 (loop test) would have gone silent under an exhaustive
        // dispatch before we knew it existed. An
        // unrecognised one must behave as it did before the dispatch existed — a reading —
        // never silence.
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        QByteArray data;
        data.append(static_cast<char>(0x02));  // pack 2
        data.append(tdsPayload(8.50));
        r2.handlePacket(buildR2Packet(0x03, 0x07, data));  // Cmd 7: unknown action

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(tdsSpy.at(0).at(0).toDouble(), 8.50);
    }

    void averagedRunEmitsEachConvergingAverageAndCompletesOnlyAtTheEnd() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        QSignalSpy progressSpy(&r2, &DiFluidR2::averageProgress);
        beginMeasuringWithShortWatchdog(r2, 500);

        const double runningAverages[] = { 8.40, 8.46, 8.50 };
        for (int test = 0; test < 3; ++test) {
            r2.handlePacket(buildAveragedRunStatusPacket(5));                     // ongoing
            r2.handlePacket(buildAveragedRunPacket(2, tdsPayload(8.60)));         // this test
            r2.handlePacket(buildAveragedRunPacket(3, tdsPayload(runningAverages[test])));
            r2.handlePacket(buildAverageProgressPacket(test + 1, 3));

            // Each averaged result is delivered, but the run is not over.
            QCOMPARE(tdsSpy.count(), test + 1);
            QCOMPARE(completeSpy.count(), 0);
            QVERIFY(r2.isMeasuring());
        }

        QCOMPARE(progressSpy.count(), 3);
        // Assert an intermediate emission, not just the last: the final one is (3, 3),
        // so swapping completed and total would pass unnoticed.
        QCOMPARE(progressSpy.at(0).at(0).toInt(), 1);
        QCOMPARE(progressSpy.at(0).at(1).toInt(), 3);
        QCOMPARE(progressSpy.at(2).at(0).toInt(), 3);
        QCOMPARE(progressSpy.at(2).at(1).toInt(), 3);

        // Terminal status ends the run; the value is already in hand.
        r2.handlePacket(buildAveragedRunStatusPacket(6));
        QCOMPARE(completeSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
        QCOMPARE(r2.tds(), 8.50);
    }

    void missingTerminalStatusDoesNotLoseTheReading() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        beginMeasuringWithShortWatchdog(r2, 50);

        r2.handlePacket(buildAveragedRunPacket(3, tdsPayload(8.50)));

        // Status 6 never arrives — the watchdog clears the spinner, but the user keeps
        // the reading. Losing the value here is the failure mode this design avoids.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Measurement timeout"));
        QTest::qWait(200);

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(r2.tds(), 8.50);
        QVERIFY(!r2.isMeasuring());
    }

    void deviceInitiatedAveragedRunStillDelivers() {
        // The R2's own test-count setting applies to measurements started on the device,
        // so a run the app never requested can be a multi-test average. m_measuring is
        // false throughout — handling must not depend on having asked.
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QVERIFY(!r2.isMeasuring());

        r2.handlePacket(buildAveragedRunStatusPacket(4));
        r2.handlePacket(buildAveragedRunPacket(2, tdsPayload(8.60)));
        r2.handlePacket(buildAveragedRunPacket(3, tdsPayload(8.50)));
        r2.handlePacket(buildAverageProgressPacket(1, 1));
        r2.handlePacket(buildAveragedRunStatusPacket(6));

        QCOMPARE(tdsSpy.count(), 1);
        QCOMPARE(r2.tds(), 8.50);
        // The physical run's watchdog stops at its terminal status too.
        QVERIFY(!r2.m_measurementTimer.isActive());
    }

    void averagedResultIsGatedLikeAnyOtherReading() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        beginMeasuringWithShortWatchdog(r2, 500);

        // The out-of-range sentinel lands in the same field as a real reading.
        QByteArray payload;
        payload.append(static_cast<char>(0xFF));
        payload.append(static_cast<char>(0xE5));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("out of range"));
        r2.handlePacket(buildAveragedRunPacket(3, payload));

        // Rejected, but mid-run the run continues: ending our side while the R2 keeps
        // measuring would show an error dialog and then a good reading seconds later,
        // with the button re-enabled so a second run could be stacked on the first.
        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 0);
        QVERIFY2(r2.isMeasuring(), "a bad mid-run reading ended the run");
    }

    void terminalOutOfRangeReadingEndsTheRunWithAnError() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        beginMeasuringWithShortWatchdog(r2, 500);

        QByteArray payload;
        payload.append(static_cast<char>(0xFF));
        payload.append(static_cast<char>(0xE5));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("out of range"));
        r2.handlePacket(buildR2Packet(0x03, 0x00, QByteArray(1, char(2)) + payload));

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    // === Loop test (Cmd 3) ===
    //
    // Undocumented by DiFluid and absent from Beanconqueror's enum; observed on hardware
    // as what Auto Test escalates to on an unsettled prism. It re-measures until the
    // reading stops moving, then ends with status 9. Byte sequence below is a real run:
    // 7.65 then 7.64 four times, converging and stopping.

    static QByteArray buildLoopRunPacket(uint8_t packNo, const QByteArray& payload) {
        QByteArray data;
        data.append(static_cast<char>(packNo));
        data.append(payload);
        return buildR2Packet(0x03, 0x03, data);
    }

    void loopRunDeliversEachReadingWithoutEndingTheRun() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        beginMeasuringWithShortWatchdog(r2, 500);

        r2.handlePacket(buildLoopRunPacket(2, tdsPayload(7.65)));
        r2.handlePacket(buildLoopRunPacket(0, QByteArray(1, char(8))));   // ongoing
        r2.handlePacket(buildLoopRunPacket(2, tdsPayload(7.64)));
        r2.handlePacket(buildLoopRunPacket(2, tdsPayload(7.64)));

        // Every reading reaches consumers — latest wins, so the settled value survives.
        QCOMPARE(tdsSpy.count(), 3);
        QCOMPARE(r2.tds(), 7.64);
        // But the run is one settling measurement, not three finished ones.
        QCOMPARE(completeSpy.count(), 0);
        QVERIFY(r2.isMeasuring());

        r2.handlePacket(buildLoopRunPacket(0, QByteArray(1, char(9))));  // loop finished
        QCOMPARE(completeSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
        QCOMPARE(r2.tds(), 7.64);
    }

    void loopAndAveragedProgressNotesDescribeTheRightMechanism() {
        // A loop test re-measures one sample until it settles; an averaged run converges
        // on a mean. Calling a loop reading a "running average" names the wrong thing.
        DiFluidR2 loop(nullptr);
        QSignalSpy loopLog(&loop, &DiFluidR2::logMessage);
        beginMeasuringWithShortWatchdog(loop, 500);
        loop.handlePacket(buildLoopRunPacket(2, tdsPayload(7.65)));

        bool loopSettling = false, loopMislabelled = false;
        for (const auto& e : loopLog) {
            const QString s = e.at(0).toString();
            if (s.contains(QLatin1String("still settling"))) loopSettling = true;
            if (s.contains(QLatin1String("running average"))) loopMislabelled = true;
        }
        QVERIFY2(loopSettling, "loop reading was not described as still settling");
        QVERIFY2(!loopMislabelled, "loop reading was described as a running average");

        DiFluidR2 avg(nullptr);
        QSignalSpy avgLog(&avg, &DiFluidR2::logMessage);
        beginMeasuringWithShortWatchdog(avg, 500);
        avg.handlePacket(buildAveragedRunPacket(3, tdsPayload(7.83)));

        bool avgLabelled = false;
        for (const auto& e : avgLog)
            if (e.at(0).toString().contains(QLatin1String("running average"))) avgLabelled = true;
        QVERIFY2(avgLabelled, "averaged reading was not described as a running average");
    }

    void singleTestIsStillTerminalOnItsOwnResult() {
        // The loop-run handling must not change Cmd 0, which is what both the app button
        // and a physical R2 button press use.
        DiFluidR2 r2(nullptr);
        QSignalSpy completeSpy(&r2, &DiFluidR2::measurementComplete);
        beginMeasuringWithShortWatchdog(r2, 500);

        r2.handlePacket(buildTdsPacket(7.64));

        QCOMPARE(completeSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    // === Measurement liveness watchdog ===
    //
    // The watchdog exists to recover from a device that goes silent, which produces no
    // event for an event-based mechanism to see. It must NOT double as a ceiling on how
    // long a legitimate measurement may take — armed once at request time it was exactly
    // that, and an averaged run of several tests would trip it mid-run.
    //
    // Tests shorten the interval; 15s is not a unit-test timescale.

    // Put the driver in the state requestMeasurement() leaves it in, with a short
    // watchdog so a test can outlive it in a few hundred milliseconds.
    static void beginMeasuringWithShortWatchdog(DiFluidR2& r2, int intervalMs) {
        r2.m_measuring = true;
        r2.m_runInFlight = true;
        r2.m_runDeliveredReading = true;  // suppress the empty-run error unless a test wants it
        r2.m_runElapsed.start();
        r2.m_measurementTimer.setInterval(intervalMs);
        r2.m_measurementTimer.start();
    }

    void progressPacketsKeepALongRunAlive() {
        DiFluidR2 r2(nullptr);
        beginMeasuringWithShortWatchdog(r2, 300);

        // Five progress packets at 60ms — 300ms total, three watchdog intervals.
        // Any timeout would emit a warning and fail the test via failOnWarning().
        for (int i = 0; i < 5; ++i) {
            QTest::qWait(60);
            r2.handlePacket(buildStatusPacket(5));  // Average test ongoing
        }

        QVERIFY2(r2.isMeasuring(), "healthy long run was aborted by the watchdog");
        QVERIFY(r2.m_measurementTimer.isActive());
    }

    void slowTestStatusRestartsTheWatchdog() {
        DiFluidR2 r2(nullptr);
        beginMeasuringWithShortWatchdog(r2, 300);

        // Status 10 is the R2 saying "this individual test is running long" — precisely
        // when a fixed deadline would have fired.
        QTest::qWait(60);
        r2.handlePacket(buildStatusPacket(10));
        QTest::qWait(60);

        QVERIFY(r2.isMeasuring());
        QVERIFY(r2.m_measurementTimer.isActive());
    }

    void temperaturePacketIsProgressToo() {
        DiFluidR2 r2(nullptr);
        beginMeasuringWithShortWatchdog(r2, 300);

        QTest::qWait(60);
        r2.handlePacket(buildTemperaturePacket(23.5, /*unit=*/0));
        QTest::qWait(60);

        QVERIFY(r2.isMeasuring());
    }

    // The run ceiling was the headline of its commit and had no coverage at all:
    // m_runElapsed was never started by the test helper, so the MAX_RUN_MS branch never
    // executed. An inverted comparison would have shipped green.
    void anEndlesslyProgressingRunIsAbandoned() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        beginMeasuringWithShortWatchdog(r2, 5000);   // watchdog must not be what fires

        // Pretend the run started long ago. A loop test on a prism that never settles
        // emits progress every ~3s forever, which restarts the watchdog indefinitely —
        // and the review page disables the Read TDS button while measuring, so the
        // user's only escape was leaving the page.
        r2.m_maxRunMs = 1;          // three minutes is not a unit-test timescale
        r2.m_runElapsed.start();
        QTest::qWait(20);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("still reporting progress"));
        r2.handlePacket(buildStatusPacket(8));  // Loop test ongoing — progress

        QVERIFY2(!r2.isMeasuring(), "an endlessly-progressing run was never abandoned");
        QCOMPARE(errorSpy.count(), 1);
    }

    void aRunWhoseEveryReadingIsRejectedTellsTheUser() {
        // Mid-run rejections deliberately do not raise an error — the device is still
        // measuring. But the run then ended cleanly with the spinner stopping, the
        // field unchanged, and nothing said at all.
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        beginMeasuringWithShortWatchdog(r2, 5000);
        r2.m_runDeliveredReading = false;

        QByteArray sentinel;
        sentinel.append(static_cast<char>(0xFF));
        sentinel.append(static_cast<char>(0xE5));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("out of range"));
        r2.handlePacket(buildLoopRunPacket(2, sentinel));
        QCOMPARE(errorSpy.count(), 0);          // mid-run: stays quiet, run continues
        QVERIFY(r2.isMeasuring());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("without a usable reading"));
        r2.handlePacket(buildLoopRunPacket(0, QByteArray(1, char(9))));  // loop finished

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(errorSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
    }

    void silenceStillTimesOut() {
        // The property the no-timers-as-guards exception was granted for: a device that
        // stops answering entirely must not leave the UI waiting forever.
        DiFluidR2 r2(nullptr);
        QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);
        beginMeasuringWithShortWatchdog(r2, 50);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Measurement timeout"));
        QTest::qWait(200);

        QVERIFY2(!r2.isMeasuring(), "silent device did not time out");
        QCOMPARE(measSpy.count(), 1);
    }

    void resultStopsTheWatchdogAndLaterStatusChangesNothing() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        beginMeasuringWithShortWatchdog(r2, 300);

        r2.handlePacket(buildAverageTdsPacket(1.35));
        QCOMPARE(tdsSpy.count(), 1);
        QVERIFY(!r2.isMeasuring());
        QVERIFY(!r2.m_measurementTimer.isActive());

        // Status 6 (Average Test Finished) trails the result; it must not resurrect
        // the run or re-fire anything.
        r2.handlePacket(buildStatusPacket(6));
        QVERIFY(!r2.isMeasuring());
        QVERIFY(!r2.m_measurementTimer.isActive());
        QCOMPARE(tdsSpy.count(), 1);
    }

    void disconnectMidRunClearsMeasuring() {
        DiFluidR2 r2(nullptr);
        QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);
        beginMeasuringWithShortWatchdog(r2, 300);

        // An averaged run holds the measuring state open far longer than a single test,
        // so losing the link mid-run is a realistic case rather than a 2-second window.
        r2.onTransportDisconnected();

        QVERIFY(!r2.isMeasuring());
        QVERIFY(!r2.m_measurementTimer.isActive());
        QVERIFY(measSpy.count() >= 1);
    }

    // === Serial number reassembly ===
    //
    // Byte vectors are DiFluid's own worked example from protocolR2.md, which
    // decodes to "68B6B32417B0000".

    static QByteArray buildSerialPacket(uint8_t part, const char* fiveChars) {
        QByteArray data;
        data.append(static_cast<char>(part));
        data.append(QByteArray(fiveChars, 5));
        return buildR2Packet(0x00, 0x00, data);
    }

    void serialNumberAssembledFromThreeParts() {
        DiFluidR2 r2(nullptr);
        QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);

        r2.handlePacket(buildSerialPacket(0, "68B6B"));
        r2.handlePacket(buildSerialPacket(1, "32417"));
        r2.handlePacket(buildSerialPacket(2, "B0000"));

        QCOMPARE(r2.m_serialNumber, QStringLiteral("68B6B32417B0000"));
        bool logged = false;
        for (const auto& e : logSpy)
            if (e.at(0).toString().contains(QLatin1String("68B6B32417B0000"))) logged = true;
        QVERIFY2(logged, "complete serial number was not logged");
    }

    void serialNumberPartsArrivingOutOfOrder() {
        DiFluidR2 r2(nullptr);

        // Deliberately reversed — BLE notification ordering is not guaranteed.
        r2.handlePacket(buildSerialPacket(2, "B0000"));
        r2.handlePacket(buildSerialPacket(0, "68B6B"));
        r2.handlePacket(buildSerialPacket(1, "32417"));

        QCOMPARE(r2.m_serialNumber, QStringLiteral("68B6B32417B0000"));
    }

    void partialSerialNumberIsNotReportedAsIdentity() {
        DiFluidR2 r2(nullptr);
        QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);

        r2.handlePacket(buildSerialPacket(0, "68B6B"));
        r2.handlePacket(buildSerialPacket(2, "B0000"));

        // Middle part missing: no serial number exists yet.
        QVERIFY(r2.m_serialNumber.isEmpty());
        for (const auto& e : logSpy) {
            const QString line = e.at(0).toString();
            QVERIFY2(!line.contains(QLatin1String("Serial number: ")),
                     "a partial serial was logged as the device identity");
        }
    }

    void malformedSerialPartIsRejected() {
        DiFluidR2 r2(nullptr);

        // Part index beyond the three the device sends.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("part index 9 out of range"));
        r2.handlePacket(buildSerialPacket(9, "XXXXX"));

        // Truncated payload.
        QByteArray shortData;
        shortData.append(static_cast<char>(0x00));
        shortData.append("AB", 2);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Serial number packet too short"));
        r2.handlePacket(buildR2Packet(0x00, 0x00, shortData));

        QVERIFY(r2.m_serialNumber.isEmpty());
    }

    // === Status and error naming ===
    //
    // Field logs are read by people and by AI assistants triaging over MCP, so the
    // names are an interface. These tests assert on the emitted log text.

    void statusCodesAreLoggedByName() {
        struct { uint8_t code; const char* fragment; } cases[] = {
            {  0, "Test finished" },
            {  1, "Calibration finished" },
            {  4, "Average test started" },
            {  5, "Average test ongoing" },
            {  6, "Average test finished" },
            {  7, "Loop test started" },
            {  8, "Loop test ongoing" },
            {  9, "Loop test finished" },
            { 10, "running long" },
            { 11, "Test started" },
            { 12, "Calibration started" },
        };

        for (const auto& c : cases) {
            DiFluidR2 r2(nullptr);
            QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);
            r2.handlePacket(buildStatusPacket(c.code));

            bool found = false;
            for (const auto& entry : logSpy)
                if (entry.at(0).toString().contains(QLatin1String(c.fragment))) found = true;
            QVERIFY2(found, qPrintable(QString("status %1 was not logged as \"%2\"")
                                           .arg(c.code).arg(c.fragment)));
        }
    }

    void unknownStatusCodeStillLogsItsNumber() {
        DiFluidR2 r2(nullptr);
        QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);
        QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);

        r2.handlePacket(buildStatusPacket(200));

        bool found = false;
        for (const auto& entry : logSpy)
            if (entry.at(0).toString().contains(QLatin1String("200"))) found = true;
        QVERIFY2(found, "unnamed status code was not logged with its number");
        // An unrecognised status must not move the measurement state machine.
        QCOMPARE(measSpy.count(), 0);
    }

    void hardwareErrorNamesTheOnScreenCode() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        QSignalSpy logSpy(&r2, &DiFluidR2::logMessage);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("hardware error.*code 7"));
        r2.handlePacket(buildErrorPacket(3, 7));

        bool found = false;
        for (const auto& entry : logSpy)
            if (entry.at(0).toString().contains(QLatin1String("code 7"))) found = true;
        QVERIFY2(found, "hardware error did not report the code shown on the device screen");
        QCOMPARE(errorSpy.count(), 1);
        QCOMPARE(errorSpy.first().first().toString(), QStringLiteral("Error 0x07"));
    }

    // Error packets as a V230 R2 sends them: a leading 00, then class and code.
    void capturedErrorPacketsCarryClassAndCodeAfterALeadingByte() {
        DiFluidR2 r2(nullptr);
        QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("class=2 code=3"));
        r2.handlePacket(QByteArray::fromHex("dfdf03fe03000203c7"));  // dry prism
        QCOMPARE(errorSpy.count(), 1);
        QCOMPARE(errorSpy.first().first().toString(), QString::fromLatin1(RefractometerDevice::NO_LIQUID_ERROR));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("class=3 code=1"));
        r2.handlePacket(QByteArray::fromHex("dfdf03fe03000301c6"));  // screen showed Error 0x01
        QCOMPARE(errorSpy.count(), 2);
        QCOMPARE(errorSpy.last().first().toString(), QStringLiteral("Error 0x01"));
    }

    // Every failure reaches the user, so a failed run never just stops the spinner.
    void measurementFailuresAreSurfaced() {
        const QStringList expected = {QStringLiteral("Measurement failed"), QStringLiteral("Calibration failed")};
        for (uint8_t code : { uint8_t(1), uint8_t(2) }) {
            DiFluidR2 r2(nullptr);
            QSignalSpy errorSpy(&r2, &DiFluidR2::errorOccurred);
            QSignalSpy measSpy(&r2, &DiFluidR2::measuringChanged);

            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*class=2"));
            r2.handlePacket(buildErrorPacket(2, code));

            QCOMPARE(errorSpy.count(), 1);
            QCOMPARE(errorSpy.first().first().toString(), expected.at(code - 1));
            QCOMPARE(measSpy.count(), 1);
            QVERIFY(!r2.isMeasuring());
        }
    }

    // === Invalid packets ===

    void rejectsShortPacket() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);
        QSignalSpy tempSpy(&r2, &DiFluidR2::temperatureChanged);

        QByteArray shortPkt;
        shortPkt.append(static_cast<char>(0xDF));
        shortPkt.append(static_cast<char>(0xDF));
        r2.handlePacket(shortPkt);

        QCOMPARE(tdsSpy.count(), 0);
        QCOMPARE(tempSpy.count(), 0);
    }

    void rejectsWrongHeader() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        QByteArray pkt = buildTdsPacket(8.50);
        pkt[0] = 0x00;  // Wrong header
        r2.handlePacket(pkt);

        QCOMPARE(tdsSpy.count(), 0);
    }

    void rejectsBadChecksum() {
        DiFluidR2 r2(nullptr);
        QSignalSpy tdsSpy(&r2, &DiFluidR2::tdsChanged);

        QByteArray pkt = buildTdsPacket(8.50);
        // Corrupt the checksum
        pkt[pkt.size() - 1] = static_cast<char>(static_cast<uint8_t>(pkt[pkt.size() - 1]) + 1);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Checksum failed"));
        r2.handlePacket(pkt);

        QCOMPARE(tdsSpy.count(), 0);
    }

    // === UUIDs ===

    void serviceUuidIsCorrect() {
        QCOMPARE(Refractometer::DiFluidR2::SERVICE.toString(),
                 QString("{000000ff-0000-1000-8000-00805f9b34fb}"));
    }

    void characteristicUuidIsCorrect() {
        QCOMPARE(Refractometer::DiFluidR2::CHARACTERISTIC.toString(),
                 QString("{0000aa01-0000-1000-8000-00805f9b34fb}"));
    }

    // === DiFluid RS ===

    // === Codec, against the capture ===

    void encode_reproducesCapturedRequests_data() {
        QTest::addColumn<int>("func");
        QTest::addColumn<int>("reg");
        QTest::addColumn<QByteArray>("payload");
        QTest::addColumn<int>("level");
        QTest::addColumn<QByteArray>("wire");
        QTest::addColumn<bool>("r2");
        QTest::newRow("device props") << 5 << 2 << QByteArray() << 0xFD << kPropsRequest << false;
        QTest::newRow("bare FA checksum") << 4 << 2 << QByteArray::fromHex("f2") << 0x4D << kTimezone << false;
        QTest::newRow("whole pad block") << 4 << 1 << kTimePayload << 0x4D << kTimeSync << false;
        QTest::newRow("R2 heartbeat, R2 key") << 10 << 0 << QByteArray() << 0x59 << kR2HeartbeatRequest << true;
        QTest::newRow("R2 timezone, R2 padding") << 4 << 2 << QByteArray::fromHex("f2") << 0x49 << kR2Timezone << true;
    }

    void encode_reproducesCapturedRequests() {
        QFETCH(int, func);
        QFETCH(int, reg);
        QFETCH(QByteArray, payload);
        QFETCH(int, level);
        QFETCH(QByteArray, wire);
        QFETCH(bool, r2);
        const auto& cipher = r2 ? DiFluidFrame::R2_CIPHER : DiFluidFrame::RS_CIPHER;
        DiFluidFrame::Message m;
        m.func = quint8(func);
        m.reg = quint16(reg);
        m.payload = payload;
        QCOMPARE(DiFluidFrame::encode(m, cipher, quint8(level)).toHex(), wire.toHex());

        const auto back = DiFluidFrame::decode(wire, cipher);
        QVERIFY(back);
        QCOMPARE(back->func, quint8(func));
        QCOMPARE(back->reg, quint16(reg));
        QCOMPARE(back->payload, payload);
    }

    void decode_readsCapturedDeviceReply() {
        const auto m = DiFluidFrame::decode(kPropsReply, DiFluidFrame::RS_CIPHER);
        QVERIFY(m);
        QCOMPARE(m->addr, DiFluidFrame::ADDR_RESPONSE);
        QVERIFY(m->is(DiFluidFrame::DEVICE_PROPS));
        QCOMPARE(m->payload.toHex(), kPropsPayload.toHex());

        const auto props = DiFluidFrame::parseDeviceProps(m->payload);
        QVERIFY(props);
        QCOMPARE(props->serial, QStringLiteral("L21016C11A05018"));
        QCOMPARE(props->model, QStringLiteral("R3"));
        QCOMPARE(props->firmware, QStringLiteral("V003-018"));
    }

    void decode_rejectsDamagedFrames_data() {
        QTest::addColumn<QByteArray>("wire");
        QTest::addColumn<QString>("reason");

        // Byte 5 is 0x37, which no escape involves; 0x36 lowers the sum by one.
        QByteArray flipped = kTimeSync;
        flipped[5] = char(0x36);
        QTest::newRow("ciphertext bit flip") << flipped << QStringLiteral("frame checksum");

        // Damage in a later block with the frame checksum corrected: only the inner CRC
        // can catch it. (In block 0 it would scramble the header, caught earlier.) Wire
        // byte 40 is ciphertext byte 37, block 2; C1 -> C0 lowers the sum by one.
        QByteArray resummed = kPropsReply;
        resummed[40] = char(0xC0);
        const qsizetype sumAt = resummed.size() - 3;
        resummed[sumAt] = char(quint8(resummed[sumAt]) - 1);
        QTest::newRow("payload damage, checksum fixed") << resummed << QStringLiteral("CRC");

        QByteArray level2 = kTimeSync;
        const qsizetype levelAt = level2.size() - 4;
        level2[levelAt] = char((quint8(level2[levelAt]) & 0xFC) | 0x02);
        level2[levelAt + 1] = char(quint8(level2[levelAt + 1]) + 1);
        QTest::newRow("other key level") << level2 << QStringLiteral("key level");

        QTest::newRow("unterminated") << kTimeSync.chopped(1) << QStringLiteral("not a DA DA");
    }

    void decode_rejectsDamagedFrames() {
        QFETCH(QByteArray, wire);
        QFETCH(QString, reason);
        QString whyNot;
        QVERIFY(!DiFluidFrame::decode(wire, DiFluidFrame::RS_CIPHER, &whyNot));
        QVERIFY2(whyNot.contains(reason), qPrintable(whyNot));
    }

    // === WiFi firmware update: level-2 frames and payloads ===

    void level2_roundTripsOnlyAtItsOwnLevel() {
        QString whyNot;
        const auto unlock = DiFluidFrame::deriveLevel2(QString(64, QLatin1Char('a')), QStringLiteral("r"),
                                                       DiFluidFrame::Padding::Zeros, &whyNot);
        QVERIFY2(unlock, qPrintable(whyNot));
        const DiFluidFrame::Message m{DiFluidFrame::ADDR_RESPONSE, 0, 6, QByteArray::fromHex("06")};
        const QByteArray wire = DiFluidFrame::encodeAtLevel(m, unlock->cipher, DiFluidFrame::OTA_KEY_LEVEL);
        QCOMPARE(DiFluidFrame::keyLevelOf(wire), std::optional<quint8>(2));

        const auto back = DiFluidFrame::decodeAtLevel(wire, unlock->cipher, DiFluidFrame::OTA_KEY_LEVEL, &whyNot);
        QVERIFY2(back, qPrintable(whyNot));
        QCOMPARE(back->keyLevel, DiFluidFrame::OTA_KEY_LEVEL);
        QVERIFY(back->is(DiFluidFrame::OTA_WIFI_ASK_STATE));
        QCOMPARE(back->payload, m.payload);

        QVERIFY(!DiFluidFrame::decode(wire, unlock->cipher, &whyNot));
        QVERIFY2(whyNot.contains(QStringLiteral("key level")), qPrintable(whyNot));
        const QByteArray level3 = DiFluidFrame::encodeAtLevel(m, unlock->cipher, 3);
        QVERIFY(!DiFluidFrame::decodeAtLevel(level3, unlock->cipher, DiFluidFrame::OTA_KEY_LEVEL, &whyNot));
    }

    // Vector computed outside Decenza (shell, 2026-11-29):
    //   B=00112233445566778899aabbccddeeff0123456789abcdef0123456789abcdef R=abcdefghijklmnop
    //   IV=$(printf %s "$R" | shasum -a 256 | cut -c1-32)
    //   printf %s 000102030405060708090a0b0c0d0e0f | openssl enc -aes-128-cbc -nopad -K ${B:0:32} -iv $IV
    void deriveLevel2_matchesAnIndependentComputation() {
        QString whyNot;
        const auto unlock = DiFluidFrame::deriveLevel2(
            QStringLiteral("00112233445566778899aabbccddeeff0123456789abcdef0123456789abcdef"),
            QStringLiteral("abcdefghijklmnop"), DiFluidFrame::Padding::Zeros, &whyNot);
        QVERIFY2(unlock, qPrintable(whyNot));
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(unlock->cipher.key.data()), 16).toHex(),
                 QByteArray("00112233445566778899aabbccddeeff"));
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(unlock->cipher.iv.data()), 16).toHex(),
                 QByteArray("f39dac6cbaba535e2c207cd0cd8f1549"));
        QCOMPARE(unlock->proof.toHex(), kKeyProofHex);

        QVERIFY(!DiFluidFrame::deriveLevel2(QStringLiteral("abc"), QStringLiteral("r"),
                                            DiFluidFrame::Padding::Zeros, &whyNot));
        QVERIFY2(whyNot.contains(QStringLiteral("3 characters")), qPrintable(whyNot));
    }

    void otaWifiConnectPayload_fillsTheThreeSlots() {
        const auto p = DiFluidFrame::otaWifiConnectPayload(QStringLiteral("Café"), QStringLiteral("pw"),
                                                           QStringLiteral("https://h/fw.bin"));
        QVERIFY(p);
        QCOMPARE(p->size(), 352);
        QCOMPARE(p->left(5), QStringLiteral("Café").toUtf8());
        QCOMPARE(quint8(p->at(5)), quint8(0));
        QCOMPARE(p->mid(32, 3), QByteArray("pw\0", 3));
        QCOMPARE(p->mid(96, 15), QByteArray("http://h/fw.bin"));
        QCOMPARE(quint8(p->at(96 + 15)), quint8(0));

        QVERIFY(!DiFluidFrame::otaWifiConnectPayload(QString(33, QLatin1Char('s')), {}, {}));
    }

    void parseSnAndMac_readsSerialAndMac() {
        const QByteArray payload = kSnAndMacReply;
        const auto id = DiFluidFrame::parseSnAndMac(payload);
        QVERIFY(id);
        QCOMPARE(id->serial, QStringLiteral("L21016C11A05018"));
        QCOMPARE(id->mac, QStringLiteral("A0F26273D0D4"));
        QVERIFY(!DiFluidFrame::parseSnAndMac(payload.chopped(1)));
    }

    void classifyOtaWifiState_data() {
        QTest::addColumn<int>("value");
        QTest::addColumn<int>("state");
        using S = DiFluidFrame::OtaWifiState;
        QTest::newRow("1 connecting") << 1 << int(S::Connecting);
        QTest::newRow("2 connecting") << 2 << int(S::Connecting);
        QTest::newRow("6 begun") << 6 << int(S::Begun);
        QTest::newRow("3 wifi failed") << 3 << int(S::WifiFailed);
        QTest::newRow("9 no internet") << 9 << int(S::NetworkFailed);
        QTest::newRow("0 no internet") << 0 << int(S::NetworkFailed);
    }

    void classifyOtaWifiState() {
        QFETCH(int, value);
        QFETCH(int, state);
        QCOMPARE(int(DiFluidFrame::classifyOtaWifiState(quint8(value))), state);
    }


    // === WiFi firmware update: driver hook and session ===

    void updateLink_isReadyOnlyOnTheEncryptedChannel() {
        DiFluidRS rs(new MockScaleBleTransport);
        DiFluidUpdateLink* link = rs.difluidUpdateLink();
        QVERIFY(!link->isReady());
        bringToReady(rs);
        QVERIFY(link->isReady());
        QCOMPARE(link->deviceModel(), QStringLiteral("ZG301-C"));
        QCOMPARE(link->firmwareVersion(), QStringLiteral("V003-018"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no level-2 key"));
        QVERIFY2(!link->send(DiFluidFrame::OTA_WIFI_ASK_STATE, {}, DiFluidFrame::OTA_KEY_LEVEL),
                 "a level-2 write needs the session key");
        rs.disconnectFromDevice();
        QVERIFY(!link->isReady());

        // An R2 on DF DF only: connected, but its link never becomes ready.
        auto* transport = new MockScaleBleTransport;
        DiFluidR2 r2(transport);
        r2.m_characteristicsReady = true;
        r2.m_initTimer.start(0);
        QTRY_VERIFY(r2.isConnected());
        QVERIFY(!r2.difluidUpdateLink()->isReady());
    }

    void updateSession_runsToBegunWithoutLoggingSecrets() {
        MessageCapture log;
        UpdateRig rig;
        bringUpdateRigToAvailable(rig);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(rig.controller.availableVersion(), QStringLiteral("V003-019"));
        QCOMPARE(rig.controller.releaseNotes(), QStringLiteral("Fix A\nFix B"));
        QCOMPARE(QJsonDocument::fromJson(rig.nam.requestBodies.first()).object(),
                 (QJsonObject{{QStringLiteral("deviceModel"), QStringLiteral("ZG301-C")},
                              {QStringLiteral("deviceVersion"), QStringLiteral("V003-018")}}));

        unlockSession(rig);
        if (QTest::currentTestFailed()) return;
        const auto connect = lastWrite(rig);
        QCOMPARE(connect->keyLevel, DiFluidFrame::OTA_KEY_LEVEL);
        QCOMPARE(connect->payload.left(7), QByteArray("CafeNet"));
        QCOMPARE(connect->payload.mid(32, kPassword.size()), kPassword.toUtf8());
        QCOMPARE(connect->payload.mid(96, 25), QByteArray("http://fw.example/rs.bin\0", 25));

        const QJsonObject keyRequest = QJsonDocument::fromJson(rig.nam.requestBodies.last()).object();
        QCOMPARE(keyRequest.value(QStringLiteral("mac")).toString(), QStringLiteral("A0F26273D0D4"));
        QCOMPARE(keyRequest.value(QStringLiteral("sn")).toString(), QStringLiteral("L21016C11A05018"));
        QCOMPARE(keyRequest.value(QStringLiteral("cipher")).toString(),
                 QString::fromLatin1(kChallengeAnswer.toLatin1().toHex()));
        for (const QByteArray& body : std::as_const(rig.nam.requestBodies))
            QVERIFY(!body.contains(kPassword.toUtf8()));

        reply(rig, DiFluidFrame::OTA_WIFI_WITH_CONNECT, connect->payload, true);  // the device's echo
        rig.controller.onPollTick();
        QVERIFY(lastWrite(rig)->is(DiFluidFrame::OTA_WIFI_ASK_STATE));
        QCOMPARE(lastWrite(rig)->keyLevel, DiFluidFrame::OTA_KEY_LEVEL);
        reply(rig, DiFluidFrame::OTA_WIFI_ASK_STATE, QByteArray(1, '\2'), true);
        QCOMPARE(rig.controller.stateName(), QStringLiteral("connecting"));
        reply(rig, DiFluidFrame::OTA_WIFI_ASK_STATE, QByteArray(1, '\6'), true);
        QCOMPARE(rig.controller.stateName(), QStringLiteral("begun"));
        QVERIFY(rig.controller.updateAvailable());  // begun is not installed

        QCOMPARE(rig.nam.requests.first().rawHeader("authorization"), "bearer " + kAccessToken.toUtf8());
        for (const QString& secret : {kPassword, kBleKey, kBleKey.left(32), kRandom, kChallengeAnswer, kAccessToken})
            QVERIFY2(!log.count(secret), qPrintable(secret));
        for (const QByteArray& hex : {kPassword.toUtf8().toHex(), kPassword.toUtf8().toHex(' ')})
            QVERIFY2(!log.count(QString::fromLatin1(hex)), hex.constData());
        QVERIFY(log.count(QString::fromLatin1(DiFluidCloudClient::BLE_KEY_PATH)));
    }

    void updateSession_reportsWhyItDidNotStart_data() {
        QTest::addColumn<int>("stateValue");
        QTest::addColumn<QString>("failure");
        QTest::newRow("wrong password") << 3 << QStringLiteral("wrongPassword");
        QTest::newRow("no internet") << 9 << QStringLiteral("noInternet");
    }

    void updateSession_reportsWhyItDidNotStart() {
        QFETCH(int, stateValue);
        QFETCH(QString, failure);
        UpdateRig rig;
        bringUpdateRigToAvailable(rig);
        if (QTest::currentTestFailed()) return;
        unlockSession(rig);
        if (QTest::currentTestFailed()) return;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(" + failure + "\\)"));
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(rig.controller.stateName(), QStringLiteral("connecting"));
            reply(rig, DiFluidFrame::OTA_WIFI_ASK_STATE, QByteArray(1, char(stateValue)), true);
        }
        QCOMPARE(rig.controller.stateName(), QStringLiteral("failed"));
        QCOMPARE(rig.controller.failureName(), failure);
        QCOMPARE(rig.controller.startRefusal(QStringLiteral("CafeNet"), {}), QString());  // can try again
    }

    void updateSession_stopsBeforeTheDeviceWhenTheCloudRefuses() {
        UpdateRig rig;
        bringUpdateRigToAvailable(rig);
        if (QTest::currentTestFailed()) return;
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Unauthorized"))});
        MessageCapture log;
        rig.controller.startUpdate(QStringLiteral("CafeNet"), kPassword);
        // A challenge answer left over from an earlier attempt: not taken as the serial
        // reply, and its bytes not logged.
        reply(rig, DiFluidFrame::CHALLENGE_ANSWER_REPLY, kChallengeAnswer.toLatin1());
        QCOMPARE(rig.controller.stateName(), QStringLiteral("unlocking"));
        QVERIFY(!log.count(QString::fromLatin1(kChallengeAnswer.toLatin1().toHex(' '))));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("random: HTTP 200|result code 401"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(serverRefused\\)"));
        reply(rig, DiFluidFrame::SN_AND_MAC_REPLY,
              kSnAndMacReply);
        QTRY_COMPARE(rig.controller.failureName(), QStringLiteral("serverRefused"));
        QCOMPARE(rig.controller.serverMessage(), QStringLiteral("Unauthorized"));
        QVERIFY(lastWrite(rig)->is(DiFluidFrame::GET_SN_AND_MAC));  // nothing after it
        QVERIFY(rig.controller.signInRequired());
        QVERIFY(!AppSettings().contains(QStringLiteral("difluid/accessToken")));
    }

    void updateSession_endsWhenTheDeviceGoesQuietOrAway() {
        {
            UpdateRig rig;
            bringUpdateRigToAvailable(rig);
            if (QTest::currentTestFailed()) return;
            rig.controller.m_replyTimer.setInterval(10);
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(noAnswer\\).*no reply within"));
            rig.controller.startUpdate(QStringLiteral("CafeNet"), kPassword);
            QTRY_COMPARE(rig.controller.failureName(), QStringLiteral("noAnswer"));
        }
        {
            UpdateRig rig;
            bringUpdateRigToAvailable(rig);
            if (QTest::currentTestFailed()) return;
            unlockSession(rig);
            if (QTest::currentTestFailed()) return;
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(deviceLost\\)"));
            rig.rs.disconnectFromDevice();
            QCOMPARE(rig.controller.failureName(), QStringLiteral("deviceLost"));
            QCOMPARE(rig.controller.stateName(), QStringLiteral("failed"));
        }
        {
            UpdateRig rig;
            bringUpdateRigToAvailable(rig);
            unlockSession(rig);
            if (QTest::currentTestFailed()) return;
            for (int i = 0; i < 5; ++i) rig.controller.onPollTick();
            QCOMPARE(rig.controller.stateName(), QStringLiteral("connecting"));
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(noAnswer\\).*no reply to 5 state queries"));
            rig.controller.onPollTick();
            QCOMPARE(rig.controller.failureName(), QStringLiteral("noAnswer"));
        }
        {
            UpdateRig rig;
            bringUpdateRigToAvailable(rig);
            if (QTest::currentTestFailed()) return;
            rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("random"), kRandom}})});
            rig.controller.startUpdate(QStringLiteral("CafeNet"), kPassword);
            QVERIFY(lastWrite(rig)->is(DiFluidFrame::GET_SN_AND_MAC));
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("did not start \\(deviceLost\\)"));
            rig.rs.disconnectFromDevice();
            QCOMPARE(rig.controller.failureName(), QStringLiteral("deviceLost"));
            const qsizetype writes = rig.transport->m_writes.size();
            const qsizetype requests = rig.nam.requests.size();
            reply(rig, DiFluidFrame::SN_AND_MAC_REPLY, kSnAndMacReply);
            QTest::qWait(0);
            QCOMPARE(rig.transport->m_writes.size(), writes);
            QCOMPARE(rig.nam.requests.size(), requests);
        }
    }

    void updateAvailability_followsTheCloudAndTheLink() {
        UpdateRig rig;
        rig.controller.setToken(kAccessToken);
        rig.nam.responses.append({versionReply(false)});
        rig.proxy.setTarget(&rig.rs);
        rig.controller.setRefractometer(&rig.proxy);
        QVERIFY2(rig.nam.requests.isEmpty(), "no cloud contact before the link is ready");

        bringToReady(rig.rs);
        QTRY_COMPARE(rig.nam.requests.size(), 1);
        QTRY_VERIFY(rig.controller.upToDate());
        QVERIFY(!rig.controller.updateAvailable());

        rig.nam.responses.append({versionReply(true)});
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.updateAvailable());

        // An offer with no firmware link ends the check as failed rather than leaving it running.
        QSignalSpy changed(&rig.controller, &DiFluidFirmwareUpdateController::changed);
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("isNeedUpdate"), true},
                                                         {QStringLiteral("deviceVersion"), QStringLiteral("V003-019")}})});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no firmware link"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.checkFailed());
        QVERIFY(!rig.controller.checking());
        QCOMPARE(changed.size(), 2);  // started, then ended

        // A failed refresh keeps the last result for the same device and version.
        rig.nam.responses.append({QByteArray(), QNetworkReply::HostNotFoundError});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 0.*failed"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.checkFailed());
        QVERIFY(!rig.controller.checking());
        QVERIFY(rig.controller.updateAvailable());

        QCOMPARE(rig.controller.startRefusal(QString(), {}), QStringLiteral("noNetworkName"));
        QCOMPARE(rig.controller.startRefusal(QString(33, QLatin1Char('s')), {}), QStringLiteral("tooLong"));

        rig.rs.disconnectFromDevice();
        QVERIFY(!rig.controller.updateAvailable());
        QCOMPARE(rig.controller.startRefusal(QStringLiteral("CafeNet"), {}), QStringLiteral("unavailable"));

#ifndef QT_NO_DEBUG
        qputenv("DECENZA_DIFLUID_REPORT_VERSION", "V001-000");
        const auto unsetVersion = qScopeGuard([] { qunsetenv("DECENZA_DIFLUID_REPORT_VERSION"); });
        rig.nam.responses.append({versionReply(true)});
        bringToReady(rig.rs);
        QTRY_COMPARE(rig.nam.requests.size(), 5);
        QCOMPARE(QJsonDocument::fromJson(rig.nam.requestBodies.last()).object()
                     .value(QStringLiteral("deviceVersion")).toString(), QStringLiteral("V001-000"));
#endif
    }


    void difluidSignIn_isOnceAndKeepsOnlyTheToken() {
        MessageCapture log;
        UpdateRig rig;
        bringToReady(rig.rs);
        rig.proxy.setTarget(&rig.rs);
        rig.controller.setRefractometer(&rig.proxy);
        QVERIFY(rig.controller.signInRequired());
        QVERIFY2(rig.nam.requests.isEmpty(), "no update check without a sign-in");

        // A refused sign-in shows DiFluid's message and keeps nothing.
        rig.nam.responses.append({cloudReply(QJsonValue(), 500, QStringLiteral("Incorrect password"))});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("user/login: HTTP 200, code 500"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("DiFluid sign-in failed: result code 500"));
        rig.controller.signIn(QStringLiteral("jeff@example.com"), kPassword, false);
        QTRY_VERIFY(!rig.controller.signingIn());
        QCOMPARE(rig.controller.signInError(), QStringLiteral("Incorrect password"));
        QVERIFY(rig.controller.signInRequired());

        // A JWT whose claims say it lasts 30 days from its issue time.
        const qint64 iat = QDateTime::currentSecsSinceEpoch();
        const QByteArray claims = QJsonDocument(QJsonObject{{QStringLiteral("iat"), double(iat)},
                                                            {QStringLiteral("exp"), double(iat + 30 * 86400)}})
                                      .toJson(QJsonDocument::Compact)
                                      .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const QString jwt = QStringLiteral("eyJhbGciOiJIUzI1NiJ9.") + QString::fromLatin1(claims) + QStringLiteral(".c2ln");
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({versionReply(true)});
        rig.controller.signIn(QStringLiteral("jeff@example.com"), kPassword, false);
        QTRY_VERIFY(rig.controller.updateAvailable());
        QVERIFY(!rig.controller.signInRequired());
        const QJsonObject login = QJsonDocument::fromJson(rig.nam.requestBodies.at(1)).object();
        QCOMPARE(login.value(QStringLiteral("analyticsAppId")).toString(), QStringLiteral("coffeeos"));
        QCOMPARE(login.value(QStringLiteral("deviceId")), login.value(QStringLiteral("installedId")));
        QVERIFY(rig.nam.requests.at(1).rawHeader("authorization").isEmpty());
        QCOMPARE(rig.nam.requests.at(2).rawHeader("authorization"), "bearer " + jwt.toUtf8());
        QCOMPARE(AppSettings().value(QStringLiteral("difluid/accessToken")).toString(), jwt);
        QVERIFY(log.count(QStringLiteral("a lifetime of 720 hours")));

        // A later 401 drops the token and asks for the sign-in again.
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in to experience the full functionality"))});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.signInRequired());
        QVERIFY(!rig.controller.updateAvailable());
        QVERIFY(!AppSettings().contains(QStringLiteral("difluid/accessToken")));
        QVERIFY(log.count(QStringLiteral("0 hours after it was made")));
        QVERIFY(!AppSettings().contains(QStringLiteral("difluid/password")));

        // Remembered: a later 401 signs in again without asking, and the check goes on.
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({versionReply(false)});
        rig.controller.signIn(QStringLiteral("jeff@example.com"), kPassword, true);
        QTRY_VERIFY(rig.controller.upToDate());
        QVERIFY(rig.controller.remembersSignIn());
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in"))});
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({versionReply(true)});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.updateAvailable());
        QVERIFY(!rig.controller.signInRequired());

        // A remembered sign-in DiFluid refuses (a changed password) is forgotten.
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in"))});
        rig.nam.responses.append({cloudReply(QJsonValue(), 500, QStringLiteral("Incorrect password"))});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("user/login: HTTP 200, code 500"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("DiFluid sign-in failed"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.signInRequired());
        QVERIFY(!rig.controller.remembersSignIn());

        // A renewed token DiFluid refuses at once ends at the sign-in step, not in a loop.
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({versionReply(false)});
        rig.controller.signIn(QStringLiteral("jeff@example.com"), kPassword, true);
        QTRY_VERIFY(rig.controller.upToDate());
        qsizetype sent = rig.nam.requests.size();
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in"))});
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in"))});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("refused the token a renewal had just issued"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.signInRequired());
        QCOMPARE(rig.nam.requests.size(), sent + 3);
        QVERIFY(rig.nam.responses.isEmpty());

        // A renewal that cannot reach DiFluid keeps the remembered sign-in for next time.
        rig.nam.responses.append({cloudReply(QJsonObject{{QStringLiteral("accessToken"), jwt}})});
        rig.nam.responses.append({versionReply(false)});
        rig.controller.signIn(QStringLiteral("jeff@example.com"), kPassword, true);
        QTRY_VERIFY(rig.controller.upToDate());
        rig.nam.responses.append({cloudReply(QJsonValue(), 401, QStringLiteral("Log in"))});
        rig.nam.responses.append({QByteArray(), QNetworkReply::HostNotFoundError});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("tool/version: HTTP 200, code 401"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("user/login: HTTP 0"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("DiFluid sign-in failed"));
        rig.controller.checkForUpdates();
        QTRY_VERIFY(rig.controller.signInRequired());
        QVERIFY(rig.controller.remembersSignIn());

        for (const QString& secret : {kPassword, jwt, QString::fromLatin1(claims)})
            QVERIFY2(!log.count(secret), qPrintable(secret));
        for (const QByteArray& body : std::as_const(rig.nam.requestBodies))
            QVERIFY(body.contains(kPassword.toUtf8()) == body.contains("\"email\""));
    }

    // === Name matching (every DiFluid model, one classifier) ===

    void modelForName_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("model");
        const auto row = [](const char* tag, const char* name, RefractometerModel m) {
            QTest::newRow(tag) << QString::fromLatin1(name) << int(m);
        };
        row("RS", "DiFluid RS 301324", RefractometerModel::RS);
        row("R1", "DFT_TDJ_301033", RefractometerModel::R1);
        row("R1 lower case", "dft_tdj_001", RefractometerModel::R1);
        row("R2 Extract", "R2 Extract", RefractometerModel::R2);
        row("R2Extract", "R2Extract", RefractometerModel::R2);
        row("DiFluid R2", "DiFluid R2", RefractometerModel::R2);
        row("upper case R2", "DIFLUID R2 EXTRACT", RefractometerModel::R2);
        row("Microbalance", "DiFluid", RefractometerModel::None);
        row("Microbalance long", "DiFluid Microbalance", RefractometerModel::None);
        row("other scale", "Acaia Lunar", RefractometerModel::None);
        row("empty", "", RefractometerModel::None);
    }

    void modelForName() {
        QFETCH(QString, name);
        QFETCH(int, model);
        QCOMPARE(int(refractometerModelForName(name)), model);
    }

    // The RS advertises "difluid", so without its exclusion it is offered as a scale.
    void scaleFactory_leavesRSToTheRefractometerPath_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("isScale");
        QTest::newRow("RS") << "DiFluid RS 301324" << false;
        QTest::newRow("R2") << "DiFluid R2 Extract" << false;
        QTest::newRow("Microbalance") << "DiFluid" << true;
        QTest::newRow("Microbalance, no brand") << "Microbalance" << true;
    }

    void scaleFactory_leavesRSToTheRefractometerPath() {
        QFETCH(QString, name);
        QFETCH(bool, isScale);
        QCOMPARE(ScaleFactory::isDifluidScale(name.toLower()), isScale);
    }

    // === Driver ===

    // A reply split across notifications must assemble into the same frame.
    void driver_readyOnlyAfterVerifiedDeviceInfo_data() {
        QTest::addColumn<int>("chunk");
        QTest::newRow("one notification") << 0;
        QTest::newRow("20-byte notifications") << 20;
    }

    void driver_readyOnlyAfterVerifiedDeviceInfo() {
        QFETCH(int, chunk);
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        QSignalSpy connected(&rs, &RefractometerDevice::connectedChanged);
        bringToAwaitingIdentity(rs);

        QCOMPARE(transport->m_writes.size(), 1);
        const auto query = DiFluidFrame::decode(transport->m_writes.first(), DiFluidFrame::RS_CIPHER);
        QVERIFY(query);
        QVERIFY(query->is(DiFluidFrame::DEVICE_PROPS));
        QVERIFY(!rs.isConnected());

        const auto ch = Refractometer::DiFluidRS::CHARACTERISTIC;
        if (chunk == 0) {
            rs.onCharacteristicChanged(ch, kPropsReply);
        } else {
            for (qsizetype i = 0; i < kPropsReply.size(); i += chunk)
                rs.onCharacteristicChanged(ch, kPropsReply.mid(i, chunk));
        }
        QVERIFY(rs.isConnected());
        QCOMPARE(connected.size(), 1);

        // Ready queries the battery and sets the shortest auto-off (1 = 3 minutes).
        QCOMPARE(transport->m_writes.size(), 3);
        const auto battery = DiFluidFrame::decode(transport->m_writes.at(1), DiFluidFrame::RS_CIPHER);
        QVERIFY(battery);
        QVERIFY(battery->is(DiFluidFrame::BATTERY_STATUS));
        const auto powerOff = DiFluidFrame::decode(transport->m_writes.at(2), DiFluidFrame::RS_CIPHER);
        QVERIFY(powerOff);
        QVERIFY(powerOff->is(DiFluidFrame::POWEROFF_TIME));
        QCOMPARE(powerOff->payload, QByteArray(1, '\x01'));

        // The battery reply a live RS sent: 93 %, 4069 mV, not charging.
        QSignalSpy batterySpy(&rs, &RefractometerDevice::batteryChanged);
        rs.onCharacteristicChanged(ch, rsDeviceFrame(DiFluidFrame::BATTERY_STATUS,
                                                   QByteArray::fromHex("5de50f000000")));
        QCOMPARE(batterySpy.size(), 1);
        QCOMPARE(rs.batteryLevel(), 93);
        QVERIFY(!rs.batteryCharging());
        rs.onCharacteristicChanged(ch, rsDeviceFrame(DiFluidFrame::BATTERY_STATUS,
                                                     QByteArray::fromHex("5de50f000001")));
        QVERIFY(rs.batteryCharging());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Battery reply unreadable"));
        rs.onCharacteristicChanged(ch, rsDeviceFrame(DiFluidFrame::BATTERY_STATUS,
                                                     QByteArray::fromHex("65e50f000000")));  // 101 %
        QCOMPARE(rs.batteryLevel(), 93);
    }

    void driver_unverifiableReplyFailsConnect() {
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        QSignalSpy errors(&rs, &RefractometerDevice::connectFailed);
        QSignalSpy tds(&rs, &RefractometerDevice::tdsChanged);
        rs.m_identityTimer.setInterval(1);
        bringToAwaitingIdentity(rs);

        QByteArray damaged = kPropsReply;
        damaged[10] = char(damaged[10] ^ 0x01);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("FF01: dropping frame \\(frame checksum"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Connect failed: no device-info reply"));
        rs.onCharacteristicChanged(Refractometer::DiFluidRS::CHARACTERISTIC, damaged);

        QTRY_COMPARE(errors.size(), 1);
        QVERIFY(!rs.isConnected());
        QCOMPARE(transport->m_disconnects, 1);
        QCOMPARE(tds.size(), 0);
    }

    // A setup operation failing need not drop the link; the driver ends it so the next
    // scan can retry, without the firmware dialog a bad identity reply gets.
    void driver_transportErrorDuringSetupDisconnects() {
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        QSignalSpy failed(&rs, &RefractometerDevice::connectFailed);
        bringToAwaitingIdentity(rs);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Transport error: write failed"));
        rs.onTransportError(QStringLiteral("write failed"));
        QCOMPARE(transport->m_disconnects, 1);
        QCOMPARE(failed.size(), 0);
        QVERIFY(!rs.m_identityTimer.isActive());
    }

    // After ready too: a rejected write leaves the link up, and a linked RS does not
    // advertise, so only ending the link lets the next scan find it.
    void driver_transportErrorWhenReadyDisconnects() {
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        bringToReady(rs);
        QSignalSpy errors(&rs, &RefractometerDevice::errorOccurred);
        rs.requestMeasurement();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Transport error: Service error"));
        rs.onTransportError(QStringLiteral("Service error: CharacteristicWriteError"));
        QCOMPARE(transport->m_disconnects, 1);
        QVERIFY(!rs.isConnected());
        QCOMPARE(errors.size(), 1);  // the read in flight is reported, not dropped silently
    }

    // The identity deadline runs from the query's write, not from queuing it: behind
    // another device's discovery, a queued query can wait longer than the deadline.
    // A query that never leaves the queue ends setup instead.
    void driver_identityDeadlineStartsAtTheWrite() {
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        rs.onTransportConnected();
        rs.onCharacteristicsDiscoveryFinished(Refractometer::DiFluidRS::SERVICE);
        rs.onNotificationsEnabled(Refractometer::DiFluidRS::CHARACTERISTIC);
        QCOMPARE(transport->m_writes.size(), 1);
        QVERIFY(!rs.m_identityTimer.isActive());
        emit transport->characteristicWritten(Refractometer::DiFluidRS::CHARACTERISTIC);
        QVERIFY(rs.m_identityTimer.isActive());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Setup failed: GATT operation"));
        emit transport->gattOperationFailed(Refractometer::DiFluidRS::CHARACTERISTIC);
        QCOMPARE(transport->m_disconnects, 1);
        QVERIFY(!rs.m_identityTimer.isActive());
    }

    void driver_requestedMeasurement() {
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        bringToReady(rs);
        QSignalSpy tds(&rs, &RefractometerDevice::tdsChanged);
        QSignalSpy temp(&rs, &RefractometerDevice::temperatureChanged);
        QSignalSpy complete(&rs, &RefractometerDevice::measurementComplete);

        rs.requestMeasurement();
        QVERIFY(rs.isMeasuring());
        const auto sent = DiFluidFrame::decode(transport->m_writes.last(), DiFluidFrame::RS_CIPHER);
        QVERIFY(sent);
        QVERIFY(sent->is(DiFluidFrame::MEAS_SINGLE));
        QVERIFY(sent->payload.isEmpty());

        rs.onCharacteristicChanged(Refractometer::DiFluidRS::CHARACTERISTIC,
                                   rsDeviceFrame(DiFluidFrame::MEAS_SINGLE, kCapturedMeasurement));
        QCOMPARE(tds.size(), 1);
        QCOMPARE(tds.first().first().toDouble(), 0.08);
        QCOMPARE(temp.size(), 1);
        QVERIFY(qAbs(temp.first().first().toDouble() - 20.46) < 0.01);
        QCOMPARE(complete.size(), 1);
        QVERIFY(!rs.isMeasuring());
    }

    // The device's own button produces a result nobody asked for; it still counts.
    // A failed or implausible result never becomes a reading.
    // The error flags name the failure; a code with no flag set keeps the generic text.
    void driver_resultHandling_data() {
        QTest::addColumn<int>("errorCode");
        QTest::addColumn<quint32>("errorFlags");
        QTest::addColumn<float>("brix");
        QTest::addColumn<bool>("accepted");
        QTest::addColumn<QString>("warning");
        QTest::addColumn<QString>("error");
        QTest::newRow("unsolicited reading") << 0 << 0u << 10.2f << true << QString() << QString();
        QTest::newRow("code, no flags") << 3 << 0u << 0.0f << false
            << QStringLiteral("Measurement failed") << QStringLiteral("could not take a reading");
        QTest::newRow("no liquid") << 1 << 0x10u << 0.0f << false
            << QStringLiteral("No liquid detected") << QStringLiteral("No liquid detected");
        QTest::newRow("two reasons") << 1 << 0x50u << 0.0f << false << QStringLiteral("Measurement failed")
            << QStringLiteral("No liquid detected; Beyond range");
        QTest::newRow("app's unknown") << 1 << 0xFFFFu << 0.0f << false
            << QStringLiteral("Measurement failed") << QStringLiteral("could not take a reading");
        QTest::newRow("out of range") << 0 << 0u << 60.0f << false
            << QStringLiteral("out of range") << QStringLiteral("out-of-range");
        QTest::newRow("not a number") << 0 << 0u << float(qQNaN()) << false
            << QStringLiteral("out of range") << QStringLiteral("out-of-range");
    }

    void driver_resultHandling() {
        QFETCH(int, errorCode);
        QFETCH(quint32, errorFlags);
        QFETCH(float, brix);
        QFETCH(bool, accepted);
        QFETCH(QString, warning);
        QFETCH(QString, error);
        auto* transport = new MockScaleBleTransport;
        DiFluidRS rs(transport);
        bringToReady(rs);
        QSignalSpy tds(&rs, &RefractometerDevice::tdsChanged);
        QSignalSpy errors(&rs, &RefractometerDevice::errorOccurred);

        if (!warning.isEmpty())
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(warning));
        rs.onCharacteristicChanged(Refractometer::DiFluidRS::CHARACTERISTIC,
                                   rsDeviceFrame(DiFluidFrame::MEAS_SINGLE,
                                               measResultPayload(quint8(errorCode), brix, 24.0f,
                                                                 errorFlags)));
        QCOMPARE(tds.size(), accepted ? 1 : 0);
        QCOMPARE(errors.size(), accepted ? 0 : 1);
        if (!accepted) {
            const QString message = errors.first().first().toString();
            QVERIFY2(message.contains(error), qPrintable(message));
        }
    }

    // A bare 0A checksum ends a frame 0A 0A 0A. Split after the first two, the frame is
    // not finished yet: passing it on would drop the reading and strand the last 0A.
    void assembler_holdsAFrameWhoseBare0aChecksumIsStillToCome() {
        // The level byte only moves the sum in steps of 4, so the payload varies too.
        DiFluidFrame::Message m{DiFluidFrame::ADDR_RESPONSE, 3, 18, kCapturedMeasurement};
        QByteArray wire;
        for (int i = 0; i < 4096 && !wire.endsWith("\x0a\x0a\x0a"); ++i) {
            m.payload[1] = char(i & 0xFF);
            m.payload[2] = char(i >> 8);
            wire = DiFluidFrame::encode(m, DiFluidFrame::RS_CIPHER, quint8(0xFD));
        }
        QVERIFY2(wire.endsWith("\x0a\x0a\x0a"), "no payload gives a bare 0A checksum");

        DiFluidFrame::Assembler assembler;
        QString dropped;
        QVERIFY(assembler.feed(wire.chopped(1), &dropped).isEmpty());
        const QList<QByteArray> frames = assembler.feed(wire.right(1), &dropped);
        QVERIFY2(dropped.isEmpty(), qPrintable(dropped));
        QCOMPARE(frames.size(), 1);
        const auto back = DiFluidFrame::decode(frames.first(), DiFluidFrame::RS_CIPHER);
        QVERIFY(back);
        QCOMPARE(back->payload, m.payload);
    }
};

QTEST_GUILESS_MAIN(tst_DiFluidR2)
#include "tst_difluidr2.moc"
