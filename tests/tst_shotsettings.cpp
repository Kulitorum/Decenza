#include <QtTest>
#include <QSignalSpy>
#include <QRegularExpression>

#include "ble/de1device.h"
#include "ble/protocol/binarycodec.h"
#include "ble/protocol/de1characteristics.h"
#include "controllers/shotsettings.h"
#include "core/settings.h"
#include "machine/models/bengle/bengleregisters.h"
#include "mocks/MockTransport.h"

// Test DE1Device::setShotSettings BLE wire format.
// Expected byte values from de1app binary.tcl return_de1_packed_steam_hotwater_settings.
//
// de1app wire format (9 bytes written to SHOT_SETTINGS characteristic: 7 x U8 + 1 x U16):
//   [0] SteamSettings = 0 (flags, unused)
//   [1] TargetSteamTemp = U8P0(steamTemp)
//   [2] TargetSteamLength = U8P0(steamDuration)
//   [3] TargetHotWaterTemp = U8P0(hotWaterTemp)
//   [4] TargetHotWaterVol = U8P0(hotWaterVolume)
//   [5] TargetHotWaterLength = U8P0(60)  -- de1app: water_time_max
//   [6] TargetEspressoVol = U8P0(200)  -- de1app: espresso_typical_volume = 200
//   [7:8] TargetGroupTemp = U16P8(groupTemp) big-endian

class tst_ShotSettings : public QObject {
    Q_OBJECT

private:
    struct TestFixture {
        MockTransport transport;
        DE1Device device;

        TestFixture() {
            device.setTransport(&transport);
        }

        QByteArray callAndCapture(double steamTemp, int steamDuration,
                                  double hotWaterTemp, int hotWaterVolume,
                                  double groupTemp) {
            transport.clearWrites();
            device.setShotSettings(steamTemp, steamDuration, hotWaterTemp, hotWaterVolume, groupTemp);
            return transport.lastWriteData();
        }

        // Deliver one SHOT_SETTINGS read-back, as the DE1 answering a write.
        void report(double steamTemp, int steamDuration,
                    double hotWaterTemp, int hotWaterVolume, double groupTemp) {
            QByteArray payload(9, 0);
            payload[1] = char(BinaryCodec::encodeU8P0(steamTemp));
            payload[2] = char(BinaryCodec::encodeU8P0(steamDuration));
            payload[3] = char(BinaryCodec::encodeU8P0(hotWaterTemp));
            payload[4] = char(BinaryCodec::encodeU8P0(hotWaterVolume));
            payload[5] = char(60);
            payload[6] = char(200);
            const uint16_t groupRaw = BinaryCodec::encodeU16P8(groupTemp);
            payload[7] = char((groupRaw >> 8) & 0xFF);
            payload[8] = char(groupRaw & 0xFF);
            emit transport.dataReceived(DE1::Characteristic::SHOT_SETTINGS, payload);
        }
    };

private slots:
    void init() { QTest::failOnWarning(); }

    // ===== Who ends the steam: the milk temperature or the pitcher's time =====

    void milkTemperatureEndsTheSteamOnlyWithAProbe() {
        using Targets = QList<quint32>;
        TestFixture f;
        Settings settings;
        SettingsBrew& brew = *settings.brew();
        brew.setSteamTimeout(30);
        brew.setMilkTargetC(60.0);
        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);

