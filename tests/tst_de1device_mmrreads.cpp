#include <QtTest>
#include <QRegularExpression>
#include <QSignalSpy>

#include "ble/de1device.h"
#include "ble/protocol/de1characteristics.h"
#include "core/settings_autowake.h"
#include "core/settings_hardware.h"
#include "machine/features/cupwarmer.h"
#include "machine/features/lights.h"
#include "machine/features/pistonpurge.h"
#include "machine/features/scalecalibration.h"
#include "machine/features/wakeschedule.h"
#include "machine/models/bengle/bengleregisters.h"
#include "machine/models/machinemodel.h"
#include "profile/profile.h"
#include "profile/profileframe.h"
#include "messagecapture.h"
#include "mocks/MockTransport.h"

// Covers the one-shot MMR read reliability work in the harden-de1-ble-reliability
// change: a post-connect informational read (GHC info, machine identity, etc.)
// whose response notification is dropped must be retried, and on exhaustion must
// leave the associated value at its safe default rather than pending forever.
// Also covers the profile-upload settle window that keeps startEspresso() from
// racing the DE1 firmware's post-upload flash write.
// The features of a machine (machine/features/) are here too: each is a set of
// reads and writes that end on a read-back, driven through the same fixture.
//
// The read timeout/retry sweep (checkMMRReadTimeouts) is driven directly with
// deadlines forced into the past instead of waiting out the real 4s timeout, so
// these stay fast unit tests.

class tst_DE1DeviceMMRReads : public QObject {
    Q_OBJECT

private:
    struct TestFixture {
        MockTransport transport;
        DE1Device device;
        TestFixture() { device.setTransport(&transport); }
    };

    static QByteArray ghcResponse(uint8_t status) {
        return MockTransport::registerReply(DE1::MMR::GHC_INFO, status);
    }

    // Force every pending read's deadline into the past and run one sweep,
    // simulating the real 4s timeout elapsing without a response.
    static void expireAndSweep(DE1Device& device) {
        for (auto it = device.m_pendingMMRReads.begin();
             it != device.m_pendingMMRReads.end(); ++it) {
            it.value().deadlineMs = 0;
        }
        device.checkMMRReadTimeouts();
    }

    static qsizetype countReadRequests(const MockTransport& t) {
        qsizetype n = 0;
        for (const auto& w : t.writes)
            if (w.first == DE1::Characteristic::READ_FROM_MMR) ++n;
        return n;
    }

    using Writes = QList<std::pair<uint32_t, uint32_t>>;

    // A connected Bengle that has answered every read of what it holds.
    template <class Feature>
    struct BengleWith : TestFixture {
        Feature feature;
        QMap<uint32_t, uint32_t> holds;
        Writes connectionWrites;

        template <class... Args>
        explicit BengleWith(const QMap<uint32_t, uint32_t>& registers, const Args&... args)
            : feature(&device, args...), holds(registers) {
            transport.emitConnectedSim();
            transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
            connectionWrites = transport.registerWrites();
            answer();
        }
        // The machine takes what was sent, except the refused, then answers the waiting reads.
        // What the app sends or asks on an answer waits for the next call.
        void answer(const QSet<uint32_t>& refused = {}) {
            for (const auto& [address, value] : transport.registerWrites())
                if (holds.contains(address) && !refused.contains(address)) holds[address] = value;
            transport.clearWrites();
            QList<uint32_t> asked;
            for (auto it = holds.cbegin(); it != holds.cend(); ++it)
                if (const auto read = device.m_pendingMMRReads.constFind(it.key());
                    read != device.m_pendingMMRReads.constEnd())
                    asked += QList<uint32_t>(read->outdatedAnswers + 1, it.key());
            for (uint32_t address : asked) transport.answerRegister(address, holds.value(address));
        }
    };

    static QMap<uint32_t, uint32_t> coldCupWarmer() {
        using namespace Bengle::MMR;
        return {{CUP_WARMER_ON, 0}, {CUP_WARMER_TARGET, 0}, {CUP_WARMER_TEMPERATURE, 0},
                {CUP_WARMER_FAULT, 0}, {WARM_AHEAD_ON, 0}, {WARM_AHEAD_MINUTES, 0},
                {WARM_AHEAD_HEATING, 0}};
    }
    static QMap<uint32_t, uint32_t> fourLights() {
        using namespace Bengle::MMR;
        return {{FRONT_LIGHT_AWAKE, 0xFFFFFF}, {REAR_LIGHT_AWAKE, 0xFFC880},
                {FRONT_LIGHT_ASLEEP, 0x101010}, {REAR_LIGHT_ASLEEP, 0x000000}};
    }
    // As after a power cut: the clock and the schedule are gone.
    static QMap<uint32_t, uint32_t> noSchedule() {
        using namespace Bengle::MMR;
        return {{CLOCK, 0}, {SCHEDULE_ON, 0}, {SLEEP_AFTER_IDLE, 60}};
    }

    // One wake a day, Monday first; empty is off.
    static void setWakes(SettingsAutoWake& settings, const QStringList& wakes, int stayAwakeMinutes,
                         int autoSleepMinutes) {
        QVariantList days;
        for (int i = 0; i < 7; ++i) {
            const QTime at = QTime::fromString(wakes.value(i), QStringLiteral("HH:mm"));
            days << QVariantMap{{QStringLiteral("enabled"), at.isValid()},
                                {QStringLiteral("hour"), at.isValid() ? at.hour() : 7},
                                {QStringLiteral("minute"), at.isValid() ? at.minute() : 0}};
        }
        settings.setAutoWakeSchedule(days);
        settings.setAutoWakeStayAwakeEnabled(stayAwakeMinutes > 0);
        settings.setAutoWakeStayAwakeMinutes(stayAwakeMinutes);
        settings.setAutoSleepMinutes(autoSleepMinutes);
    }

    // A Bengle that can calibrate its scale, awake and with nothing done yet.
    struct Calibrating : BengleWith<ScaleCalibration> {
        Calibrating() : BengleWith({{Bengle::MMR::SCALE_CAL_WEIGHT, 2000},
                                    {Bengle::MMR::SCALE_CAL_STATE, 0x000000FF}}) { wake(); }
        void wake() {
            emit transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex("0200"));
        }
        QString start(double grams = 200) {
            return feature.execute(QStringLiteral("start"), {{QStringLiteral("grams"), grams}});
        }
        // The next answer the app is waiting for.
        void report(uint32_t packed) {
            feature.refresh();
            holds[Bengle::MMR::SCALE_CAL_STATE] = packed;
            answer();
        }
        // Up to the machine's first report on the step.
        void begin(uint32_t before, uint32_t after) {
            QCOMPARE(start(), QString());
            if (shown("task") != QLatin1String("zero")) answer();  // the weight
            report(before);
            report(after);
        }
        void measured(uint32_t before, uint32_t after) {
            begin(before, 0x02000FFF);
            report(after);
        }
        QString shown(const char* key) const { return feature.snapshot().value(QLatin1String(key)).toString(); }
    };

    // An idle Bengle that requires a piston purge after transport.
    struct Purging : BengleWith<PistonPurge> {
        explicit Purging(uint32_t status = 0x00000101, uint32_t supports = 0x02)
            : BengleWith({{Bengle::MMR::MACHINE_FEATURES, supports}, {Bengle::MMR::APP_FEATURES, 0},
                          {Bengle::MMR::PURGE_STATUS, status}}) {
            machine("0200");
        }
        void machine(const char* stateAndSubState) {
            emit transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex(stateAndSubState));
        }
        // The next answer the app is waiting for.
        void report(uint32_t status) {
            feature.refresh();
            holds[Bengle::MMR::PURGE_STATUS] = status;
            answer();
        }
        QString execute(const char* operation) { return feature.execute(QLatin1String(operation), {}); }
        QList<QByteArray> requested() const { return transport.writesFor(DE1::Characteristic::REQUESTED_STATE); }
        QVariant shown(const char* key) const { return feature.snapshot().value(QLatin1String(key)); }
    };

