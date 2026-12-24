#include <QtTest>

#include "ble/de1device.h"
#include "machine/models/bengle/benglemodel.h"
#include "machine/models/bengle/bengleregisters.h"

// Guards the two temperature setpoints in the DE1 ShotSample packet.
//
// The packet carries SetMixTemp (water-in target) and SetHeadTemp (basket
// target) at adjacent offsets, and the two BLE specs disagree on where:
//
//              SetMixTemp   SetHeadTemp
//   19-byte:   bytes 11-12  bytes 13-14
//   17-byte:   bytes 8-9    bytes 10-11
//
// Transposing them is silent — both decode to plausible brew temperatures, and
// the only visible symptom is two swapped lines on a graph. These tests pin
// each field to a distinct value so a swap fails loudly. setTempGoal must stay
// SetHeadTemp: it feeds Visualizer's `temperature.goal`, which Visualizer
// labels "Basket Temperature Goal".
class tst_ShotSampleDecode : public QObject {
    Q_OBJECT

private:
    static void putShort(QByteArray& d, int offset, double celsius) {
        quint16 raw = static_cast<quint16>(qRound(celsius * 256.0));
        d[offset] = static_cast<char>((raw >> 8) & 0xFF);
        d[offset + 1] = static_cast<char>(raw & 0xFF);
    }

    // Captures the sample the device emits for a given raw packet.
    static ShotSample decode(const QByteArray& packet) {
        DE1Device device;
        ShotSample captured;
        bool got = false;
        QObject::connect(&device, &DE1Device::shotSampleReceived,
                         [&](const ShotSample& s) { captured = s; got = true; });
        device.parseShotSample(packet);
        [&] { QVERIFY(got); }();
        return captured;
    }

private slots:
    void init() { QTest::failOnWarning(); }

    void newSpecDecodesBothSetpoints() {
        QByteArray d(19, '\0');
        putShort(d, 6, 91.0);    // MixTemp (measured)
        putShort(d, 11, 94.5);   // SetMixTemp
        putShort(d, 13, 92.0);   // SetHeadTemp

        ShotSample s = decode(d);

        QVERIFY(qAbs(s.setMixTempGoal - 94.5) < 0.01);
        QVERIFY(qAbs(s.setTempGoal - 92.0) < 0.01);
        // Distinct values in, distinct values out — a transposition would still
        // satisfy each check above individually if they happened to match.
        QVERIFY(qAbs(s.setMixTempGoal - s.setTempGoal) > 1.0);
    }

    void oldSpecDecodesBothSetpoints() {
        QByteArray d(17, '\0');
        putShort(d, 4, 91.0);    // MixTemp (measured)
        putShort(d, 8, 94.5);    // SetMixTemp
        putShort(d, 10, 92.0);   // SetHeadTemp

        ShotSample s = decode(d);

        QVERIFY(qAbs(s.setMixTempGoal - 94.5) < 0.01);
        QVERIFY(qAbs(s.setTempGoal - 92.0) < 0.01);
        QVERIFY(qAbs(s.setMixTempGoal - s.setTempGoal) > 1.0);
    }

    // The measured mix temperature sits two bytes before SetMixTemp in the new
    // spec. Reading the goal off the wrong short would silently return it.
    void mixGoalIsNotTheMeasuredMixTemp() {
        QByteArray d(19, '\0');
        putShort(d, 6, 91.0);    // MixTemp (measured)
        putShort(d, 11, 94.5);   // SetMixTemp
        putShort(d, 13, 92.0);   // SetHeadTemp

        ShotSample s = decode(d);

        QVERIFY(qAbs(s.mixTemp - 91.0) < 0.01);
        QVERIFY(qAbs(s.setMixTempGoal - 91.0) > 1.0);
        QVERIFY(!s.weight && !s.weightFlow && !s.milkTemperature);
    }

    // Decaid's golden packet and values
    // (test/unit/models/device/impl/de1/unified_de1/bengle_telemetry_test.dart).
    void bengleSampleDecodes() {
        QByteArray packet = QByteArray::fromHex(
            "12340384028a00fa00af00b42422226024542328024807" "34ee109a01");
        QCOMPARE(packet.size(), qsizetype(28));
        const BengleModel bengle;

        const std::optional<ShotSample> s = bengle.decodeShotSample(packet);
        QVERIFY(s);
        QCOMPARE(s->timer, 46.60);
        QCOMPARE(s->groupPressure, 9.0);
        QCOMPARE(s->setPressureGoal, 6.5);
        QCOMPARE(s->groupFlow, 2.5);
        QCOMPARE(s->setFlowGoal, 1.75);
        QCOMPARE(s->weightFlow.value(), 1.8);
        QCOMPARE(s->mixTemp, 92.5);
        QCOMPARE(s->headTemp, 88.0);
        QCOMPARE(s->setMixTempGoal, 93.0);
        QCOMPARE(s->setTempGoal, 90.0);
        QCOMPARE(s->weight.value(), 36.5);
        QCOMPARE(s->frameNumber, 7);
        QCOMPARE(s->steamTemp, 135.5);
        QCOMPARE(s->milkTemperature.value(), 42.5);

        // -196 sixteenths: the cup lifted after a tare. No probe reads as 0.
        packet.replace(20, 2, QByteArray::fromHex("ff3c"));
        packet.replace(25, 2, QByteArray::fromHex("0000"));
        const std::optional<ShotSample> lifted = bengle.decodeShotSample(packet);
        QCOMPARE(lifted->weight.value(), -12.25);
        QVERIFY(!lifted->milkTemperature);

        QVERIFY(!bengle.decodeShotSample(packet.first(27)));
    }

    // A Bengle also sends the DE1's samples; using both would draw each moment twice.
    void aBengleIsReadFromItsOwnSamplesOnly() {
        DE1Device device;
        device.selectModel(128);
        QList<ShotSample> samples;
        connect(&device, &DE1Device::shotSampleReceived, this,
                [&samples](const ShotSample& s) { samples.append(s); });

        device.onTransportDataReceived(DE1::Characteristic::SHOT_SAMPLE, QByteArray(19, '\0'));
        device.onTransportDataReceived(Bengle::SHOT_SAMPLE, QByteArray(28, '\0'));

        QCOMPARE(samples.size(), qsizetype(1));
        QVERIFY(samples.first().weight);
    }
};

QTEST_MAIN(tst_ShotSampleDecode)
#include "tst_shotsampledecode.moc"
