#include <QtTest>

#include "usb/serialstall.h"

#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
#include "usb/serialtransport.h"
#include "ble/protocol/de1characteristics.h"
#include "ble/protocol/firmwarepackets.h"

class TestSerialPort final : public SerialTransport {
public:
    TestSerialPort() : SerialTransport(QString()) {}
    bool isConnected() const override { return true; }
    qint64 writeRaw(const QByteArray& bytes) override {
        return result < 0 ? -1 : bytes.size() - result;
    }
    int result = 0;
};
#endif

class tst_SerialStall : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    void writeCompletion_data() {
        QTest::addColumn<int>("missingBytes");
        QTest::newRow("accepted") << 0;
        QTest::newRow("short") << 1;
        QTest::newRow("error") << -1;
    }

    void writeCompletion() {
        QFETCH(int, missingBytes);
        TestSerialPort port;
        port.result = missingBytes;
        QSignalSpy done(&port, &DE1Transport::writeComplete);
        QSignalSpy lost(&port, &DE1Transport::writeAbandoned);
        QSignalSpy drained(&port, &DE1Transport::queueDrained);
        const auto uuid = DE1::Characteristic::WRITE_TO_MMR;
        const auto chunk = DE1::Firmware::buildChunk(0, QByteArray(16, 'x'));
        if (missingBytes)
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(R"(\[DE1\]\[Serial\].*USB write incomplete)"));
        port.write(uuid, chunk);
        QCOMPARE(done.size(), missingBytes ? 0 : 1);
        QCOMPARE(lost.size(), missingBytes ? 1 : 0);
        QCOMPARE(drained.size(), 1);
        const auto& args = missingBytes ? lost.first() : done.first();
        QCOMPARE(args.at(0).value<QBluetoothUuid>(), uuid);
        QCOMPARE(args.at(1).toByteArray(), chunk);
    }
#endif

    void warnsOnlyPastTheThreshold_data() {
        QTest::addColumn<qint64>("elapsedMs");
        QTest::addColumn<bool>("expected");

        // Strictly greater than, so a gap exactly equal to the threshold is not yet
        // a stall. Pinned because flipping this to >= is a silent one-character
        // change that makes the detector fire a beat early on every boundary.
        QTest::newRow("well under")     << qint64(0)     << false;
        QTest::newRow("just under")     << qint64(999)   << false;
        QTest::newRow("exactly at")     << qint64(1000)  << false;
        QTest::newRow("just over")      << qint64(1001)  << true;
        QTest::newRow("far over")       << qint64(90000) << true;
    }

    void warnsOnlyPastTheThreshold() {
        QFETCH(qint64, elapsedMs);
        QFETCH(bool, expected);
        SerialStall::Detector d(/*thresholdMs=*/1000);
        d.arm(0);
        QCOMPARE(d.shouldWarn(elapsedMs), expected);
    }

    // The latch. Writes are frequent — DE1Device polls continuously while
    // connected — so an unlatched check would emit a warning per write for as long
    // as the machine stayed silent. That is the flat-repeat pattern the change this
    // belongs to exists to remove, and it would be worst on the one fault the
    // detector was added to report.
    void latchSuppressesRepeats() {
        SerialStall::Detector d(1000);
        d.arm(0);
        QVERIFY(d.shouldWarn(90000));
        QVERIFY(!d.shouldWarn(90000));
        // Still latched on a LATER write too, not just the immediately next one.
        QVERIFY(!d.shouldWarn(200000));
    }

    // Before arm(), there is no port to be stale — the lifecycle case the old
    // free-function test could only fake with a bool, not actually exercise.
    // A never-armed detector must not warn regardless of how large `nowMs` is.
    void neverArmedNeverWarns() {
        SerialStall::Detector d(1000);
        QVERIFY(!d.shouldWarn(90000));
        QVERIFY(!d.shouldWarn(std::numeric_limits<qint64>::max()));
    }

    // disarm() must clear both the arm and any latched warning, so a genuinely
    // NEW stall after a reconnect is not swallowed by the previous connection's
    // latch, and the closed port itself never reads as stale.
    void disarmClearsBothArmAndLatch() {
        SerialStall::Detector d(1000);
        d.arm(0);
        QVERIFY(d.shouldWarn(90000));   // latch a warning
        d.disarm();
        QVERIFY(!d.shouldWarn(90001));  // disarmed: no warning even one tick later
        d.arm(90001);
        QVERIFY(!d.shouldWarn(90500));  // re-armed: fresh clock, well under threshold
        QVERIFY(d.shouldWarn(91002));   // ...and warns again once past it
    }

    // noteInbound() both refreshes the clock (so a write right after resumes the
    // full threshold, not the stale one) and reports whether THIS line is the one
    // that ended a stall — exactly once, matching the "Inbound traffic resumed"
    // line SerialTransport logs only on that transition.
    void noteInboundReportsResumeOnlyOnce() {
        SerialStall::Detector d(1000);
        d.arm(0);
        QVERIFY(d.shouldWarn(90000));       // stalled and warned
        QVERIFY(d.noteInbound(90001));      // this line ends the stall — reported
        QVERIFY(!d.noteInbound(90500));     // the next line is unremarkable
        QVERIFY(!d.shouldWarn(90600));      // clock reset by noteInbound; not stale
    }
};

QTEST_MAIN(tst_SerialStall)
#include "tst_serialstall.moc"