private slots:
    void init() { QTest::failOnWarning(); }

    // ===== One-shot read: response clears the pending entry =====

    void ghcResponseClearsPendingAndUpdatesHeadless() {
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));
        QCOMPARE(countReadRequests(f.transport), qsizetype(1));
        QVERIFY(f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));

        // Status 3 = active GHC → app CANNOT start → isHeadless false.
        QTest::ignoreMessage(QtInfoMsg,
            QRegularExpression("GHC status: active"));
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR, ghcResponse(3));

        QCOMPARE(f.device.isHeadless(), false);
        QVERIFY(!f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
    }

    // ===== One-shot read: dropped response is retried =====

    void droppedGhcResponseIsRetried() {
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));
        QCOMPARE(countReadRequests(f.transport), qsizetype(1));

        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[MMR\\] read timeout, retrying"));
        expireAndSweep(f.device);

        // The read request was re-sent, and the entry is still pending with one
        // fewer attempt remaining.
        QCOMPARE(countReadRequests(f.transport), qsizetype(2));
        QVERIFY(f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
    }

    void aShortAnswerCountsAsNone() {
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR, ghcResponse(3).left(7));
        QVERIFY(f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
        QVERIFY(f.device.isHeadless());
    }

    void droppedGhcRecoversWhenRetrySucceeds() {
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));

        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[MMR\\] read timeout, retrying"));
        expireAndSweep(f.device);

        // Response finally arrives on the retry.
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("GHC status: active"));
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR, ghcResponse(7));

        QCOMPARE(f.device.isHeadless(), false);
        QVERIFY(!f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
    }

    // ===== One-shot read: exhaustion leaves the safe default =====

    void exhaustedGhcReadLeavesHeadlessDefault() {
        TestFixture f;
        QCOMPARE(f.device.isHeadless(), true);  // permissive default
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));

        // MMR_READ_MAX_RETRIES retries, then one more sweep to expire.
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[MMR\\] read timeout, retrying"));
        expireAndSweep(f.device);
        QTest::ignoreMessage(QtDebugMsg,
            QRegularExpression("\\[DE1\\]\\[MMR\\] read timeout, retrying"));
        expireAndSweep(f.device);
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression("\\[DE1\\]\\[MMR\\] read FAILED after retries"));
        // GHC exhaustion additionally logs the capability-unconfirmed advisory.
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression("GHC status unconfirmed after retries"));
        expireAndSweep(f.device);

        QVERIFY(!f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
        // Never got a response → stays at the permissive default, not stuck
        // in some unknown state.
        QCOMPARE(f.device.isHeadless(), true);
    }


    // ===== What an owner's log must show =====

    // A register with no handler of its own; polled values print only when they change.
    void everyAnswerIsLoggedOncePerValue() {
        TestFixture f;
        f.device.selectModel(128);
        QSignalSpy answers(&f.device, &DE1Device::registerRead);
        MessageCapture log;
        const auto poll = [&f](uint32_t value) {
            f.device.readRegister(Bengle::MMR::CUP_WARMER_TEMPERATURE, QStringLiteral("cup warmer"));
            f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TEMPERATURE, value);
        };
        poll(615);
        poll(615);
        QCOMPARE(log.count(QStringLiteral("CupWarmerTemperature")), 1);
        QCOMPARE(log.count(QStringLiteral(
                     "[DE1][MMR] read: CupWarmerTemperature 0x8038cc = 615 (61.5 \u00B0C) [cup warmer]")), 1);
        poll(620);
        QCOMPARE(log.count(QStringLiteral("= 620 (62.0")), 1);
        QCOMPARE(answers.count(), 3);
    }

    void aKeptValueTheMachineDidNotTakeWarns() {
        TestFixture f;
        f.device.selectModel(128);
        const auto set = [&f](int celsius) {
            f.device.writeRegister(f.device.model().cupWarmer()->target(celsius),
                                   QStringLiteral("cup warmer"));
        };
        MessageCapture log(MessageCapture::SwallowAll);
        set(60);
        f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TARGET, 60);
        QCOMPARE(log.count(QStringLiteral("NOT TAKEN")), 0);

        set(70);
        f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TARGET, 60);
        MessageCapture::Entry warning;
        QVERIFY(log.single(QStringLiteral("NOT TAKEN"), &warning));
        QCOMPARE(warning.type, QtWarningMsg);
        QVERIFY2(warning.text.contains(QStringLiteral("sent CupWarmerTarget 0x803874 = 70 (70 \u00B0C), "
                                                      "the machine holds CupWarmerTarget 0x803874 = 60")),
                 qPrintable(warning.text));

        // The same value again must reach the machine, not be skipped as already sent.
        f.transport.clearWrites();
        set(70);
        QCOMPARE(f.transport.takeRegisterValues(Bengle::MMR::CUP_WARMER_TARGET), QList<uint32_t>{70});
    }

    // Two quick changes: the answer to the first must not be judged against, or shown as, the second.
    void anAnswerFromBeforeTheLastWriteIsNotItsAnswer_data() {
        QTest::addColumn<bool>("late");
        QTest::newRow("in time") << false;
        QTest::newRow("after the app has asked again") << true;  // the Bluetooth queue was stuck
    }
    void anAnswerFromBeforeTheLastWriteIsNotItsAnswer() {
        QFETCH(bool, late);
        TestFixture f;
        f.device.selectModel(128);
        QSignalSpy answers(&f.device, &DE1Device::registerRead);
        for (int celsius : {60, 65})
            f.device.writeRegister(f.device.model().cupWarmer()->target(celsius),
                                   QStringLiteral("cup warmer"));
        if (late) expireAndSweep(f.device);
        f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TARGET, 60);  // failOnWarning() is on
        QCOMPARE(answers.count(), 0);
        f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TARGET, 65);
        QCOMPARE(answers.count(), 1);
        QVERIFY(f.device.m_pendingMMRReads.isEmpty());
    }

    void aRegisterTheFirmwareLacksIsReportedAsUnanswered() {
        TestFixture f;
        f.device.selectModel(128);
        QSignalSpy failures(&f.device, &DE1Device::registerReadFailed);
        MessageCapture log(MessageCapture::SwallowAll);
        f.device.readRegister(Bengle::MMR::MACHINE_FEATURES, QStringLiteral("piston purge"));
        for (int i = 0; i <= DE1Device::MMR_READ_MAX_RETRIES; ++i) expireAndSweep(f.device);
        QCOMPARE(failures.count(), 1);
        QCOMPARE(failures.at(0).at(0).toUInt(), Bengle::MMR::MACHINE_FEATURES);
        QCOMPARE(log.count(QStringLiteral(
                     "read FAILED after retries: MachineFeatures 0x803970 [piston purge]")), 1);
    }

    // ===== Features of the machine =====

    void aDe1HasNoFeatures() {
        TestFixture f;
        CupWarmer warmer(&f.device);
        Lights lights(&f.device);
        SettingsAutoWake settings;
        setWakes(settings, {"07:00"}, 120, 60);
        WakeSchedule schedule(&f.device, settings);
        ScaleCalibration calibration(&f.device);
        PistonPurge purge(&f.device);
        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 3);
        const qsizetype reads = countReadRequests(f.transport);
        for (MachineFeature* feature : {static_cast<MachineFeature*>(&warmer),
                                        static_cast<MachineFeature*>(&lights),
                                        static_cast<MachineFeature*>(&calibration),
                                        static_cast<MachineFeature*>(&purge)}) {
            QVERIFY(!feature->available());
            feature->refresh();
            QCOMPARE(feature->execute(QStringLiteral("read"), {}), QStringLiteral("unavailable"));
        }
        QCOMPARE(countReadRequests(f.transport), reads);

        f.transport.clearWrites();
        settings.setAutoSleepMinutes(30);
        f.device.goToSleep();
        QVERIFY(f.transport.registerWrites().isEmpty());
    }

    // A connection only reads: after a power cycle the cup warmer stays off until the user wants it.
    void aConnectionReadsTheCupWarmerAndChangesNothing() {
        auto holds = coldCupWarmer();
        holds[Bengle::MMR::CUP_WARMER_TARGET] = 65;
        MessageCapture log;
        BengleWith<CupWarmer> f(holds);
        for (const auto& write : f.connectionWrites) QVERIFY(!holds.contains(write.first));
        QVERIFY(f.transport.registerWrites().isEmpty());  // nor once it has all the answers
        const QVariantMap shown = f.feature.snapshot();
        QCOMPARE(shown.value(QStringLiteral("on")), QVariant(false));
        QCOMPARE(shown.value(QStringLiteral("targetC")).toInt(), 65);
        QVERIFY(!shown.contains(QStringLiteral("plateC")));  // 0 is no reading, not 0 degrees
        QCOMPARE(shown.value(QStringLiteral("fault")).toString(), QStringLiteral("none"));
        QCOMPARE(log.count(QStringLiteral(
                     "[DE1][cupWarmer] The machine holds: off, target 65 C, plate unknown, fault none, "
                     "warm ahead off, lead 0 min")), 1);

        f.transport.setConnectedSim(false);
        QVERIFY(!f.feature.available());
        QVERIFY(!f.feature.state().on);
    }

    void theCupWarmerIsNeverOnWithoutATarget() {
        using namespace Bengle::MMR;
        BengleWith<CupWarmer> f(coldCupWarmer());
        QStringList outcomes;
        f.feature.run(QStringLiteral("switch"), {{QStringLiteral("on"), true}},
                      [&outcomes](const QString& reason) { outcomes << reason; });
        QCOMPARE(f.transport.registerWrites(), (Writes{{CUP_WARMER_TARGET, 70}, {CUP_WARMER_ON, 1}}));
        QVERIFY(f.feature.saving());
        QVERIFY(outcomes.isEmpty());
        f.answer();
        QVERIFY(!f.feature.saving());
        QCOMPARE(outcomes, QStringList{QString()});
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("on")), QVariant(true));
    }

    // Nor without a target: the machine would then not heat, and says nothing about it.
    void warmingAheadIsNeverOnWithAnOldLeadTime() {
        using namespace Bengle::MMR;
        BengleWith<CupWarmer> f(coldCupWarmer());
        const auto warmAhead = [&f](bool on, int minutes) {
            f.feature.execute(QStringLiteral("warmAhead"),
                              {{QStringLiteral("on"), on}, {QStringLiteral("minutes"), minutes}});
        };
        warmAhead(true, 30);
        QCOMPARE(f.transport.registerWrites(), (Writes{{CUP_WARMER_TARGET, 70}, {WARM_AHEAD_MINUTES, 30},
                                                        {WARM_AHEAD_ON, 1}}));
        f.answer();
        warmAhead(false, 500);  // held to the longest lead
        QCOMPARE(f.transport.registerWrites(), (Writes{{WARM_AHEAD_ON, 0}, {WARM_AHEAD_MINUTES, 120}}));
    }

    void aChangeTheMachineDoesNotTakeIsSaid_data() {
        QTest::addColumn<QString>("answer");
        QTest::newRow("it holds the old value") << QStringLiteral("refused");
        QTest::newRow("it does not answer") << QStringLiteral("none");
        QTest::newRow("it disconnects") << QStringLiteral("disconnected");
    }
    void aChangeTheMachineDoesNotTakeIsSaid() {
        QFETCH(QString, answer);
        BengleWith<CupWarmer> f(coldCupWarmer());
        QStringList outcomes;
        const auto setTarget = [&](int celsius) {
            f.feature.run(QStringLiteral("target"), {{QStringLiteral("celsius"), celsius}},
                          [&outcomes](const QString& reason) { outcomes << reason; });
        };
        setTarget(60);
        f.answer();
        setTarget(75);
        MessageCapture log(MessageCapture::SwallowAll);
        if (answer == QLatin1String("refused")) {
            f.answer({Bengle::MMR::CUP_WARMER_TARGET});
            QCOMPARE(f.feature.targetC(), 60);
            QCOMPARE(log.count(QStringLiteral("NOT TAKEN")), 1);
        } else if (answer == QLatin1String("none")) {
            while (!f.device.m_pendingMMRReads.isEmpty()) expireAndSweep(f.device);
            QCOMPARE(log.count(QStringLiteral("read FAILED after retries: CupWarmerTarget")), 1);
        } else {
            f.transport.setConnectedSim(false);
        }
        QCOMPARE(outcomes, (QStringList{QString(), QStringLiteral("notTaken")}));
        QVERIFY(!f.feature.saving());
    }

    void onlyATemperatureAnswerDatesThePlateTemperature() {
        auto registers = coldCupWarmer();
        registers.remove(Bengle::MMR::CUP_WARMER_TEMPERATURE);
        BengleWith<CupWarmer> f(registers);
        QVERIFY(f.feature.state().fault);
        QVERIFY(!f.feature.plateReadSecondsAgo());
        f.transport.answerRegister(Bengle::MMR::CUP_WARMER_TEMPERATURE, 615);
        QVERIFY(f.feature.plateReadSecondsAgo());

        const ScopedWarningFilter expected(QStringLiteral("after retries"));
        f.feature.refresh();
        while (!f.device.m_pendingMMRReads.isEmpty()) expireAndSweep(f.device);
        QVERIFY(!f.feature.state().plateC);
        QVERIFY(!f.feature.plateReadSecondsAgo());
    }

    void pollingTheCupWarmerLogsOnlyWhatChanged() {
        BengleWith<CupWarmer> f(coldCupWarmer());
        const auto poll = [&f] { f.feature.refresh(); f.answer(); };
        f.holds[Bengle::MMR::CUP_WARMER_TEMPERATURE] = 615;
        poll();
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("plateC")).toDouble(), 61.5);

        MessageCapture log(MessageCapture::SwallowAll);
        poll();
        QCOMPARE(log.count(QStringLiteral("[DE1]")), 0);
        f.holds[Bengle::MMR::CUP_WARMER_FAULT] = 1;
        poll();
        poll();
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("fault")).toString(), QStringLiteral("sensor"));
        MessageCapture::Entry warning;
        QVERIFY(log.single(QStringLiteral("The machine reports a fault: sensor"), &warning));
        QCOMPARE(warning.type, QtWarningMsg);
    }

    void savingALightLeavesTheOthersAlone() {
        using namespace Bengle::MMR;
        MessageCapture log;
        BengleWith<Lights> f(fourLights());
        QCOMPARE(log.count(QStringLiteral("[DE1][lights] The machine holds: frontAwake #ffffff, "
                                          "rearAwake #ffc880, frontAsleep #101010, rearAsleep #000000")), 1);
        QCOMPARE(f.feature.execute(QStringLiteral("save"),
                                   {{QStringLiteral("light"), QStringLiteral("rearAsleep")},
                                    {QStringLiteral("color"), QStringLiteral("#0000ff")}}), QString());
        // From another device, before the machine has confirmed the first.
        QCOMPARE(f.feature.execute(QStringLiteral("save"),
                                   {{QStringLiteral("light"), QStringLiteral("frontAwake")},
                                    {QStringLiteral("color"), QStringLiteral("#ff0000")}}), QString());
        QCOMPARE(f.transport.registerWrites(),
                 (Writes{{REAR_LIGHT_ASLEEP, 0x0000FF}, {FRONT_LIGHT_AWAKE, 0xFF0000}}));
        f.answer();
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("rearAsleep")).toString(), QStringLiteral("#0000ff"));
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("frontAwake")).toString(), QStringLiteral("#ff0000"));
    }

    void anUnreadLightBlocksSaving() {
        BengleWith<Lights> f({});
        MessageCapture log(MessageCapture::SwallowAll);
        for (const auto& [address, colour] : fourLights().asKeyValueRange())
            if (address != Bengle::MMR::REAR_LIGHT_AWAKE) f.transport.answerRegister(address, colour);
        for (int i = 0; i <= DE1Device::MMR_READ_MAX_RETRIES; ++i) expireAndSweep(f.device);
        QCOMPARE(log.count(QStringLiteral("read FAILED after retries: RearLightAwake")), 1);
        f.transport.clearWrites();

        const QVariantMap red{{QStringLiteral("light"), QStringLiteral("frontAwake")},
                              {QStringLiteral("color"), QStringLiteral("#ff0000")}};
        QCOMPARE(f.feature.execute(QStringLiteral("save"), red), QStringLiteral("unknownColours"));
        QVERIFY(f.transport.registerWrites().isEmpty());

        f.holds = fourLights();
        f.feature.execute(QStringLiteral("read"), {});
        f.answer();
        QCOMPARE(f.feature.execute(QStringLiteral("save"), red), QString());
    }

    void aPreviewEndsWithTheSavedColours() {
        using namespace Bengle::MMR;
        BengleWith<Lights> f(fourLights());
        const QVariantMap red{{QStringLiteral("light"), QStringLiteral("frontAwake")},
                              {QStringLiteral("color"), QStringLiteral("#ff0000")}};
        const Writes awake{{FRONT_LIGHT_SHOWN, 0xFFFFFF}, {REAR_LIGHT_SHOWN, 0xFFC880}};
        const Writes asleep{{FRONT_LIGHT_SHOWN, 0x101010}, {REAR_LIGHT_SHOWN, 0x000000}};
        for (const auto& [state, saved] : {std::pair("0200", awake), std::pair("0000", asleep)}) {
            emit f.transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex(state));
            f.transport.clearWrites();
            f.feature.execute(QStringLiteral("preview"), red);
            f.feature.execute(QStringLiteral("preview"), red);
            QCOMPARE(f.transport.registerWrites(),
                     (Writes{{FRONT_LIGHT_SHOWN, 0xFF0000}, {REAR_LIGHT_SHOWN, 0xFFC880}}));

            f.feature.execute(QStringLiteral("endPreview"), {});
            f.answer();
            QCOMPARE(f.transport.registerWrites(), saved);
        }

        // Saved while previewed, as the colour picker does: it stays lit.
        emit f.transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex("0200"));
        f.feature.execute(QStringLiteral("preview"), red);
        f.transport.clearWrites();
        f.feature.execute(QStringLiteral("save"), red);
        f.feature.execute(QStringLiteral("endPreview"), {});
        QCOMPARE(f.transport.registerWrites(), (Writes{{FRONT_LIGHT_AWAKE, 0xFF0000}}));
        f.answer();
        QVERIFY(f.transport.registerWrites().isEmpty());
    }

    void autoWakeBecomesPeriods_data() {
        QTest::addColumn<QStringList>("wakes");
        QTest::addColumn<int>("stayAwake");
        QTest::addColumn<int>("autoSleep");
        QTest::addColumn<QString>("periods");
        const QStringList monday{"07:00"};
        QTest::newRow("Stay awake") << monday << 120 << 60 << "Mon 07:00-09:00";
        QTest::newRow("Auto-Sleep") << monday << 0 << 60 << "Mon 07:00-08:00";
        QTest::newRow("Auto-Sleep never") << monday << 0 << 0 << "Mon 07:00-11:00";
        QTest::newRow("the longest") << QStringList{"", "", "", "", "", "", "08:30"} << 720 << 60
                                     << "Sun 08:30-20:30";
        QTest::newRow("up to midnight") << QStringList{"", "", "", "", "22:00"} << 120 << 60
                                        << "Fri 22:00-24:00";
        QTest::newRow("Saturday into Sunday") << QStringList{"", "", "", "", "", "23:00"} << 180 << 60
                                              << "Sat 23:00-24:00, Sun 00:00-02:00";
        QTest::newRow("no days") << QStringList{} << 120 << 60 << "no wake times";
    }
    void autoWakeBecomesPeriods() {
        QFETCH(QStringList, wakes);
        QFETCH(int, stayAwake);
        QFETCH(int, autoSleep);
        SettingsAutoWake settings;
        setWakes(settings, wakes, stayAwake, autoSleep);
        QTEST(WakeSchedule::inWords(WakeSchedule::periods(settings)), "periods");
    }

    void theScheduleIsStoredOnConnectionAndOnEachChange() {
        using namespace Bengle::MMR;
        SettingsAutoWake settings;
        setWakes(settings, {"07:00"}, 120, 60);
        MessageCapture log;
        BengleWith<WakeSchedule> f(noSchedule(), settings);

        Writes sent = f.transport.registerWrites();
        const uint32_t clock = sent.value(1).second;
        // de1app's packing: (dow<<22)|(startMin<<11)|endMin, Sunday 0.
        QCOMPARE(sent, (Writes{{SCHEDULE_ON, 0}, {CLOCK, clock}, {ADD_WAKE_PERIOD, 5055004},
                               {SCHEDULE_ON, 1}, {SLEEP_AFTER_IDLE, 60}}));
        const QDateTime now = QDateTime::currentDateTime();
        const int today = now.date().dayOfWeek() % 7 * 86400;
        QVERIFY(qAbs(today + now.time().msecsSinceStartOfDay() / 1000 - static_cast<int>(clock)) <= 5);

        f.answer();
        QCOMPARE(log.count(QStringLiteral("Storing Mon 07:00-09:00; Auto-Sleep 60 min")), 1);
        QCOMPARE(log.count(QStringLiteral("The machine holds: schedule on, sleep after idle 60 min")), 1);
        QCOMPARE(log.count(QStringLiteral("The machine's clock: ")), 2);  // found, then set

        settings.setAutoSleepMinutes(0);
        QCOMPARE(f.transport.registerWrites().constLast(), std::pair(SLEEP_AFTER_IDLE, 0u));
        f.answer();
        setWakes(settings, {"", "", "", "", "", "", "08:30"}, 120, 0);
        QCOMPARE(f.transport.takeRegisterValues(ADD_WAKE_PERIOD), QList<uint32_t>{1045110});
        f.answer();
        setWakes(settings, {}, 120, 0);
        f.answer();
        QCOMPARE(f.feature.state().on, std::optional(false));
    }

    // The machine's clock drifts and knows no daylight saving, so each sleep sets it. The sleep
    // also empties the queue, so a schedule not confirmed yet goes out again.
    void eachSleepSetsTheClock() {
        using namespace Bengle::MMR;
        SettingsAutoWake settings;
        setWakes(settings, {"07:00"}, 120, 60);
        BengleWith<WakeSchedule> f(noSchedule(), settings);
        f.answer();

        f.device.goToSleep();
        QCOMPARE(f.transport.registerWrites().size(), 1);
        QCOMPARE(f.transport.registerWrites().constFirst().first, CLOCK);
        f.answer();

        settings.setAutoWakeStayAwakeMinutes(60);
        f.transport.clearWrites();
        f.device.goToSleep();
        const Writes sent = f.transport.registerWrites();
        QCOMPARE(sent, (Writes{{SCHEDULE_ON, 0}, {CLOCK, sent.value(1).second},
                               {ADD_WAKE_PERIOD, 5054944}, {SCHEDULE_ON, 1}, {SLEEP_AFTER_IDLE, 60}}));
    }

    void aScheduleTheMachineDidNotTakeWarns() {
        using namespace Bengle::MMR;
        SettingsAutoWake settings;
        setWakes(settings, {"07:00"}, 120, 60);
        BengleWith<WakeSchedule> f(noSchedule(), settings);
        f.holds[CLOCK] = (f.transport.registerWrites().value(1).second + 3 * 86400) % (7 * 86400);

        MessageCapture log(MessageCapture::SwallowAll);
        f.answer({CLOCK, SCHEDULE_ON});
        MessageCapture::Entry warning;
        QVERIFY(log.single(QStringLiteral("The machine's clock: "), &warning));
        QCOMPARE(warning.type, QtWarningMsg);
        QVERIFY(log.single(QStringLiteral("NOT TAKEN"), &warning));
        QVERIFY2(warning.text.contains(QStringLiteral("ScheduleOn")), qPrintable(warning.text));

        f.transport.clearWrites();
        f.device.goToSleep();
        QCOMPARE(f.transport.takeRegisterValues(SCHEDULE_ON), (QList<uint32_t>{0, 1}));
    }

    void theScaleIsCalibratedOneStepAtATime() {
        using namespace Bengle::MMR;
        MessageCapture log;
        Calibrating f;
        QCOMPARE(f.shown("task"), QStringLiteral("zero"));

        QCOMPARE(f.start(), QString());
        QCOMPARE(f.start(), QStringLiteral("busy"));
        f.answer();
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_COMMAND, 1}}));
        f.report(0x01000AFF);  // zeroing, settling, 10 s left
        QCOMPARE(f.shown("step"), QStringLiteral("zeroing"));
        QCOMPARE(f.shown("secondsLeft"), QStringLiteral("10"));
        QCOMPARE(log.count(QStringLiteral("zeroing, sensor none, settling, 10 s left, problem none (0x01000aff)")), 1);
        f.report(0x05020001);  // done; what it says of the sensors is about the steps to come
        QCOMPARE(f.shown("task"), QStringLiteral("firstSensor"));

        // The weight is confirmed before the machine measures with it.
        QCOMPARE(f.start(500.5), QString());
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_WEIGHT, 5005}}));
        f.answer();
        QVERIFY(f.transport.registerWrites().isEmpty());
        f.answer();
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_COMMAND, 2}}));
        f.report(0x02000FFF);
        f.report(0x02110500);  // sensor 1 recognised, averaging
        QCOMPARE(f.shown("sensor"), QStringLiteral("1"));
        f.report(0x05120001);
        QCOMPARE(f.shown("task"), QStringLiteral("otherSensor"));
        QCOMPARE(f.shown("problem"), QString());

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("Sensor 1 was measured twice")));
        f.measured(0x05120001, 0x05120001);
        QCOMPARE(f.shown("problem"), QStringLiteral("sameSensor"));
        f.measured(0x05120001, 0x05220000);
        QCOMPARE(f.shown("task"), QStringLiteral("saved"));
        QCOMPARE(log.count(QStringLiteral("calibration saved")), 1);
    }

    void aCalibrationStepThatFailsSaysWhy_data() {
        QTest::addColumn<uint>("report");
        QTest::addColumn<QString>("problem");
        const auto failed = [](const char* problem, uint number) {
            QTest::newRow(problem) << (0x06030000u | number) << QString::fromLatin1(problem);
        };
        failed("noZero", 2);
        failed("notSettled", 3);
        failed("badWeight", 4);
        failed("badDelta", 5);
        failed("illConditioned", 6);
        failed("outOfRange", 7);
        failed("notIsolated", 8);
        failed("unknown", 9);
        QTest::newRow("done, but with a problem") << 0x05020003u << QStringLiteral("notSettled");
        QTest::newRow("back to idle") << 0x000000FFu << QStringLiteral("stopped");
    }
    void aCalibrationStepThatFailsSaysWhy() {
        QFETCH(uint, report);
        QFETCH(QString, problem);
        Calibrating f;
        f.begin(0x000000FF, 0x01000FFF);
        f.report(0x05020001);
        MessageCapture log(MessageCapture::SwallowAll);
        f.measured(0x05020001, report);
        QCOMPARE(f.shown("problem"), problem);
        QCOMPARE(f.shown("task"), QStringLiteral("firstSensor"));  // to be repeated
        QCOMPARE(f.feature.snapshot().value(QStringLiteral("running")).toBool(), false);
        MessageCapture::Entry warning;
        QVERIFY(log.single(problem == QLatin1String("stopped") ? QStringLiteral("ended the step by itself")
                                                               : QStringLiteral("The step failed"), &warning));
        QCOMPARE(warning.type, QtWarningMsg);
    }

    void aCalibrationCommandTheMachineIgnoresIsRefused() {
        Calibrating f;
        MessageCapture log(MessageCapture::SwallowAll);
        f.begin(0x000000FF, 0x000000FF);
        QCOMPARE(f.shown("problem"), QStringLiteral("refused"));
        MessageCapture::Entry warning;
        QVERIFY(log.single(QStringLiteral("refused the command"), &warning));
        QCOMPARE(warning.text.count(QStringLiteral("(0x000000ff)")), 2);  // before and after

        emit f.transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex("0000"));
        QCOMPARE(f.start(), QStringLiteral("notReady"));
        QCOMPARE(f.shown("blocked"), QStringLiteral("asleep"));
    }

    void aWeightTheMachineDidNotTakeIsNotMeasured() {
        using namespace Bengle::MMR;
        Calibrating f;
        f.begin(0x000000FF, 0x01000FFF);
        f.report(0x05020001);
        const ScopedWarningFilter expected(QStringLiteral("NOT TAKEN|does not hold the weight"));
        QCOMPARE(f.start(500), QString());
        f.answer({SCALE_CAL_WEIGHT});
        QCOMPARE(f.shown("problem"), QStringLiteral("weightNotTaken"));
        f.answer();
        QVERIFY(f.transport.registerWrites().isEmpty());
    }

    void cancellingACalibrationIsConfirmed() {
        using namespace Bengle::MMR;
        MessageCapture log;
        Calibrating f;
        QCOMPARE(f.feature.execute(QStringLiteral("cancel"), {}), QString());
        QVERIFY(f.transport.registerWrites().isEmpty());

        f.begin(0x000000FF, 0x01000FFF);
        f.feature.refresh();
        QCOMPARE(f.feature.execute(QStringLiteral("cancel"), {}), QString());
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_COMMAND, 0}}));
        f.transport.answerRegister(SCALE_CAL_STATE, 0x01000AFF);  // asked before the cancel
        f.transport.answerRegister(SCALE_CAL_STATE, 0x000000FF);
        QCOMPARE(log.count(QStringLiteral("Cancelled")), 1);
        QCOMPARE(f.shown("task"), QStringLiteral("zero"));

        // Left between two steps, the machine still has one begun.
        f.begin(0x000000FF, 0x01000FFF);
        f.report(0x05020001);
        QCOMPARE(f.shown("task"), QStringLiteral("firstSensor"));
        QCOMPARE(f.feature.execute(QStringLiteral("cancel"), {}), QString());
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_COMMAND, 0}}));
        f.report(0x000000FF);

        // While the weight is on its way: it is not measured once confirmed.
        f.begin(0x000000FF, 0x01000FFF);
        f.report(0x05020001);
        QCOMPARE(f.start(), QString());
        f.transport.clearWrites();
        QCOMPARE(f.feature.execute(QStringLiteral("cancel"), {}), QString());
        QCOMPARE(f.transport.registerWrites(), (Writes{{SCALE_CAL_COMMAND, 0}}));
        f.report(0x000000FF);
        QVERIFY(f.transport.registerWrites().isEmpty());
        QCOMPARE(f.shown("task"), QStringLiteral("zero"));
    }

    // An older Bengle never answers a register it lacks.
    void calibrationIsOfferedOnlyWhenTheMachineReportsOnIt() {
        TestFixture f;
        ScaleCalibration calibration(&f.device);
        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        QVERIFY(calibration.available());
        const ScopedWarningFilter expected(QStringLiteral("after retries"));
        while (!f.device.m_pendingMMRReads.isEmpty()) expireAndSweep(f.device);
        QVERIFY(!calibration.offered());
    }

    void aPistonPurgeIsOfferedOnlyWhenTheMachineSupportsIt_data() {
        QTest::addColumn<uint>("supports");
        QTest::addColumn<bool>("answers");
        QTest::addColumn<bool>("offered");
        QTest::newRow("supported") << 0x02u << true << true;
        QTest::newRow("with other features") << 0xFFu << true << true;
        QTest::newRow("only other features") << 0xFDu << true << false;
        QTest::newRow("no answer") << 0x02u << false << false;
    }
    void aPistonPurgeIsOfferedOnlyWhenTheMachineSupportsIt() {
        using namespace Bengle::MMR;
        QFETCH(uint, supports);
        QFETCH(bool, answers);
        QFETCH(bool, offered);
        MessageCapture log(MessageCapture::SwallowAll);
        TestFixture f;
        PistonPurge purge(&f.device);
        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        f.transport.clearWrites();
        if (answers) f.transport.answerRegister(MACHINE_FEATURES, supports);
        else while (!f.device.m_pendingMMRReads.isEmpty()) expireAndSweep(f.device);

        QCOMPARE(purge.offered(), offered);
        QCOMPARE(purge.execute(QStringLiteral("start"), {}) == QLatin1String("unavailable"), !offered);
        // The app announces that it can guide a purge, and nothing else.
        QCOMPARE(f.transport.registerWrites(), offered ? (Writes{{APP_FEATURES, 0x04}}) : Writes{});
        QCOMPARE(log.count(QStringLiteral("features 0x%1, piston purge %2supported")
                               .arg(supports, 8, 16, QLatin1Char('0'))
                               .arg(offered ? QString() : QStringLiteral("not "))), answers ? 1 : 0);
    }

    void aRequiredPistonPurgeIsFollowedToItsEnd() {
        MessageCapture log;
        Purging f;
        f.answer();
        QCOMPARE(f.shown("required"), QVariant(true));
        QCOMPARE(f.shown("cause"), QVariant(QStringLiteral("transport")));
        QCOMPARE(log.count(QStringLiteral("purge required, cause transport, last result none (0x00000101)")), 1);
        QVERIFY(f.requested().isEmpty());

        QCOMPARE(f.execute("start"), QString());
        QCOMPARE(f.requested(), QList<QByteArray>{QByteArray::fromHex("17")});
        QCOMPARE(f.execute("start"), QStringLiteral("busy"));
        QCOMPARE(f.shown("step"), QVariant(QStringLiteral("starting")));
        f.machine("1701");
        QCOMPARE(f.shown("step"), QVariant(QStringLiteral("running")));
        QCOMPARE(f.shown("stage"), QVariant(QStringLiteral("PurgeCheck")));
        f.machine("1703");
        f.machine("170e");
        QCOMPARE(log.count(QStringLiteral("Stage 3: PurgeFill")), 1);
        f.answer();  // still from before the end

        f.machine("0200");
        QCOMPARE(f.shown("step"), QVariant(QStringLiteral("checking")));
        f.answer();
        QCOMPARE(f.shown("step"), QVariant(QStringLiteral("checking")));
        f.report(0x01000101);
        QCOMPARE(f.shown("outcome"), QVariant(QStringLiteral("parking")));
        f.report(0x01000101);
        QCOMPARE(f.shown("awaiting"), QVariant(true));
        f.report(0x01000000);
        QCOMPARE(f.shown("outcome"), QVariant(QStringLiteral("done")));
        QCOMPARE(f.shown("required"), QVariant(false));
        QCOMPARE(f.shown("awaiting"), QVariant(false));
        QCOMPARE(log.count(QStringLiteral("waiting for the machine")), 1);
        QCOMPARE(log.count(QStringLiteral("Finished: purge not required, cause none, last result done (0x01000000)")), 1);
        QVERIFY(f.requested().isEmpty());
    }

    void aPistonPurgeThatEndsSaysHow_data() {
        QTest::addColumn<uint>("result");
        QTest::addColumn<QString>("outcome");
        const QStringList names{
            QStringLiteral("noReport"), QStringLiteral("parking"), QStringLiteral("timeLimit"),
            QStringLiteral("stopped"), QStringLiteral("interrupted"), QStringLiteral("setupNeeded"),
            QStringLiteral("notReady"), QStringLiteral("oldFirmware"), QStringLiteral("stepFailed"),
            QStringLiteral("overpressure"), QStringLiteral("outletBlocked"), QStringLiteral("sensorFault"),
            QStringLiteral("lowWater"), QStringLiteral("pumpFault"), QStringLiteral("unknown")};
        for (uint i = 0; i < uint(names.size()); ++i) QTest::newRow(qPrintable(names.at(i))) << i << names.at(i);
        QTest::newRow("a number from later firmware") << 200u << QStringLiteral("unknown");
    }
    void aPistonPurgeThatEndsSaysHow() {
        QFETCH(uint, result);
        QFETCH(QString, outcome);
        Purging f;
        f.answer();
        f.machine("1701");
        MessageCapture log(MessageCapture::SwallowAll);
        f.machine("0200");
        f.answer();
        f.report(result << 24 | 0x000101);
        QCOMPARE(f.shown("outcome"), QVariant(outcome));
        QCOMPARE(f.shown("resultNumber"), QVariant(int(result)));
        QCOMPARE(f.shown("required"), QVariant(true));
        MessageCapture::Entry warning;
        if (outcome == QLatin1String("noReport")) {
            QVERIFY(log.single(QStringLiteral("did not say how the purge ended"), &warning));
            QCOMPARE(warning.type, QtWarningMsg);
        } else if (outcome != QLatin1String("parking")) {
            const bool stopped = outcome == QLatin1String("stopped");
            QVERIFY(log.single(stopped ? QStringLiteral("Finished: ") : QStringLiteral("Failed: "), &warning));
            QCOMPARE(warning.type, stopped ? QtInfoMsg : QtWarningMsg);
            QVERIFY(warning.text.contains(
                QStringLiteral("(0x%1)").arg(result << 24 | 0x000101, 8, 16, QLatin1Char('0'))));
        }
        QVERIFY(f.requested().isEmpty());  // never started again
    }

    // A refused start leaves the last result as it was, or reports why.
    void aPistonPurgeTheMachineDoesNotStartIsSaid() {
        Purging f(0x0C000101);
        f.answer();
        MessageCapture log(MessageCapture::SwallowAll);
        QCOMPARE(f.execute("start"), QString());
        f.answer();
        f.report(0x0C000101);
        QCOMPARE(f.shown("outcome"), QVariant(QStringLiteral("notStarted")));
        MessageCapture::Entry warning;
        QVERIFY(log.single(QStringLiteral("did not start"), &warning));
        QCOMPARE(warning.type, QtWarningMsg);
        QCOMPARE(warning.text.count(QStringLiteral("(0x0c000101)")), 2);  // before and after

        QCOMPARE(f.execute("start"), QString());
        f.answer();
        f.report(0x06000101);
        QCOMPARE(f.shown("outcome"), QVariant(QStringLiteral("notReady")));
        f.machine("1701");  // it did start, late
        QCOMPARE(f.shown("outcome"), QVariant(QString()));
    }

    void aPistonPurgeStartsOnlyOnAnIdleMachine_data() {
        QTest::addColumn<QByteArray>("state");
        QTest::addColumn<QString>("blocked");
        QTest::newRow("idle") << QByteArray("0200") << QString();
        QTest::newRow("idle, asking for a purge") << QByteArray("021a") << QString();
        QTest::newRow("heating") << QByteArray("0201") << QStringLiteral("heating");
        QTest::newRow("asleep") << QByteArray("0000") << QStringLiteral("asleep");
        QTest::newRow("steaming") << QByteArray("0507") << QStringLiteral("busy");
    }
    void aPistonPurgeStartsOnlyOnAnIdleMachine() {
        QFETCH(QByteArray, state);
        QFETCH(QString, blocked);
        Purging f;
        f.machine(state.constData());
        QCOMPARE(f.shown("blocked"), QVariant(blocked));
        QString refused;
        MessageCapture log(MessageCapture::SwallowAll);
        f.feature.run(QStringLiteral("start"), {}, [&refused](const QString& reason) { refused = reason; });
        QCOMPARE(refused, blocked.isEmpty() ? QString() : QStringLiteral("notReady"));
        QCOMPARE(log.count(QStringLiteral("The app did not do \"start\": notReady")), blocked.isEmpty() ? 0 : 1);
        QCOMPARE(f.requested().size(), qsizetype(blocked.isEmpty() ? 1 : 0));
    }

    void stoppingAPistonPurgeReturnsTheMachineToIdle() {
        Purging f;
        f.answer();
        QCOMPARE(f.execute("stop"), QString());
        QVERIFY(f.requested().isEmpty());
        f.machine("1705");
        QCOMPARE(f.execute("stop"), QString());
        QCOMPARE(f.requested(), QList<QByteArray>{QByteArray::fromHex("02")});
    }

    void aFailedStatusReadKeepsThePistonPurgeRequired() {
        Purging f;
        f.answer();
        const ScopedWarningFilter expected(QStringLiteral("after retries"));
        f.feature.refresh();
        while (!f.device.m_pendingMMRReads.isEmpty()) expireAndSweep(f.device);
        QCOMPARE(f.shown("required"), QVariant(true));
        f.report(0x000000FF);  // not a yes or a no
        QCOMPARE(f.shown("required"), QVariant(true));
        f.report(0x00000000);
        QCOMPARE(f.shown("required"), QVariant(false));
    }

    // The machine says so by itself, for example after transport.
    void aMachineThatAsksForAPistonPurgeIsReadAgain() {
        Purging f(0);
        f.answer();
        f.holds[Bengle::MMR::PURGE_STATUS] = 0x0101;
        f.machine("021a");
        f.answer();
        QCOMPARE(f.shown("required"), QVariant(true));
        QVERIFY(f.requested().isEmpty());
    }

    void reconnectingDuringAPistonPurgeLeavesItRunning() {
        Purging f;
        f.answer();
        f.machine("1705");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("DISCONNECTED while PistonPurge"));
        f.transport.setConnectedSim(false);
        QVERIFY(!f.feature.offered());
        f.transport.clearWrites();
        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        QVERIFY(f.requested().isEmpty());
        f.answer();
        f.machine("1706");
        QCOMPARE(f.shown("step"), QVariant(QStringLiteral("running")));
        QCOMPARE(f.shown("stage"), QVariant(QStringLiteral("PurgeRetractM1")));
        QVERIFY(f.requested().isEmpty());
    }

    void aStateWithoutANameIsLoggedByNumber() {
        TestFixture f;
        MessageCapture log;
        emit f.transport.dataReceived(DE1::Characteristic::STATE_INFO, QByteArray::fromHex("7f7e"));
        QCOMPARE(log.count(QStringLiteral("Unknown (0x7f)")), 2);
        QCOMPARE(log.count(QStringLiteral("sub-state Unknown (0x7e)")), 1);
        QCOMPARE(f.device.stateString(), QStringLiteral("Unknown"));  // what screens and MQTT get
    }

    // ===== Multiple concurrent pending reads (the real sendInitialSettings path) =====

    void oneResponseLeavesOtherReadsPendingAndTimerRunning() {
        // The production path issues six reads at once; a single-entry test
        // never exercises the selective timer-stop or the collect-then-mutate
        // iterator safety. Two concurrent reads pin both.
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));
        f.device.issueMMRReadWithRetry(DE1::MMR::REFILL_KIT, QStringLiteral("refill kit status"));
        QVERIFY(f.device.m_mmrReadRetryTimer.isActive());
        QCOMPARE(f.device.m_pendingMMRReads.size(), 2);

        // One response arrives: only that entry clears, the other stays pending,
        // and the sweep timer keeps running (not stopped while work remains).
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR,
                                      MockTransport::registerReply(DE1::MMR::REFILL_KIT, 1));
        QVERIFY(!f.device.m_pendingMMRReads.contains(DE1::MMR::REFILL_KIT));
        QVERIFY(f.device.m_pendingMMRReads.contains(DE1::MMR::GHC_INFO));
        QVERIFY(f.device.m_mmrReadRetryTimer.isActive());

        // The last response drains the table and stops the timer.
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("GHC status: active"));
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR, ghcResponse(3));
        QVERIFY(f.device.m_pendingMMRReads.isEmpty());
        QVERIFY(!f.device.m_mmrReadRetryTimer.isActive());
    }

    void concurrentReadsExpiringTogetherAreIteratorSafe() {
        // Two reads expiring in the same sweep exercises the collect-then-mutate
        // guard against hash-iterator invalidation (a crash/UB regression if the
        // guard were removed). Runs under ASan/UBSan in the debug build.
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::CPU_BOARD_MODEL, QStringLiteral("CPU board model"));
        f.device.issueMMRReadWithRetry(DE1::MMR::MACHINE_MODEL, QStringLiteral("machine model"));

        // Exhaust both together: 2 retries then expire, each sweep emits one
        // line per still-pending read.
        for (int round = 0; round < 3; ++round) {
            for (auto it = f.device.m_pendingMMRReads.begin();
                 it != f.device.m_pendingMMRReads.end(); ++it) {
                QTest::ignoreMessage(round < 2 ? QtDebugMsg : QtWarningMsg,
                    QRegularExpression(round < 2 ? "\\[DE1\\]\\[MMR\\] read timeout, retrying"
                                                 : "\\[DE1\\]\\[MMR\\] read FAILED after retries"));
            }
            expireAndSweep(f.device);
        }

        QVERIFY(f.device.m_pendingMMRReads.isEmpty());
        QVERIFY(!f.device.m_mmrReadRetryTimer.isActive());
    }

    // ===== Disconnect clears pending reads and settle state =====

    void disconnectClearsPendingReadsAndStopsTimer() {
        TestFixture f;
        f.device.issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));
        QVERIFY(!f.device.m_pendingMMRReads.isEmpty());
        QVERIFY(f.device.m_mmrReadRetryTimer.isActive());

        f.transport.setConnectedSim(false);

        QVERIFY(f.device.m_pendingMMRReads.isEmpty());
        QVERIFY(!f.device.m_mmrReadRetryTimer.isActive());
    }

    // ===== Profile-upload settle window before starting espresso =====

    static Profile makeSimpleProfile() {
        Profile p;
        p.setTitle(QStringLiteral("settle-test"));
        p.setMode(Profile::Mode::FrameBased);
        QList<ProfileFrame> steps;
        ProfileFrame pour;
        pour.name = QStringLiteral("pour");
        pour.pump = QStringLiteral("flow");
        pour.pressure = 9.0;
        pour.flow = 2.0;
        pour.temperature = 93.0;
        pour.seconds = 30.0;
        pour.volume = 100;
        steps.append(pour);
        p.setSteps(steps);
        return p;
    }

    static qsizetype countEspressoStateWrites(const MockTransport& t) {
        return t.writesFor(DE1::Characteristic::REQUESTED_STATE)
            .count(QByteArray(1, static_cast<char>(DE1::State::Espresso)));
    }

    void startEspressoFiresImmediatelyWithNoRecentUpload() {
        TestFixture f;
        // No profile upload has completed — no settle window applies.
        f.device.startEspresso();
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(1));
    }

    void startEspressoDefersAfterProfileUpload() {
        TestFixture f;
        // A completed, verified upload stamps the settle window.
        f.device.uploadProfile(makeSimpleProfile());
        f.transport.ackAllWritesInOrder();
        f.transport.clearWrites();

        // startEspresso right behind the upload must NOT issue the Espresso
        // state change yet — it races the firmware's flash write otherwise.
        f.device.startEspresso();
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(0));

        // After the settle window elapses, the deferred start fires.
        QTRY_COMPARE_WITH_TIMEOUT(countEspressoStateWrites(f.transport), qsizetype(1), 2000);
    }

    void secondStartWithinSettleWindowDoesNotBypass() {
        TestFixture f;
        f.device.uploadProfile(makeSimpleProfile());
        f.transport.ackAllWritesInOrder();
        f.transport.clearWrites();

        // First start defers.
        f.device.startEspresso();
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(0));
        // A second start inside the window must NOT slip an immediate Espresso
        // state change past the settle (it would race the firmware flash write).
        f.device.startEspresso();
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(0));

        // Exactly one deferred start fires after the window — not two.
        QTRY_COMPARE_WITH_TIMEOUT(countEspressoStateWrites(f.transport), qsizetype(1), 2000);
        QTest::qWait(200);
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(1));
    }

    void disconnectCancelsDeferredStart() {
        // Safety: a deferred start must NOT fire on a link that reconnects
        // inside the settle window — that would be an unrequested shot. The
        // settle timer is stopped on disconnect, cancelling the pending start.
        TestFixture f;
        f.device.uploadProfile(makeSimpleProfile());
        f.transport.ackAllWritesInOrder();

        f.device.startEspresso();  // defers
        QVERIFY(f.device.m_espressoStartDeferred);
        QVERIFY(f.device.m_espressoSettleTimer.isActive());

        // Link drops within the window.
        f.transport.setConnectedSim(false);
        QVERIFY(!f.device.m_espressoStartDeferred);
        QVERIFY(!f.device.m_espressoSettleTimer.isActive());

        // Reconnect. The cancelled deferral must not come back with the link.
        //
        // Asserted on the timer rather than by waiting out the window: the
        // window is 500 ms of real time in a suite where a slot is otherwise
        // sub-millisecond, and an inactive timer is the mechanism the outcome
        // depends on — a re-armed one is the only way a write could appear.
        // Same reasoning as expireAndSweep() above, which forces MMR deadlines
        // into the past instead of sleeping through them.
        f.transport.clearWrites();
        f.transport.setConnectedSim(true);
        QVERIFY(!f.device.m_espressoStartDeferred);
        QVERIFY(!f.device.m_espressoSettleTimer.isActive());
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(0));
    }

    void disconnectClearsSettleWindow() {
        // After a disconnect, a fresh startEspresso must fire immediately — the
        // dead connection's upload timestamp must not gate the new link.
        TestFixture f;
        f.device.uploadProfile(makeSimpleProfile());
        f.transport.ackAllWritesInOrder();
        f.transport.setConnectedSim(false);
        f.transport.setConnectedSim(true);
        f.transport.clearWrites();

        f.device.startEspresso();
        QCOMPARE(countEspressoStateWrites(f.transport), qsizetype(1));
    }

    // ===== Sensor calibration (A012) =====
    //
    // The correction lives in the machine. What these assert is that Decenza
    // sends the right record, and — the part that matters — that it treats only
    // a reply with WriteKey == 0 as carrying a real value, so an echo of our own
    // write can never make a refused write look like it succeeded.

    void calibrationWriteSendsOneRecordWithTheFirmwareKey() {
        TestFixture f;
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("write pressure"));
        // Result deliberately dropped: this asserts the BYTES that go out, and
        // the fixture's transport always accepts.
        (void)f.device.sendCalibration(DE1::Calibration::Target::Pressure,
                                       DE1::Calibration::Command::Write, 9.0, 8.25);

        QCOMPARE(countCalibrationWrites(f.transport), qsizetype(1));
        const QByteArray sent = lastCalibrationWrite(f.transport);
        const auto record = DE1::Calibration::parseRecord(sent);
        QVERIFY(record.has_value());
        QCOMPARE(record->writeKey, DE1::Calibration::WRITE_KEY);
        QCOMPARE(record->command, DE1::Calibration::Command::Write);
        QCOMPARE(record->target, DE1::Calibration::Target::Pressure);
        QVERIFY(qAbs(record->reported - 9.0) < 1e-4);
        QVERIFY(qAbs(record->measured - 8.25) < 1e-4);
    }

    void calibrationReadsUseTheReadKeyAndCarryNoValues() {
        TestFixture f;
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("read.*temperature"));
        (void)f.device.readCalibration(int(DE1::Calibration::Target::Temperature));

        const auto record = DE1::Calibration::parseRecord(lastCalibrationWrite(f.transport));
        QVERIFY(record.has_value());
        QCOMPARE(record->writeKey, DE1::Calibration::READ_KEY);
        QCOMPARE(record->command, DE1::Calibration::Command::ReadCurrent);
        QCOMPARE(record->target, DE1::Calibration::Target::Temperature);
        QCOMPARE(record->reported, 0.0);
        QCOMPARE(record->measured, 0.0);
    }

    // Nothing may send ResetFactory. It has no working reference — de1app's
    // helper names 2 while its reset buttons passed 3 for their whole eleven-week
    // life (added 2018-02-27 a2092efc, disabled 2018-05-15 69e4277c, both with
    // empty commit messages) — and no firmware source here settles it. This test
    // is what stops it being added back casually: writing an unverified command
    // to a machine needs a reference or a lot of hardware testing, not a guess.
    void nothingEverSendsTheUnverifiedResetCommand() {
        TestFixture f;
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("write pressure"));
        // Result deliberately dropped — see above.
        (void)f.device.sendCalibration(DE1::Calibration::Target::Pressure,
                                       DE1::Calibration::Command::Write, 9.0, 8.2);
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("read.*pressure"));
        (void)f.device.readCalibration(int(DE1::Calibration::Target::Pressure));

        for (const auto& w : f.transport.writes) {
            if (w.first != DE1::Characteristic::CALIBRATION) continue;
            const auto record = DE1::Calibration::parseRecord(w.second);
            QVERIFY(record.has_value());
            QVERIFY(record->command != DE1::Calibration::Command::ResetFactory);
        }
    }

    void calibrationTargetOutOfRangeIsRefusedNotSent_data() {
        QTest::addColumn<int>("target");
        QTest::newRow("negative") << -1;
        QTest::newRow("past end") << 3;
    }

    void calibrationTargetOutOfRangeIsRefusedNotSent() {
        QFETCH(int, target);
        TestFixture f;

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("read refused, target out of range"));
        (void)f.device.readCalibration(target);

        QCOMPARE(countCalibrationWrites(f.transport), qsizetype(0));
        // And the accessors must not walk off the arrays.
        QCOMPARE(f.device.hasStoredCalibration(target), false);
        QCOMPARE(f.device.storedCalibration(target), 0.0);
    }

    void echoedCalibrationReplyIsDiscarded() {
        TestFixture f;
        QSignalSpy changed(&f.device, &DE1Device::calibrationChanged);

        // An echo of our own write: same record, non-zero WriteKey. Nothing may
        // land, or a write the machine refused would read back as accepted.
        emit f.transport.dataReceived(
            DE1::Characteristic::CALIBRATION,
            calibrationReply(DE1::Calibration::WRITE_KEY,
                             DE1::Calibration::Command::Write,
                             DE1::Calibration::Target::Pressure, 8.25));

        QCOMPARE(changed.count(), 0);
        QCOMPARE(f.device.hasStoredCalibration(int(DE1::Calibration::Target::Pressure)), false);
    }

    // Measured on hardware: CalCommand 3 ("read factory") returns the CURRENT
    // value, not a distinct factory one — before any write the machine reported
    // +0.89 for both, after a write +0.91 for both. So there is ONE slot, and a
    // reply to either read command lands in it.
    void everyValueCarryingReplyIsTheCurrentOffset() {
        TestFixture f;
        const int pressure = int(DE1::Calibration::Target::Pressure);
        QSignalSpy changed(&f.device, &DE1Device::calibrationChanged);

        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored pressure calibration"));
        emit f.transport.dataReceived(
            DE1::Characteristic::CALIBRATION,
            calibrationReply(DE1::Calibration::REPLY_VALUE_KEY,
                             DE1::Calibration::Command::ReadCurrent,
                             DE1::Calibration::Target::Pressure, -0.8));

        QVERIFY(f.device.hasStoredCalibration(pressure));
        QVERIFY(qAbs(f.device.storedCalibration(pressure) + 0.8) < 1e-4);
        QCOMPARE(changed.count(), 1);

        // A CalCommand 3 reply updates the SAME slot rather than a second one.
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored pressure calibration"));
        emit f.transport.dataReceived(
            DE1::Characteristic::CALIBRATION,
            calibrationReply(DE1::Calibration::REPLY_VALUE_KEY,
                             DE1::Calibration::Command::ReadFactory,
                             DE1::Calibration::Target::Pressure, 0.15));

        QVERIFY(qAbs(f.device.storedCalibration(pressure) - 0.15) < 1e-4);
        QCOMPARE(changed.count(), 2);
    }

    void oneTargetsValueDoesNotLeakIntoAnother() {
        TestFixture f;
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored temperature calibration"));
        emit f.transport.dataReceived(
            DE1::Characteristic::CALIBRATION,
            calibrationReply(DE1::Calibration::REPLY_VALUE_KEY,
                             DE1::Calibration::Command::ReadCurrent,
                             DE1::Calibration::Target::Temperature, 1.5));

        QVERIFY(f.device.hasStoredCalibration(int(DE1::Calibration::Target::Temperature)));
        QCOMPARE(f.device.hasStoredCalibration(int(DE1::Calibration::Target::Pressure)), false);
    }

    void malformedCalibrationReplyChangesNothing() {
        TestFixture f;
        QSignalSpy changed(&f.device, &DE1Device::calibrationChanged);

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unparseable calibration reply"));
        emit f.transport.dataReceived(DE1::Characteristic::CALIBRATION, QByteArray(6, 0));

        QCOMPARE(changed.count(), 0);
        QCOMPARE(f.device.hasStoredCalibration(int(DE1::Calibration::Target::Pressure)), false);
    }

    void aRefusedWriteIsReportedRatherThanSwallowed() {
        // Without a transport nothing can be sent. The caller has to be able to
        // tell — a wizard that shows "applied" for a write that never left the
        // app sends the user off to re-run against a machine that never changed.
        DE1Device orphan;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot write pressure — no transport"));
        QVERIFY(!orphan.sendCalibration(DE1::Calibration::Target::Pressure,
                                        DE1::Calibration::Command::Write, 9.0, 8.2));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("cannot read pressure — no transport"));
        QVERIFY(!orphan.readCalibration(int(DE1::Calibration::Target::Pressure)));
    }

    void serialNumberIsPerMachineAndNeverTheSimulators() {
        // A first Decent upload is filed under this serial, so it must be this
        // machine's: cleared on disconnect, and never reported while simulating.
        TestFixture f;
        QByteArray reply = MockTransport::registerReply(DE1::MMR::SERIAL_NUMBER, 0x14);
        reply[5] = 0x07;   // 0x0714 = 1812, little-endian
        emit f.transport.dataReceived(DE1::Characteristic::READ_FROM_MMR, reply);
        QCOMPARE(f.device.serialNumber(), QStringLiteral("1812"));

        f.device.m_simulationMode = true;
        QCOMPARE(f.device.serialNumber(), QString::fromLatin1(DE1Device::kSimulatedSerial));
        f.device.setSimulatedSerialNumber(QStringLiteral(" 4321 "));
        QCOMPARE(f.device.serialNumber(), QStringLiteral("4321"));
        f.device.setSimulatedSerialNumber(QString());
        QCOMPARE(f.device.serialNumber(), QString::fromLatin1(DE1Device::kSimulatedSerial));

        f.device.m_simulationMode = false;
        f.transport.setConnectedSim(false);
        QCOMPARE(f.device.serialNumber(), QString());
    }

    void calibrationCacheIsClearedWhenTheMachineGoesAway() {
        // These values are facts about ONE machine. Carrying them across a
        // reconnect means a second DE1 shows the first's offsets — and the
        // wizard's Apply gate is exactly "has this machine answered", so a stale
        // true opens a write against a baseline this machine never reported.
        TestFixture f;
        const int pressure = int(DE1::Calibration::Target::Pressure);

        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored pressure calibration"));
        emit f.transport.dataReceived(
            DE1::Characteristic::CALIBRATION,
            calibrationReply(DE1::Calibration::REPLY_VALUE_KEY,
                             DE1::Calibration::Command::ReadCurrent,
                             DE1::Calibration::Target::Pressure, 0.4));
        QVERIFY(f.device.hasStoredCalibration(pressure));

        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("calibration cache cleared"));
        f.transport.setConnectedSim(false);

        QCOMPARE(f.device.hasStoredCalibration(pressure), false);
    }