        // On connection and on both signals, as MainController sends them.
        const auto send = [&] {
            if (f.device.isConnected())
                sendShotSettings(f.device, brew, 160, 93.0, QStringLiteral("test"));
        };
        connect(&f.device, &DE1Device::milkProbeChanged, &f.device, send);
        connect(&brew, &SettingsBrew::milkTargetCChanged, &f.device, send);
        // Decaid's golden packet, whose milk temperature is 42.5 C.
        const auto sample = [&](bool probe) {
            QByteArray packet = QByteArray::fromHex(
                "12340384028a00fa00af00b4242222602454232802480734ee109a01");
            if (!probe) packet.replace(25, 2, QByteArray(2, '\0'));
            emit f.transport.dataReceived(Bengle::SHOT_SAMPLE, packet);
        };
        const auto targets = [&] {
            Targets values;
            for (const QByteArray& write : f.transport.writesFor(DE1::Characteristic::WRITE_TO_MMR)) {
                if (write.mid(1, 3) == QByteArray::fromHex("8038a8"))
                    values.append(qFromLittleEndian<quint32>(write.constData() + 4));
            }
            f.transport.clearWrites();
            return values;
        };
        const auto seconds = [&] { return f.device.m_commandedSteamDurationSec; };

        send();
        sample(false);
        QCOMPARE(seconds(), 30);
        QCOMPARE(targets(), Targets{0});

        sample(true);
        QCOMPARE(f.device.milkTemperature().value(), 42.5);
        QCOMPARE(seconds(), 120);
        QCOMPARE(targets(), Targets{600});
        // The drift check compares the machine's report with what was sent, not with the pitcher.
        f.report(160, 120, brew.waterTemperature(), brew.effectiveHotWaterVolume(), 93.0);
        QCOMPARE(f.device.expectedSteamDurationSec(), 120);
        QCOMPARE(brew.steamTimeout(), 30);

        brew.setMilkTargetC(65.5);
        QCOMPARE(targets(), Targets{655});
        brew.setMilkTargetC(0.0);
        QCOMPARE(seconds(), 30);
        QCOMPARE(targets(), Targets{0});
        brew.setMilkTargetC(60.0);
        QCOMPARE(seconds(), 120);
        QCOMPARE(targets(), Targets{600});

        sample(false);
        QCOMPARE(seconds(), 30);
        QCOMPARE(targets(), Targets{0});