#ifdef DECENZA_SIMULATOR
    void simulatedMachineAnswersItsOwnCalibrationRequests() {
        // The only way this feature is exercised without a DE1 on the bench, and
        // every way it can break is silent — the wizard just sits on "not read
        // yet" and the next person concludes the FEATURE is broken.
        TestFixture f;
        f.device.m_simulationMode = true;
        const int pressure = int(DE1::Calibration::Target::Pressure);

        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("simulated machine stored"));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored pressure calibration"));
        QVERIFY(f.device.sendCalibration(DE1::Calibration::Target::Pressure,
                                         DE1::Calibration::Command::Write, 9.0, 8.2));

        // Nothing may reach the transport on the simulated path.
        QCOMPARE(countCalibrationWrites(f.transport), qsizetype(0));
        QVERIFY(f.device.hasStoredCalibration(pressure));
        // A TENTH of the -0.8 delta, matching the machine.
        QVERIFY(qAbs(f.device.storedCalibration(pressure) + 0.08) < 1e-4);

        // A second write accumulates on top. This pins the DIRECTION and the
        // fraction — one write alone cannot distinguish a sign flip.
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("simulated machine stored"));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression("stored pressure calibration"));
        QVERIFY(f.device.sendCalibration(DE1::Calibration::Target::Pressure,
                                         DE1::Calibration::Command::Write, 9.0, 8.6));
        QVERIFY(qAbs(f.device.storedCalibration(pressure) + 0.12) < 1e-4);

        // A read answers with that same stored value and moves nothing.
        // CAL_DETAIL is qDebug — mechanics, not an outcome.
        QTest::ignoreMessage(QtDebugMsg, QRegularExpression("confirmed unchanged"));
        QVERIFY(f.device.readCalibration(pressure));
        QVERIFY(qAbs(f.device.storedCalibration(pressure) + 0.12) < 1e-4);
    }
#endif

    // ===== Nominal heater voltage =====

    void heaterVoltageBuckets_data() {
        QTest::addColumn<int>("raw");
        QTest::addColumn<int>("expected");

        QTest::newRow("unknown zero")     << 0    << 0;
        QTest::newRow("measured 110")     << 110  << 120;
        QTest::newRow("measured 120")     << 120  << 120;
        QTest::newRow("measured 220")     << 220  << 230;
        QTest::newRow("measured 230")     << 230  << 230;
        // Above 1000 means the machine was TOLD rather than measured.
        QTest::newRow("told 120")         << 1120 << 120;
        QTest::newRow("told 230")         << 1230 << 230;
        QTest::newRow("low edge 90")      << 90   << 120;
        QTest::newRow("high edge 150")    << 150  << 120;
        QTest::newRow("low edge 180")     << 180  << 230;
        QTest::newRow("high edge 260")    << 260  << 230;
        // Between the bands and outside them: unknown, never a guess.
        QTest::newRow("gap 165")          << 165  << 0;
        QTest::newRow("below band 42")    << 42   << 0;
        QTest::newRow("above band 400")   << 400  << 0;
    }

    void heaterVoltageBuckets() {
        QFETCH(int, raw);
        QFETCH(int, expected);
        // A NONZERO value that lands in neither band is warned about, because it
        // renders identically to "the machine reported nothing" and the two are
        // otherwise indistinguishable on screen.
        if (expected == 0 && raw != 0)
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("falls in neither band"));
        QCOMPARE(DE1Device::bucketHeaterVoltage(raw), expected);
    }

    void heaterVoltageWriteAcceptsOnlyTheTwoLegalValues_data() {
        QTest::addColumn<int>("volts");
        QTest::addColumn<bool>("accepted");

        QTest::newRow("120")        << 120  << true;
        QTest::newRow("230")        << 230  << true;
        // Refused rather than clamped: the two legal values are far apart, so a
        // caller asking for something between them is confused, not approximating.
        QTest::newRow("110")        << 110  << false;
        QTest::newRow("240")        << 240  << false;
        QTest::newRow("zero")       << 0    << false;
        QTest::newRow("told form")  << 1120 << false;
    }

    void heaterVoltageWriteAcceptsOnlyTheTwoLegalValues() {
        QFETCH(int, volts);
        QFETCH(bool, accepted);

        TestFixture f;
        if (accepted) {
            QTest::ignoreMessage(QtInfoMsg, QRegularExpression("heater voltage ="));
        } else {
            QTest::ignoreMessage(QtWarningMsg,
                QRegularExpression("heater voltage refused, expected 120 or 230"));
        }
        f.device.setHeaterVoltage(volts);

        qsizetype mmrWrites = 0;
        for (const auto& w : f.transport.writes)
            if (w.first == DE1::Characteristic::WRITE_TO_MMR) ++mmrWrites;
        QCOMPARE(mmrWrites, accepted ? qsizetype(1) : qsizetype(0));
    }

    // ===== Identifying the machine =====

    // What follows the model read is in that machine's format, so nothing but the
    // wake, which is the same on every machine, may go out before the answer.
    void settingsWaitForTheModelNumber() {
        TestFixture f;
        QSignalSpy settled(&f.device, &DE1Device::initialSettingsComplete);

        f.transport.emitConnectedSim();
        QVERIFY(f.device.awaitingModel());
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::REQUESTED_STATE).size(), qsizetype(1));
        QCOMPARE(countReadRequests(f.transport), qsizetype(1));
        QCOMPARE(f.transport.writes.size(), qsizetype(2));

        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 3);
        QVERIFY(!f.device.awaitingModel());
        QCOMPARE(settled.count(), 1);
        QVERIFY(!f.transport.registerWrites().isEmpty());
        // A DE1's samples are part of subscribeAll().
        QVERIFY(f.transport.requiredSubscribes.isEmpty());
    }

    void anUnansweredModelReadContinuesAsADe1() {
        TestFixture f;
        QSignalSpy settled(&f.device, &DE1Device::initialSettingsComplete);
        f.transport.emitConnectedSim();

        expireAndSweep(f.device);
        expireAndSweep(f.device);
        QCOMPARE(settled.count(), 0);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("read FAILED after retries: MachineModel"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Machine model unknown"));
        expireAndSweep(f.device);
        QCOMPARE(settled.count(), 1);
        QCOMPARE(f.device.model().name(), QStringLiteral("DE1"));

        // An answer after all: what was sent was in the wrong format.
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        QCOMPARE(f.device.model().name(), QStringLiteral("Bengle"));
        QCOMPARE(settled.count(), 2);
    }

    void eachMachineIsIdentifiedAfresh() {
        TestFixture f;
        const QList<QBluetoothUuid> bengleSamples{Bengle::SHOT_SAMPLE};

        f.transport.emitConnectedSim();
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        QCOMPARE(f.device.model().name(), QStringLiteral("Bengle"));
        QCOMPARE(f.transport.requiredSubscribes, bengleSamples);
        // The one line a submitted log is identified by.
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(
            "Machine info: model=Bengle, firmware=v472, model number=128, connection=Mock"));
        f.transport.answerRegister(DE1::MMR::FIRMWARE_VERSION, 472);

        f.transport.setConnectedSim(false);
        QCOMPARE(f.device.machineModel(), 0);
        f.transport.setConnectedSim(true);
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 3);
        QCOMPARE(f.device.model().name(), QStringLiteral("DE1"));
        QCOMPARE(f.transport.requiredSubscribes, bengleSamples);

        // The Bluetooth to USB switch replaces the transport without a drop.
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        f.device.disconnect();
        QCOMPARE(f.device.machineModel(), 0);
    }

    // ===== Connect-time register writes =====

    void connectWritesTheHeaterSettings() {
        namespace MMR = DE1::MMR;

        // Without a Settings object: de1app's documented defaults.
        TestFixture f;
        f.device.sendInitialSettings();
        QCOMPARE(f.transport.registerWrites(),
                 (Writes{{MMR::FAN_THRESHOLD, 60}, {MMR::PHASE1_FLOW_RATE, 20},
                         {MMR::PHASE2_FLOW_RATE, 40}, {MMR::HOT_WATER_IDLE_TEMP, 990},
                         {MMR::ESPRESSO_WARMUP_TIMEOUT, 10}, {MMR::HOT_WATER_FLOW_RATE, 10},
                         {MMR::STEAM_TWO_TAP_STOP, 1}, {MMR::STEAM_HIGHFLOW_START, 70},
                         {MMR::TANK_TEMP_THRESHOLD, 0}}));

        // A value per setting, so two swapped registers cannot both look right.
        SettingsHardware settings;
        settings.setHeaterWarmupFlow(21);
        settings.setHeaterTestFlow(42);
        settings.setHeaterIdleTemp(930);
        settings.setHeaterWarmupTimeout(13);
        settings.setHotWaterFlowRate(14);
        settings.setSteamTwoTapStop(false);
        f.device.setSettings(&settings);
        f.transport.writes.clear();
        f.device.writeHeaterTweaks(QStringLiteral("test"));
        QCOMPARE(f.transport.registerWrites(),
                 (Writes{{MMR::PHASE1_FLOW_RATE, 21}, {MMR::PHASE2_FLOW_RATE, 42},
                         {MMR::HOT_WATER_IDLE_TEMP, 930}, {MMR::ESPRESSO_WARMUP_TIMEOUT, 13},
                         {MMR::HOT_WATER_FLOW_RATE, 14}, {MMR::STEAM_TWO_TAP_STOP, 0}}));
    }

private:
    static qsizetype countCalibrationWrites(const MockTransport& t) {
        qsizetype n = 0;
        for (const auto& w : t.writes)
            if (w.first == DE1::Characteristic::CALIBRATION) ++n;
        return n;
    }

    static QByteArray lastCalibrationWrite(const MockTransport& t) {
        for (auto it = t.writes.crbegin(); it != t.writes.crend(); ++it)
            if (it->first == DE1::Characteristic::CALIBRATION) return it->second;
        return {};
    }

    // A reply as the machine sends one. `key` decides whether it carries a real
    // value (0) or is an echo of a request (anything else).
    static QByteArray calibrationReply(uint32_t key,
                                       DE1::Calibration::Command command,
                                       DE1::Calibration::Target target,
                                       double measured) {
        DE1::Calibration::Record r;
        r.writeKey = key;
        r.command  = command;
        r.target   = target;
        r.measured = measured;
        return DE1::Calibration::packRecord(r);
    }
};

QTEST_MAIN(tst_DE1DeviceMMRReads)
#include "tst_de1device_mmrreads.moc"