        sample(true);
        f.transport.setConnectedSim(false);
        QVERIFY(!f.device.milkTemperature());
    }

    // ===== Wire format length =====

    void shotSettingsLength() {
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        // Decenza writes 9 bytes (includes header byte)
        QCOMPARE(data.size(), 9);
    }

    // ===== Individual field encoding =====

    void shotSettingsHeaderByte() {
        // de1app: SteamSettings = 0 & 0x80 & 0x40 = 0
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[0]), uint8_t(0));
    }

    void shotSettingsSteamTemp() {
        // de1app: TargetSteamTemp = U8P0(steam_temperature)
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[1]), BinaryCodec::encodeU8P0(160));
        QCOMPARE(uint8_t(data[1]), uint8_t(160));
    }

    void shotSettingsSteamDuration() {
        // de1app: TargetSteamLength = U8P0(steam_timeout)
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[2]), BinaryCodec::encodeU8P0(120));
        QCOMPARE(uint8_t(data[2]), uint8_t(120));
    }

    void shotSettingsHotWaterTemp() {
        // de1app: TargetHotWaterTemp = U8P0(water_temperature)
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[3]), BinaryCodec::encodeU8P0(80));
        QCOMPARE(uint8_t(data[3]), uint8_t(80));
    }

    void shotSettingsHotWaterVolume() {
        // de1app: TargetHotWaterVol = U8P0(water_volume) when no scale
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[4]), BinaryCodec::encodeU8P0(200));
        QCOMPARE(uint8_t(data[4]), uint8_t(200));
    }

    void shotSettingsHotWaterLength() {
        // de1app: TargetHotWaterLength = U8P0(water_time_max), default 60
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[5]), uint8_t(60));
    }

    void shotSettingsTargetEspressoVol() {
        // de1app: TargetEspressoVol = U8P0(espresso_typical_volume) = 200
        // Bug #555: was hardcoded to 36 instead of 200
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        QCOMPARE(uint8_t(data[6]), uint8_t(200));  // 0xC8
    }

    void shotSettingsGroupTemp() {
        // de1app: TargetGroupTemp = U16P8(espresso_temperature), big-endian
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);
        uint16_t expected = BinaryCodec::encodeU16P8(93.0);  // 93*256 = 23808 = 0x5D00
        QCOMPARE(uint8_t(data[7]), uint8_t((expected >> 8) & 0xFF));  // 0x5D
        QCOMPARE(uint8_t(data[8]), uint8_t(expected & 0xFF));          // 0x00
    }

    // ===== Full byte comparison with de1app expected output =====

    void shotSettingsFullByteArray() {
        // de1app return_de1_packed_steam_hotwater_settings with:
        //   steam=160, duration=120, water_temp=80, water_vol=200, group_temp=93.0
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.0);

        QByteArray expected(9, 0);
        expected[0] = 0;                                    // SteamSettings
        expected[1] = char(160);                            // TargetSteamTemp
        expected[2] = char(120);                            // TargetSteamLength
        expected[3] = char(80);                             // TargetHotWaterTemp
        expected[4] = char(200);                            // TargetHotWaterVol
        expected[5] = char(60);                             // TargetHotWaterLength
        expected[6] = char(200);                            // TargetEspressoVol (de1app: 200)
        uint16_t groupTemp = BinaryCodec::encodeU16P8(93.0);
        expected[7] = char((groupTemp >> 8) & 0xFF);        // TargetGroupTemp high
        expected[8] = char(groupTemp & 0xFF);                // TargetGroupTemp low

        QCOMPARE(data, expected);
    }

    // ===== Edge case: different temperature =====

    void shotSettingsGroupTempPrecision() {
        // Verify fractional temperature encodes correctly
        TestFixture f;
        QByteArray data = f.callAndCapture(160, 120, 80, 200, 93.5);
        uint16_t expected = BinaryCodec::encodeU16P8(93.5);  // 93.5*256 = 23936
        QCOMPARE(uint8_t(data[7]), uint8_t((expected >> 8) & 0xFF));
        QCOMPARE(uint8_t(data[8]), uint8_t(expected & 0xFF));
    }

    // ===== Commanded-value tracking (issue #746 drift detection) =====

    void commandedValuesInitiallyUnset() {
        // Before any write, commanded values report -1 so MainController's
        // drift check can ignore pre-commanded indications (DE1's power-on
        // state isn't something we should "fix").
        TestFixture f;
        QCOMPARE(f.device.m_commandedSteamTargetC, -1.0);
        QCOMPARE(f.device.m_commandedSteamDurationSec, -1);
        QCOMPARE(f.device.m_commandedHotWaterTempC, -1.0);
        QCOMPARE(f.device.m_commandedHotWaterVolMl, -1);
        QCOMPARE(f.device.m_commandedGroupTargetC, -1.0);
    }

    void commandedValuesTrackedOnWrite() {
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        QCOMPARE(f.device.m_commandedSteamTargetC, 160.0);
        QCOMPARE(f.device.m_commandedSteamDurationSec, 120);
        QCOMPARE(f.device.m_commandedHotWaterTempC, 80.0);
        QCOMPARE(f.device.m_commandedHotWaterVolMl, 200);
        QCOMPARE(f.device.m_commandedGroupTargetC, 93.0);

        // Subsequent write overwrites — latest command wins.
        f.device.setShotSettings(0, 60, 90, 150, 88.0);
        QCOMPARE(f.device.m_commandedSteamTargetC, 0.0);
        QCOMPARE(f.device.m_commandedSteamDurationSec, 60);
        QCOMPARE(f.device.m_commandedHotWaterTempC, 90.0);
        QCOMPARE(f.device.m_commandedHotWaterVolMl, 150);
        QCOMPARE(f.device.m_commandedGroupTargetC, 88.0);
    }

    // ===== ShotSettings indication parsing (verifies DE1's reported state) =====

    void parseShotSettingsValidPayload() {
        // Construct the 9-byte de1app wire format and feed it to the device
        // as if the DE1 had indicated its current state.
        TestFixture f;
        QSignalSpy spy(&f.device, &DE1Device::shotSettingsReported);

        QByteArray payload(9, 0);
        payload[0] = 0;                                    // SteamSettings flags
        payload[1] = char(145);                            // TargetSteamTemp
        payload[2] = char(120);                            // TargetSteamLength
        payload[3] = char(80);                             // TargetHotWaterTemp
        payload[4] = char(200);                            // TargetHotWaterVol
        payload[5] = char(60);                             // TargetHotWaterLength
        payload[6] = char(200);                            // TargetEspressoVol
        uint16_t groupRaw = BinaryCodec::encodeU16P8(90.25);
        payload[7] = char((groupRaw >> 8) & 0xFF);
        payload[8] = char(groupRaw & 0xFF);

        emit f.transport.dataReceived(DE1::Characteristic::SHOT_SETTINGS, payload);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), 145.0);   // steam temp
        QCOMPARE(spy.at(0).at(1).toInt(), 120);          // steam duration
        QCOMPARE(spy.at(0).at(2).toDouble(), 80.0);      // hot water temp
        QCOMPARE(spy.at(0).at(3).toInt(), 200);           // hot water vol
        QCOMPARE(spy.at(0).at(4).toDouble(), 90.25);     // group temp
        QCOMPARE(f.device.deviceSteamTargetC(), 145.0);
        QCOMPARE(f.device.deviceSteamDurationSec(), 120);
        QCOMPARE(f.device.deviceHotWaterTempC(), 80.0);
        QCOMPARE(f.device.deviceHotWaterVolMl(), 200);
        QCOMPARE(f.device.deviceGroupTargetC(), 90.25);
    }

    void parseShotSettingsShortPayloadIgnored() {
        // A truncated payload (short BLE frame) must not corrupt state or
        // fire a misleading "reported=0" signal. This guards against
        // mis-parsing a stray 8-byte frame.
        TestFixture f;
        QSignalSpy spy(&f.device, &DE1Device::shotSettingsReported);

        // Expected qWarning from parseShotSettings — silence so the test
        // passes cleanly (otherwise QTest flags it as "passed with warning").
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression("\\[DE1\\]\\[Device\\] parseShotSettings: short payload"));

        QByteArray truncated(8, 0);
        emit f.transport.dataReceived(DE1::Characteristic::SHOT_SETTINGS, truncated);

        QCOMPARE(spy.count(), 0);
        QCOMPARE(f.device.deviceSteamTargetC(), -1.0);
        QCOMPARE(f.device.deviceGroupTargetC(), -1.0);
    }

    void parseShotSettingsHeaterOff() {
        // DE1 reporting steam=0 is how "heater off" looks on the wire.
        // Parser must return 0 exactly (not the 74°C physical idle temp),
        // which is how MainController distinguishes "user wants off" from
        // "heater hasn't heated yet".
        TestFixture f;
        QSignalSpy spy(&f.device, &DE1Device::shotSettingsReported);

        QByteArray payload(9, 0);
        // All zeros except a plausible group temp.
        uint16_t groupRaw = BinaryCodec::encodeU16P8(93.0);
        payload[7] = char((groupRaw >> 8) & 0xFF);
        payload[8] = char(groupRaw & 0xFF);

        emit f.transport.dataReceived(DE1::Characteristic::SHOT_SETTINGS, payload);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), 0.0);   // steam temp off
        QCOMPARE(spy.at(0).at(1).toInt(), 0);          // duration
        QCOMPARE(spy.at(0).at(2).toDouble(), 0.0);     // hot water temp
        QCOMPARE(spy.at(0).at(3).toInt(), 0);           // hot water vol
    }

    void disconnectResetsCommanded() {
        // On BLE disconnect, the tracker must clear so a reconnect doesn't
        // compare the DE1's post-reconnect indication against a stale
        // commanded value (which would log a spurious drift).
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        QVERIFY(f.device.m_commandedSteamTargetC > 0);

        f.transport.setConnectedSim(false);

        QCOMPARE(f.device.m_commandedSteamTargetC, -1.0);
        QCOMPARE(f.device.m_commandedSteamDurationSec, -1);
        QCOMPARE(f.device.m_commandedHotWaterTempC, -1.0);
        QCOMPARE(f.device.m_commandedHotWaterVolMl, -1);
        QCOMPARE(f.device.m_commandedGroupTargetC, -1.0);
        QCOMPARE(f.device.deviceSteamTargetC(), -1.0);
        QCOMPARE(f.device.deviceSteamDurationSec(), -1);
        QCOMPARE(f.device.deviceHotWaterTempC(), -1.0);
        QCOMPARE(f.device.deviceHotWaterVolMl(), -1);
        QCOMPARE(f.device.deviceGroupTargetC(), -1.0);
    }

    void disconnectEmitsSentinelSignal() {
        // Q_PROPERTY(deviceSteamTargetC NOTIFY shotSettingsReported) requires
        // an emission whenever the value changes — including the -1 reset on
        // disconnect, otherwise QML bindings would keep showing the previous
        // session's value.
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        QSignalSpy spy(&f.device, &DE1Device::shotSettingsReported);

        f.transport.setConnectedSim(false);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toDouble(), -1.0);   // steam temp
        QCOMPARE(spy.at(0).at(1).toInt(), -1);          // duration
        QCOMPARE(spy.at(0).at(2).toDouble(), -1.0);     // hot water temp
        QCOMPARE(spy.at(0).at(3).toInt(), -1);           // hot water vol
        QCOMPARE(spy.at(0).at(4).toDouble(), -1.0);     // group temp
    }

    // ===== resendLastShotSettings: repeats the last payload exactly =====

    void resendLastShotSettingsRepeatsPayload() {
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        QByteArray originalWrite = f.transport.lastWriteData();

        f.transport.clearWrites();
        f.device.resendLastShotSettings();

        QCOMPARE(f.transport.writes.size(), 1);
        QCOMPARE(f.transport.lastWriteData(), originalWrite);
    }

    void resendLastShotSettingsNoOpBeforeFirstWrite() {
        // Calling resend before any setShotSettings must not write anything.
        TestFixture f;
        f.transport.clearWrites();
        f.device.resendLastShotSettings();
        QCOMPARE(f.transport.writes.size(), 0);
    }

    // ===== Dedup: identical writes are skipped =====

    void duplicateWriteSkipped() {
        // Multiple QML signals (state change, phase change, page open, isSteaming
        // change) all fire startSteamHeating() with the same values. The second
        // identical write should be skipped to avoid wasted BLE traffic.
        TestFixture f;
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[ShotSettings\\] write skipped"));

        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        f.transport.clearWrites();
        f.device.setShotSettings(160, 120, 80, 200, 93.0);  // identical

        QCOMPARE(f.transport.writes.size(), 0);
    }

    void changedWriteFiresAfterDuplicate() {
        // After a duplicate is skipped, a genuinely different write must still
        // fire. Dedup compares against the LAST sent payload, not historical.
        TestFixture f;
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[ShotSettings\\] write skipped"));

        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        f.device.setShotSettings(160, 120, 80, 200, 93.0);  // skipped
        f.transport.clearWrites();
        f.device.setShotSettings(160, 60, 80, 200, 93.0);   // different duration

        QCOMPARE(f.transport.writes.size(), 1);
    }

    void duplicateWriteAfterDisconnectFires() {
        // Disconnect clears m_lastShotSettingsPayload. A subsequent identical
        // write after reconnect must not be deduped against the pre-disconnect
        // value.
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);

        f.transport.setConnectedSim(false);
        f.transport.setConnectedSim(true);

        f.transport.clearWrites();
        f.device.setShotSettings(160, 120, 80, 200, 93.0);  // same values
        QCOMPARE(f.transport.writes.size(), 1);  // fired despite same values
    }

    // ===== Reports are scored against the write they plausibly answer =====
    //
    // The app writes ShotSettings several times in a burst, and the DE1's
    // answers come back one at a time behind them. A report matching a write
    // still awaiting confirmation is an in-flight echo, not drift. See
    // DE1Device::m_pendingShotSettings.

    void burstOfWritesScoresEachReportAgainstItsOwnWrite() {
        TestFixture f;
        f.device.setShotSettings(160, 43, 76, 0, 88.0);   // write 1
        f.device.setShotSettings(0, 43, 76, 0, 88.0);     // write 2
        f.device.setShotSettings(0, 43, 72, 0, 88.0);     // write 3
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(3));
        // Each write queues its own read-back; that is what produces one
        // answer per write on BLE.
        QCOMPARE(f.transport.reads.size(), 3);

        f.report(160, 43, 76, 0, 88.0);                   // answers write 1
        QCOMPARE(f.device.expectedSteamTargetC(), 160.0);
        QCOMPARE(f.device.expectedHotWaterTempC(), 76.0);

        f.report(0, 43, 76, 0, 88.0);                     // answers write 2
        QCOMPARE(f.device.expectedSteamTargetC(), 0.0);
        QCOMPARE(f.device.expectedHotWaterTempC(), 76.0);

        f.report(0, 43, 72, 0, 88.0);                     // answers write 3
        QCOMPARE(f.device.expectedSteamTargetC(), 0.0);
        QCOMPARE(f.device.expectedHotWaterTempC(), 72.0);
        QCOMPARE(f.device.expectedSteamDurationSec(), 43);
        QCOMPARE(f.device.expectedHotWaterVolMl(), 0);
        QCOMPARE(f.device.expectedGroupTargetC(), 88.0);
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(0));
    }

    void dedupedWriteQueuesNothing() {
        // An elided write issues no BLE write and no read, so it must not be
        // recorded as awaiting confirmation.
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        f.device.setShotSettings(160, 120, 80, 200, 93.0);  // identical, elided
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(1));
        QCOMPARE(f.transport.reads.size(), 1);
    }

    void reportMatchingNoPendingWriteIsScoredAgainstTheNewest() {
        // The drift case: the DE1 answers with something we never wrote.
        TestFixture f;
        f.device.setShotSettings(160, 43, 76, 0, 88.0);
        f.device.setShotSettings(160, 43, 72, 0, 88.0);

        f.report(160, 43, 55, 0, 88.0);                   // never written
        QCOMPARE(f.device.expectedHotWaterTempC(), 72.0);  // newest write
        QCOMPARE(f.device.deviceHotWaterTempC(), 55.0);
    }

    void anEchoDropsTheWritesItSuperseded() {
        // Matching write 3 means the answers for 1 and 2 are never coming —
        // holding them would let a later report pass as an echo of a value the
        // machine has long since moved off.
        TestFixture f;
        f.device.setShotSettings(160, 43, 76, 0, 88.0);
        f.device.setShotSettings(0, 43, 76, 0, 88.0);
        f.device.setShotSettings(0, 43, 72, 0, 88.0);

        f.report(0, 43, 72, 0, 88.0);                     // answers write 3
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(0));

        f.report(160, 43, 76, 0, 88.0);                   // write 1's value, stale
        QCOMPARE(f.device.expectedHotWaterTempC(), 72.0);  // scored as drift
    }

    void reportBeforeAnyWriteHasNoExpectation() {
        // The DE1's power-on state, read on connect. -1 tells MainController
        // there is nothing to compare against.
        TestFixture f;
        f.report(160, 120, 80, 200, 93.0);
        QCOMPARE(f.device.expectedSteamTargetC(), -1.0);
        QCOMPARE(f.device.expectedSteamDurationSec(), -1);
        QCOMPARE(f.device.expectedHotWaterTempC(), -1.0);
        QCOMPARE(f.device.expectedHotWaterVolMl(), -1);
        QCOMPARE(f.device.expectedGroupTargetC(), -1.0);
    }

    void resendQueuesItsOwnReadBack() {
        // Without a read of its own the resend has no answer, so the drift
        // ladder cannot advance to its own terminal line.
        TestFixture f;
        f.device.setShotSettings(160, 43, 76, 0, 88.0);
        f.report(160, 43, 76, 0, 88.0);
        f.transport.reads.clear();

        f.device.resendLastShotSettings();

        QCOMPARE(f.transport.reads.size(), 1);
        QCOMPARE(f.transport.reads.first(), DE1::Characteristic::SHOT_SETTINGS);
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(1));
    }

    void unansweredWritesAreBounded() {
        // SerialTransport sends no read at all and a BLE read can be abandoned,
        // so writes can go unanswered indefinitely. Unbounded, they would let a
        // stale value keep passing as an echo.
        TestFixture f;
        for (int i = 0; i < 20; ++i) {
            f.device.setShotSettings(160, 20 + i, 76, 0, 88.0);
        }
        QVERIFY(f.device.m_pendingShotSettings.size() <= qsizetype(8));
        // The newest write survives the trim — it is the one a report is most
        // likely to be answering.
        f.report(160, 39, 76, 0, 88.0);
        QCOMPARE(f.device.expectedSteamDurationSec(), 39);
    }

    void clearCommandQueueDropsUnconfirmedWrites() {
        // clearCommandQueue() discards our queued read-backs, so their answers
        // are never coming. Left behind, the first write after a shot would be
        // scored against one from before it.
        TestFixture f;
        f.device.setShotSettings(160, 43, 76, 0, 88.0);
        f.device.setShotSettings(0, 43, 76, 0, 88.0);
        f.transport.pendingQueueSize = 2;

        f.device.clearCommandQueue();

        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(0));
    }

    void droppedHeaterWriteCanBeRetried_data() {
        QTest::addColumn<bool>("sleep");
        QTest::newRow("shot start") << false;
        QTest::newRow("sleep") << true;
    }

    void droppedHeaterWriteCanBeRetried() {
        QFETCH(bool, sleep);
        TestFixture f;
        const auto payload = f.callAndCapture(160, 43, 76, 0, 88.0);
        QVERIFY(!payload.isEmpty());
        f.transport.pendingQueueSize = 2;
        if (sleep)
            f.device.goToSleep();
        else
            f.device.clearCommandQueue();

        QVERIFY(f.device.shotSettingsNeedRetry());
        QCOMPARE(f.callAndCapture(160, 43, 76, 0, 88.0), payload);
        QVERIFY(!f.device.shotSettingsNeedRetry());
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(1));
    }

    void disconnectClearsUnconfirmedWrites() {
        // Reads for the old connection will never arrive.
        TestFixture f;
        f.device.setShotSettings(160, 120, 80, 200, 93.0);
        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(1));

        f.transport.setConnectedSim(false);

        QCOMPARE(f.device.m_pendingShotSettings.size(), qsizetype(0));
        QCOMPARE(f.device.expectedSteamTargetC(), -1.0);
        QCOMPARE(f.device.expectedSteamDurationSec(), -1);
        QCOMPARE(f.device.expectedHotWaterTempC(), -1.0);
        QCOMPARE(f.device.expectedHotWaterVolMl(), -1);
        QCOMPARE(f.device.expectedGroupTargetC(), -1.0);
    }
};

QTEST_GUILESS_MAIN(tst_ShotSettings)
#include "tst_shotsettings.moc"
