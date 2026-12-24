#include <QtTest>
#include <QSignalSpy>
#include <QSettings>
#include <QRegularExpression>

#include "ble/activescale.h"
#include "ble/de1device.h"
#include "ble/scaledeviceproxy.h"
#include "ble/scales/integratedscale.h"
#include "controllers/preparationcontroller.h"
#include "controllers/shottimingcontroller.h"
#include "core/settings.h"
#include "machine/machinestate.h"
#include "machine/models/bengle/bengleregisters.h"
#include "mocks/MockScaleDevice.h"
#include "mocks/MockTransport.h"
#include "helpers/diagnosticcapture.h"

namespace {
const QString kIdleRow = QStringLiteral("client-a/idleRow");
}

class tst_PreparationController : public QObject
{
    Q_OBJECT

    // The scales as main() wires them, with nothing connected.
    struct ScalesFixture {
        MockTransport transport;
        DE1Device machine;
        MockScaleDevice flow;
        MockScaleDevice external;
        IntegratedScale builtIn{&machine};
        ScaleDeviceProxy proxy;
        ActiveScale active{flow, builtIn, proxy};
        ShotTimingController timing{&machine};
        MachineState state{&machine};

        ScalesFixture()
        {
            machine.setTransport(&transport);
            flow.mockSetConnected(true);
            state.setTimingController(&timing);
            const auto useActiveScale = [this] {
                state.setScale(proxy.target());
                timing.setScale(proxy.target());
            };
            QObject::connect(&proxy, &ScaleDeviceProxy::targetChanged, &state, useActiveScale);
            useActiveScale();
        }

        void connectMachine(uint32_t model)
        {
            transport.emitConnectedSim();
            transport.answerRegister(DE1::MMR::MACHINE_MODEL, model);
        }

        void reportState(DE1::State s, DE1::SubState sub)
        {
            emit transport.dataReceived(DE1::Characteristic::STATE_INFO,
                                        QByteArray{}.append(static_cast<char>(s))
                                                    .append(static_cast<char>(sub)));
        }

        // Every stop weight written since the last call, in the machine's 0.01 g.
        QList<quint32> stopWeights()
        {
            QList<quint32> values;
            for (const QByteArray& write : transport.writesFor(DE1::Characteristic::WRITE_TO_MMR)) {
                if (write.mid(1, 3) == QByteArray::fromHex("803864"))
                    values.append(qFromLittleEndian<quint32>(write.constData() + 4));
            }
            transport.clearWrites();
            return values;
        }
    };

    struct Fixture {
        DE1Device device;
        Settings settings;
        MockScaleDevice scale;
        ScaleDeviceProxy scaleProxy;
        MachineState machine{&device};
        PreparationController preparation{&settings, &machine};
        qint64 nowMs = 100000;

        Fixture()
        {
            settings.brew()->setDoseCupTareWeight(0.0);
            settings.brew()->setMilkAutoCaptureEnabled(false);
            settings.brew()->setDoseCaptureSoundEnabled(false);
            settings.brew()->setLastSteamMilkG(0.0);
            settings.brew()->setLastSteamTimeS(0.0);
            settings.brew()->setLastSteamPitcherName(QString());
            settings.brew()->setLastSteamPourMilkG(0.0);
            while (settings.brew()->steamPitcherCount() > 0)
                settings.brew()->removeSteamPitcherPreset(0);
            device.setSimulationMode(true);
            machine.setSettings(&settings);
            machine.setScale(&scale);
            scaleProxy.setTarget(&scale);
            preparation.setScaleDeviceProxy(&scaleProxy);
            preparation.setClockForTesting([this] { return nowMs; });
            scale.mockSetConnected(true);
            device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
            settleBaseline();
        }

        void setWeight(double grams)
        {
            scale.mockSetWeight(grams);
            preparation.evaluateForTesting();
        }

        void advance(qint64 millis)
        {
            nowMs += millis;
            preparation.evaluateForTesting();
        }

        void settleBaseline()
        {
            setWeight(0.0);
            advance(1000);
        }

        // The selected pitcher's own steam rate.
        void setRate(double secondsPerGram)
        {
            // qFatal, not QVERIFY: QVERIFY in a helper returns from the helper only.
            const auto result = settings.brew()->trySetSteamPitcherSecondsPerGram(
                settings.brew()->selectedSteamPitcher(), QString(), secondsPerGram);
            if (result != SettingsBrew::PresetMutationResult::Applied
                && result != SettingsBrew::PresetMutationResult::NoChange)
                qFatal("Fixture::setRate was refused");
        }

        void addTestPitcher()
        {
            settings.brew()->tryAddSteamPitcherPreset(QStringLiteral("Test pitcher"), 20, 20, 160.0);
            settings.brew()->setSteamPitcherWeight(0, 50.0);
            settings.brew()->setSteamPitcherCalibration(0, 100.0);
            settings.brew()->setSelectedSteamCup(0);
            setRate(0.2);
            QVERIFY(settings.brew()->applySteamPitcherValues(0, 0.0)
                    == SettingsBrew::PitcherApply::Applied);
        }

        void prepareMilkCapture()
        {
            addTestPitcher();
            // What opening the idle steam row does: select steam, then offer a sample.
            QVERIFY(preparation.selectMode(QStringLiteral("steam")));
            QVERIFY(preparation.startMilkAttempt(kIdleRow));
            // Starting a new mode disarms the prior espresso baseline.
            setWeight(0.0);
            advance(1000);
        }

        void captureMilk()
        {
            setWeight(150.0); // 50 g pitcher + 100 g milk
            advance(2500);
        }
    };

private slots:
    void init()
    {
        QTest::failOnWarning();
        AppSettings store;
        store.clear();
        store.sync();
    }

    void theActiveScaleFollowsWhatIsConnected()
    {
        ScalesFixture f;
        QVERIFY(f.proxy.target() == &f.flow);
        f.connectMachine(3);
        QVERIFY(f.proxy.target() == &f.flow);
        f.transport.setConnectedSim(false);

        f.connectMachine(128);
        QVERIFY(f.proxy.target() == &f.builtIn);
        f.active.setExternal(&f.external);
        QVERIFY(f.proxy.target() == &f.builtIn);
        f.external.mockSetConnected(true);
        QVERIFY(f.proxy.target() == &f.external);
        f.external.markExpectedDisconnect();
        f.external.mockSetConnected(false);
        QVERIFY(f.proxy.target() == &f.builtIn);
        f.external.mockSetConnected(true);
        f.active.setExternal(nullptr);
        QVERIFY(f.proxy.target() == &f.builtIn);

        f.transport.setConnectedSim(false);
        QVERIFY(f.proxy.target() == &f.flow);
    }

    void theBuiltInScaleWeighsAndTaresThroughItsMachine()
    {
        ScalesFixture f;
        f.connectMachine(128);
        QSignalSpy samples(&f.proxy, &ScaleDeviceProxy::weightSampleReceived);
        // Decaid's golden packet, as in tst_shotsampledecode: 36.5 g at 1.8 g/s.
        const QByteArray packet = QByteArray::fromHex(
            "12340384028a00fa00af00b4242222602454232802480734ee109a01");
        emit f.transport.dataReceived(Bengle::SHOT_SAMPLE, packet);
        QCOMPARE(samples.count(), 1);
        QCOMPARE(samples.first().at(0).toDouble(), 36.5);
        QCOMPARE(samples.first().at(1).value<std::optional<double>>().value(), 1.8);

        // The same command twice: the second must not be skipped as an unchanged setting.
        f.transport.clearWrites();
        f.proxy.tare();
        f.proxy.tare();
        const QList<QByteArray> tares = f.transport.writesFor(DE1::Characteristic::WRITE_TO_MMR);
        QCOMPARE(tares.size(), 2);
        for (const QByteArray& tare : tares)
            QCOMPARE(tare.mid(1, 7), QByteArray::fromHex("80388c01000000"));

        f.active.setExternal(&f.external);
        f.external.mockSetConnected(true);
        emit f.transport.dataReceived(Bengle::SHOT_SAMPLE, packet);
        QCOMPARE(samples.count(), 1);
    }

    void theMachineGetsAStopWeightOnlyWhileItsOwnScaleIsInUse()
    {
        using Weights = QList<quint32>;
        ScalesFixture f;
        f.state.setTargetWeight(36.0);
        f.connectMachine(128);
        QCOMPARE(f.stopWeights(), Weights{3600});
        f.state.setTargetWeight(40.5);
        QCOMPARE(f.stopWeights(), Weights{4050});

        f.active.setExternal(&f.external);
        f.external.mockSetConnected(true);
        QCOMPARE(f.stopWeights(), Weights{0});
        // Its own memory may hold another app's value, so a connection writes the 0 again.
        f.transport.setConnectedSim(false);
        f.connectMachine(128);
        QCOMPARE(f.stopWeights(), Weights{0});
        QCOMPARE(f.state.appStopWeight(), 40.5);
        f.external.markExpectedDisconnect();
        f.external.mockSetConnected(false);
        QCOMPARE(f.stopWeights(), Weights{4050});
        QCOMPARE(f.state.appStopWeight(), 0.0);

        f.state.setTargetWeight(0.0);
        QCOMPARE(f.stopWeights(), Weights{0});
    }

    void aShotKeepsTheStopItStartedWith()
    {
        using Weights = QList<quint32>;
        ScalesFixture f;
        f.active.setExternal(&f.external);
        f.state.setTargetWeight(36.0);
        f.connectMachine(128);
        f.stopWeights();

        // MainController clears the queue as the shot starts, and the stop weight may still
        // be waiting in it.
        QObject::connect(&f.state, &MachineState::espressoCycleStarted, &f.state, [&f] {
            f.transport.pendingQueueSize = 1;
            f.machine.clearCommandQueue();
            f.transport.clearWrites();
        });
        f.reportState(DE1::State::Espresso, DE1::SubState::Heating);
        QCOMPARE(f.stopWeights(), Weights{3600});

        f.reportState(DE1::State::Espresso, DE1::SubState::Pouring);
        f.state.setTargetWeight(38.0);
        QCOMPARE(f.stopWeights(), Weights{3800});
        // A scale that arrives now would leave the shot with nobody to stop it.
        f.external.mockSetConnected(true);
        QCOMPARE(f.stopWeights(), Weights{});
        QCOMPARE(f.state.appStopWeight(), 0.0);

        f.reportState(DE1::State::Idle, DE1::SubState::Ready);
        QCOMPARE(f.stopWeights(), Weights{0});
        QCOMPARE(f.state.appStopWeight(), 38.0);
    }

    void aMachineEndedShotIsAWeightStopNearTheTarget_data()
    {
        QTest::addColumn<uint>("model");
        QTest::addColumn<double>("cupG");
        QTest::addColumn<bool>("appStops");
        QTest::addColumn<bool>("weightStop");
        QTest::newRow("machine stops at the target") << 128u << 35.0 << false << true;
        QTest::newRow("profile ends early") << 128u << 20.0 << false << false;
        QTest::newRow("app stops near the target") << 128u << 35.0 << true << false;
        QTest::newRow("machine without a scale") << 3u << 35.0 << false << false;
    }

    void aMachineEndedShotIsAWeightStopNearTheTarget()
    {
        QFETCH(uint, model);
        QFETCH(double, cupG);
        QFETCH(bool, appStops);
        QFETCH(bool, weightStop);
        ScalesFixture f;
        f.state.setTargetWeight(36.0);
        f.connectMachine(model);
        f.reportState(DE1::State::Espresso, DE1::SubState::Pouring);
        f.timing.startShot();
        f.timing.onShotSample(ShotSample{}, 9.0, 2.0, 93.0, 2, false);
        f.timing.onWeightSample(cupG, 2.0);

        // The screen's message is chosen on shotFlowEnded, so the reason must be known by then.
        std::optional<bool> atFlowEnd;
        connect(&f.state, &MachineState::shotFlowEnded, &f.state,
                [&] { atFlowEnd = f.timing.wasSawTriggered(); });
        if (appStops)
            f.machine.stopOperation();
        f.reportState(DE1::State::Espresso, DE1::SubState::Ending);
        QCOMPARE(atFlowEnd, std::optional<bool>(weightStop));
    }

    void milkDiagnosticsSummarizeSamplesAndRemoval()
    {
        Fixture f;
        f.prepareMilkCapture();
        DiagnosticCapture capture({QStringLiteral("[Steam]")});
        f.advance(1);
        f.setWeight(150.0);
        f.advance(600);
        f.setWeight(150.2);
        QCOMPARE(capture.lines().filter(QStringLiteral("Milk captured")).size(), 0);
        f.advance(400);
        const auto captured = capture.lines().filter(QStringLiteral("Milk captured"));
        QCOMPARE(captured.size(), 1);
        QVERIFY(captured.first().contains(QStringLiteral("scaleSample=150.2 captureRaw=150.2")));
        QVERIFY(captured.first().contains(QStringLiteral("samples=2 windowMs=1000 ageMs=400 range=150.0..150.2")));
        QVERIFY(captured.first().contains(QStringLiteral("tareBaseline=0 tareNow=0")));
        f.setWeight(0.0);
        f.advance(1000);
        const auto unloaded = capture.lines().filter(QStringLiteral("Milk unloaded settled"));
        QCOMPARE(unloaded.size(), 1);
        QVERIFY(unloaded.first().contains(QStringLiteral("captureRaw=0.0 zero=0.0")));
        f.advance(1000);
        QCOMPARE(capture.lines().filter(QStringLiteral("Milk unloaded settled")).size(), 1);
    }

    void milkRejectionReportsAStaleSample()
    {
        Fixture f;
        f.prepareMilkCapture();
        DiagnosticCapture capture({QStringLiteral("[Steam]")});
        f.advance(1);
        f.setWeight(90.0); // 40 g net is below the 50 g minimum.
        f.advance(1000);
        const auto rejected = capture.lines().filter(QStringLiteral("Milk load rejected"));
        QCOMPARE(rejected.size(), 1);
        QVERIFY(rejected.first().contains(QStringLiteral("net=40.0")));
        QVERIFY(rejected.first().contains(QStringLiteral("samples=1 windowMs=1000 ageMs=1000 range=90.0..90.0")));
    }

    // #2462: a dose captured while the reading still moved, or measured from a stale
    // zero, must show both in the log, as must a load the capture throws away.
    void doseDiagnosticsRecordWindowZeroAndRejection()
    {
        Fixture f;
        f.settings.brew()->setDoseCupTareWeight(100.0);
        DiagnosticCapture capture({QStringLiteral("[Shot]")});
        f.setWeight(118.0);
        const auto placed = capture.lines().filter(QStringLiteral("Dose load placed"));
        QCOMPARE(placed.size(), 1);
        QVERIFY(placed.first().contains(QStringLiteral("zero=0.0 cup=100.0")));
        f.advance(1000);
        f.setWeight(118.4);
        f.advance(1500);
        const auto captured = capture.lines().filter(QStringLiteral("Dose captured"));
        QCOMPARE(captured.size(), 1);
        QVERIFY(captured.first().contains(QStringLiteral("Dose captured 18.4 g")));
        QVERIFY(captured.first().contains(QStringLiteral("samples=2 windowMs=2500 ageMs=1500 range=118.0..118.4")));
        f.setWeight(118.3);
        f.setWeight(0.0);
        const auto removed = capture.lines().filter(QStringLiteral("Dose load removed"));
        QCOMPARE(removed.size(), 1);
        QVERIFY(removed.first().contains(QStringLiteral("after net=18.3")));
        f.advance(1000);
        f.setWeight(20.0); // grounds weighed without the 100 g cup
        f.advance(2500);
        const auto rejected = capture.lines().filter(QStringLiteral("Dose load rejected"));
        QCOMPARE(rejected.size(), 1);
        QVERIFY(rejected.first().contains(QStringLiteral("net=-80.0 outside 5.0-45.0 g")));
    }

    void modeSelectionDoesNotStartMachineAndOperatingRejectsChanges()
    {
        Fixture f;
        QCOMPARE(f.machine.phase(), MachineState::Phase::Ready);
        QVERIFY(f.preparation.selectMode(QStringLiteral("steam")));
        QCOMPARE(f.preparation.mode(), QStringLiteral("steam"));
        QCOMPARE(f.machine.phase(), MachineState::Phase::Ready);
        QVERIFY(f.preparation.selectMode(QStringLiteral("espresso")));
        QCOMPARE(f.preparation.mode(), QStringLiteral("espresso"));
        QVERIFY(f.preparation.selectMode(QStringLiteral("steam")));

        f.device.setSimulatedState(DE1::State::Espresso, DE1::SubState::Preinfusion);
        QCOMPARE(f.machine.phase(), MachineState::Phase::Preinfusion);
        QVERIFY(!f.preparation.selectMode(QStringLiteral("steam")));
        QTRY_COMPARE(f.preparation.mode(), QStringLiteral("espresso"));
    }

    void beanCaptureWritesDoseOnly()
    {
        Fixture f;
        f.settings.brew()->setDoseCaptureSoundEnabled(true);
        f.settings.brew()->setDoseCupTareWeight(100.0);
        const double oldTare = f.settings.brew()->doseCupTareWeight();
        QSignalSpy ding(&f.preparation, &PreparationController::captureDingRequested);
        f.setWeight(oldTare + 18.0);
        f.advance(2500);
        QCOMPARE(f.settings.dye()->dyeBeanWeight(), 18.0);
        QCOMPARE(f.settings.brew()->doseCupTareWeight(), oldTare);
        QCOMPARE(f.preparation.snapshot().lastBeanGrams, 18.0);
        QCOMPARE(ding.count(), 1);
    }

    void lockedMilkCaptureAppliesScaledSteamSettings()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.settings.brew()->setDoseCaptureSoundEnabled(true);
        QSignalSpy apply(&f.preparation, &PreparationController::applySteamSettingsRequested);
        QSignalSpy ding(&f.preparation, &PreparationController::captureDingRequested);
        f.captureMilk();
        QCOMPARE(f.preparation.snapshot().lastMilkGrams, 100.0);
        QVERIFY(f.preparation.snapshot().milkCaptureSequence == 1);
        QCOMPARE(apply.count(), 1);
        QVERIFY(f.settings.brew()->steamTimeout() > 0);
        QCOMPARE(ding.count(), 1);
    }

    void unlockedMilkCaptureDoesNotChangeMachineTimeout()
    {
        Fixture f;
        f.prepareMilkCapture();
        QVERIFY(f.preparation.setMilkTimeLocked(false));
        const int timeout = f.settings.brew()->steamTimeout();
        QSignalSpy apply(&f.preparation, &PreparationController::applySteamSettingsRequested);
        f.captureMilk();
        QCOMPARE(f.preparation.snapshot().lastMilkGrams, 100.0);
        QCOMPARE(f.settings.brew()->steamTimeout(), timeout);
        QCOMPARE(apply.count(), 0);
    }

    // The plan does not change until a new capture: offering and withdrawing keep
    // the earlier one.
    void withdrawnOfferKeepsEarlierCaptureAndStopsCapture()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        QVERIFY(f.preparation.cancelMilkAttempt(kIdleRow));
        f.settleBaseline();

        QVERIFY(f.preparation.startMilkAttempt(kIdleRow));
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        // Set down and lifted before it settles: this offer has captured nothing.
        f.setWeight(150.0);
        f.setWeight(0.0);
        QVERIFY(f.preparation.milkAttemptOpen());
        QVERIFY(f.preparation.cancelMilkAttempt(kIdleRow));
        QVERIFY(!f.preparation.milk()->active());
        f.setWeight(170.0);
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
    }

    // Tapping the review button again, or another idle pill, cycles the pitcher
    // within the same offer. The old capture was the other pitcher's net.
    void pitcherChangeKeepsAttemptOpenAndScaleBaseline_data()
    {
        QTest::addColumn<double>("secondEmptyG");
        QTest::addColumn<bool>("liftedBetween");
        QTest::newRow("stays-on-scale") << 40.0 << false;
        // Two presets for one pitcher: the net does not move, and it is still weighed.
        QTest::newRow("same-empty-weight") << 50.0 << false;
        // The first pitcher's capture must not make its lift end the offer.
        QTest::newRow("swapped-for-the-other-pitcher") << 40.0 << true;
    }

    void pitcherChangeKeepsAttemptOpenAndScaleBaseline()
    {
        QFETCH(double, secondEmptyG);
        QFETCH(bool, liftedBetween);
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        QVERIFY(f.preparation.startMilkAttempt(kIdleRow));
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        f.settings.brew()->tryAddSteamPitcherPreset(QStringLiteral("Second pitcher"), 20, 20, 160.0);
        f.settings.brew()->setSteamPitcherWeight(1, secondEmptyG);
        f.settings.brew()->setSelectedSteamCup(1);
        QVERIFY(f.preparation.milkAttemptOpen());
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 0.0);
        if (liftedBetween) {
            f.setWeight(0.0);
            QVERIFY(f.preparation.milkAttemptOpen());
            f.setWeight(150.0);
        }
        // The prior 150 g sample remains a real load over the original zero
        // baseline; changing the cup tare must not adopt it as a new baseline.
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 2);
        QCOMPARE(f.preparation.snapshot().lastMilkGrams, 150.0 - secondEmptyG);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 150.0 - secondEmptyG);
        f.setWeight(0.0);
        QVERIFY(!f.preparation.milkAttemptOpen());
    }

    // Field log, 2026-11-01/02: after a steam the mode stayed "steam", and the
    // espresso cup set down next was captured as 206.8 g / 211.8 g of milk,
    // rewriting the next steam's time. Only an offered sample may be taken.
    void milkIsCapturedOnlyWhileOffered()
    {
        Fixture f;
        f.addTestPitcher();
        QVERIFY(f.preparation.selectMode(QStringLiteral("steam")));
        f.setWeight(400.0);
        f.advance(5000);
        QVERIFY(!f.preparation.milk()->active());
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 0);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), f.settings.brew()->steamTimeout());

        f.settleBaseline();
        QVERIFY(f.preparation.startMilkAttempt(kIdleRow));
        f.captureMilk();
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
        f.setWeight(0.0);
        QVERIFY(!f.preparation.milkAttemptOpen());
        f.advance(1000);
        f.setWeight(400.0);
        f.advance(5000);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);

        // phaseChanged is queued behind the getter, so wait for each delivery.
        QSignalSpy phaseChanged(&f.machine, &MachineState::phaseChanged);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_VERIFY(phaseChanged.count() > 0);
        const qsizetype steamChanges = phaseChanged.count();
        f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
        QTRY_VERIFY(phaseChanged.count() > steamChanges);
        QCOMPARE(f.machine.phase(), MachineState::Phase::Ready);
        QCOMPARE(f.preparation.mode(), QStringLiteral("steam"));
        f.setWeight(0.0);
        f.advance(1000);
        f.setWeight(400.0);
        f.advance(5000);
        QVERIFY(!f.preparation.milk()->active());
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), f.settings.brew()->steamTimeout());
    }

    // #2058: milk poured with the pitcher on the scale. A pause mid-pour captures, and
    // the rest of the pour has to replace that capture rather than be ignored.
    void toppedUpMilkReplacesTheCaptureUntilThePitcherIsLifted()
    {
        Fixture f;
        f.prepareMilkCapture();
        QSignalSpy apply(&f.preparation, &PreparationController::applySteamSettingsRequested);
        f.captureMilk();
        const int firstTimeout = f.settings.brew()->steamTimeout();
        QVERIFY(f.preparation.milkAttemptOpen());

        f.setWeight(200.0); // topped up to 150 g of milk
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 2);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 150.0);
        QCOMPARE(apply.count(), 2);
        QVERIFY(f.settings.brew()->steamTimeout() > firstTimeout);

        // Within 2 g of the capture is the same milk.
        f.setWeight(201.5);
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 2);

        // After a manual +/-5, a top-up is weighed but does not re-time.
        QVERIFY(f.preparation.setMilkTimeLocked(false));
        f.setWeight(205.0);
        f.advance(2500);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 155.0);
        QCOMPARE(apply.count(), 2);

        f.setWeight(0.0);
        QVERIFY(!f.preparation.milkAttemptOpen());
        QVERIFY(!f.preparation.milk()->active());
    }

    // A tare resets the detector with the pitcher still on, so the detector never sees
    // the lift; the cup set down afterwards must still not be taken for milk.
    void liftAfterATareStillEndsTheOffer()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        emit f.machine.tareCompleted();
        f.setWeight(0.0); // tared with the pitcher on
        f.advance(1000);
        QVERIFY(f.preparation.milkAttemptOpen());

        // A top-up now would be weighed from the pitcher-on zero: 120 g read as 70 g.
        f.setWeight(120.0);
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        f.setWeight(0.0);

        // The detector sees no load to lose here, so only the raw lift can clear a +/-5.
        QVERIFY(f.preparation.setMilkTimeLocked(false));
        f.setWeight(-150.0); // lifted
        QVERIFY(!f.preparation.milkAttemptOpen());
        QVERIFY(f.preparation.milkTimeLocked());
        f.advance(1000);
        f.setWeight(0.0);
        f.advance(5000);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
    }

    // The host holds one attempt for every surface and client that offered it.
    void milkOfferIsHeldPerOwnerAndReleasedWithItsClient()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        QVERIFY(f.preparation.startMilkAttempt(kIdleRow));
        QVERIFY(f.preparation.startMilkAttempt(QStringLiteral("client-b/review")));
        QVERIFY(f.preparation.cancelMilkAttempt(QStringLiteral("client-a/idlePopup")));
        QVERIFY(f.preparation.milkAttemptOpen());
        QVERIFY(f.preparation.cancelMilkAttempt(kIdleRow));
        QVERIFY(f.preparation.milkAttemptOpen());

        // A browser that closes cannot withdraw; its session close does.
        f.preparation.releaseMilkClient(QStringLiteral("client-a"));
        QVERIFY(f.preparation.milkAttemptOpen());
        f.preparation.releaseMilkClient(QStringLiteral("client-b"));
        QVERIFY(!f.preparation.milkAttemptOpen());
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
    }

    void offeredSampleNeedsWeightTimedPitcherWithEmptyWeight_data()
    {
        QTest::addColumn<QString>("missing");
        QTest::newRow("weight-timed-steaming-off") << QStringLiteral("toggle");
        QTest::newRow("no-empty-pitcher-weight") << QStringLiteral("weight");
    }

    void offeredSampleNeedsWeightTimedPitcherWithEmptyWeight()
    {
        QFETCH(QString, missing);
        Fixture f;
        f.prepareMilkCapture();
        if (missing == QLatin1String("toggle"))
            f.settings.brew()->setMilkAutoCaptureEnabled(false);
        else
            f.settings.brew()->setSteamPitcherWeight(0, 0.0);
        f.captureMilk();
        QVERIFY(f.preparation.milkAttemptOpen());
        QVERIFY(!f.preparation.milk()->active());
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 0);
    }

    void disconnectDoesNotRelockManualSteamTime()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.settings.brew()->setMilkAutoCaptureEnabled(true);
        f.setWeight(150.0);
        f.advance(2500);
        QVERIFY(f.preparation.snapshot().milk.loadPresent);
        QVERIFY(f.preparation.setMilkTimeLocked(false));

        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(QStringLiteral(".*MockScale DISCONNECTED.*")));
        f.scale.mockSetConnected(false);
        QVERIFY(!f.preparation.milkTimeLocked());
        // A dropout is not a lift: the pitcher is still there to be topped up.
        QVERIFY(f.preparation.milkAttemptOpen());
    }

    void connectedFiniteRemovalSampleRelocksManualSteamTime_data()
    {
        QTest::addColumn<bool>("offered");
        QTest::newRow("after-the-sample") << true;
        QTest::newRow("never-offered") << false;
    }

    void connectedFiniteRemovalSampleRelocksManualSteamTime()
    {
        QFETCH(bool, offered);
        Fixture f;
        if (offered) {
            f.prepareMilkCapture();
        } else {
            f.addTestPitcher();
            QVERIFY(f.preparation.selectMode(QStringLiteral("steam")));
        }
        f.setWeight(150.0);
        f.advance(2500);
        QVERIFY(f.preparation.snapshot().milk.loadPresent);
        QCOMPARE(f.preparation.milkAttemptOpen(), offered);
        QVERIFY(f.preparation.setMilkTimeLocked(false));

        f.setWeight(0.0);
        QVERIFY(f.preparation.milkTimeLocked());
        QVERIFY(!f.preparation.milkAttemptOpen());
    }

    void steamEndClearsTransientMilkAndLearnsElapsedPair()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        double observedSteamElapsed = 0.0;
        connect(&f.machine, &MachineState::shotTimeChanged, &f.machine, [&f, &observedSteamElapsed] {
            observedSteamElapsed = f.machine.shotTime();
        });
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_VERIFY(!f.preparation.milk()->active());
        // Wait for the machine's own elapsed-time signal, not a fixed wall-clock
        // sleep. PreparationController consumes the same signal before this observer.
        QTRY_VERIFY(observedSteamElapsed >= 1.0);
        QSignalSpy preparationChanges(&f.preparation, &PreparationState::changed);
        emit f.machine.shotTimeChanged();
        QCOMPARE(preparationChanges.size(), 0);
        f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
        QTRY_COMPARE(f.preparation.sessionMeasuredMilkG(), 0.0);
        QVERIFY(!f.preparation.milkAttemptOpen());
        QCOMPARE(f.settings.brew()->lastSteamMilkG(), 100.0);
        QVERIFY(f.settings.brew()->lastSteamTimeS() >= 1.0);
        QCOMPARE(f.settings.brew()->lastSteamPitcherName(), QStringLiteral("Test pitcher"));
        QCOMPARE(f.settings.brew()->lastSteamPourMilkG(), 100.0);
        QVERIFY(f.preparation.milkTimeLocked());
        QVERIFY(f.preparation.steamPourRecorded());

        // An unweighed steam leaves the old pour in settings, but not as this steam's.
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_VERIFY(!f.preparation.steamPourRecorded());
        f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
        QTRY_VERIFY(f.machine.phase() != MachineState::Phase::Steaming);
        QVERIFY(!f.preparation.steamPourRecorded());
        QCOMPARE(f.settings.brew()->lastSteamPourMilkG(), 100.0);
    }

    void steamStartUsesCapturedMilkOnce()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);

        // A reading that never settles is not measured as milk.
        f.setWeight(160.0); // 110 g net
        f.setWeight(0.0); // Pitcher lifted; scale stays connected.
        f.preparation.evaluateForTesting();
        f.setRate(0.3);

        QSignalSpy immediate(&f.preparation,
                              &PreparationController::steamTimeoutImmediateRequested);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_COMPARE(immediate.count(), 1);
        QCOMPARE(f.settings.brew()->steamTimeout(), 30);
        QCOMPARE(immediate.count(), 1);
        QCOMPARE(immediate.first().at(0).toInt(), 30);
        QVERIFY(f.preparation.steamTimeoutScaled());

        // Re-evaluation while the same operation remains active cannot reapply it.
        f.preparation.evaluateForTesting();
        QCOMPARE(immediate.count(), 1);
    }

    void anOperationEndsTheOffer_data()
    {
        QTest::addColumn<int>("state");
        QTest::addColumn<int>("subState");
        QTest::addColumn<bool>("backToReady");
        QTest::addColumn<QString>("mode");
        QTest::addColumn<bool>("offerKept");
        QTest::newRow("espresso") << int(DE1::State::Espresso) << int(DE1::SubState::Preinfusion)
                                  << false << QStringLiteral("espresso") << false;
        QTest::newRow("steam-ended") << int(DE1::State::Steam) << int(DE1::SubState::Steaming)
                                     << true << QStringLiteral("steam") << false;
        QTest::newRow("descale-ended") << int(DE1::State::Descale) << int(DE1::SubState::Steaming)
                                       << true << QStringLiteral("steam") << false;
        // A purge readies the steam the Steam row is still offering for.
        QTest::newRow("purge-keeps-the-offer") << int(DE1::State::SteamRinse)
                                               << int(DE1::SubState::Steaming)
                                               << true << QStringLiteral("steam") << true;
    }

    void anOperationEndsTheOffer()
    {
        QFETCH(int, state);
        QFETCH(int, subState);
        QFETCH(bool, backToReady);
        QFETCH(QString, mode);
        QFETCH(bool, offerKept);
        Fixture f;
        f.prepareMilkCapture();

        QSignalSpy phaseChanged(&f.machine, &MachineState::phaseChanged);
        f.device.setSimulatedState(static_cast<DE1::State>(state), static_cast<DE1::SubState>(subState));
        QTRY_VERIFY(phaseChanged.count() > 0);
        QCOMPARE(f.preparation.milkAttemptOpen(), offerKept);
        if (backToReady) {
            const qsizetype operationChanges = phaseChanged.count();
            f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
            QTRY_VERIFY(phaseChanged.count() > operationChanges);
        }
        QCOMPARE(f.preparation.mode(), mode);
        QCOMPARE(f.preparation.milkAttemptOpen(), offerKept);
        f.captureMilk();
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, offerKept ? 1 : 0);
    }

    // A capture that cannot scale the time still says what it had to work with.
    // Rate 0 BEFORE the capture: an uncalibrated pitcher must still be weighed,
    // or its pour could never calibrate it.
    void steamStartFallbackLogsItsInputs()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.setRate(0.0);
        f.captureMilk();
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
            "Steam start: preset duration \\d+ s, not scaled: pitcher has no steam seconds-per-gram rate "
            "\\[milk=100\\.0 g weight-timed=on pitcher-rate=0 s/g pitcher=Test pitcher empty=50\\.0 g\\]")));
        QSignalSpy phaseChanged(&f.machine, &MachineState::phaseChanged);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_VERIFY(phaseChanged.count() > 0);
    }

    // The capture is held in memory only, so its scaled time must not outlive it.
    void restartRestoresThePitchersSteamTime()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.setRate(0.27);
        f.captureMilk();
        QCOMPARE(f.settings.brew()->steamTimeout(), 27); // 100 g x 0.27 s/g; the preset is 20 s

        PreparationController restarted(&f.settings, &f.machine);
        QCOMPARE(restarted.sessionMeasuredMilkG(), 0.0);
        QCOMPARE(f.settings.brew()->steamTimeout(), 20);
    }

    // The new scale's reading before its first sample can be the old scale's.
    void scaleTargetChangeWaitsForTheNewScalesFirstSample()
    {
        Fixture f;
        f.prepareMilkCapture();
        QVERIFY(f.preparation.milk()->active());

        MockScaleDevice nextScale;
        nextScale.mockSetConnected(true);
        nextScale.mockSetWeight(160.0);
        f.machine.setScale(&nextScale);
        f.scaleProxy.setTarget(&nextScale);
        f.advance(2500);
        QVERIFY(!f.preparation.milk()->active());
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 0);

        nextScale.mockSetWeight(160.0);
        QVERIFY(f.preparation.milk()->active());
    }

    void steamStartPreservesManualTimeout()
    {
        Fixture f;
        f.prepareMilkCapture();
        QVERIFY(f.preparation.setMilkTimeLocked(false));
        f.settings.brew()->setSteamTimeout(47);

        QSignalSpy immediate(&f.preparation,
                              &PreparationController::steamTimeoutImmediateRequested);
        QSignalSpy phaseChanged(&f.machine, &MachineState::phaseChanged);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_VERIFY(phaseChanged.count() > 0);
        QCOMPARE(f.settings.brew()->steamTimeout(), 47);
        QCOMPARE(immediate.count(), 0);
    }

    void plannedSteamDurationMatchesTheActualStart_data()
    {
        QTest::addColumn<QString>("milkState");
        QTest::addColumn<int>("expectedSeconds");
        QTest::addColumn<bool>("scaled");
        QTest::newRow("historical-milk-is-not-current") << QStringLiteral("historical") << 65 << false;
        QTest::newRow("manual-time-with-load-on-scale") << QStringLiteral("manual") << 65 << false;
        QTest::newRow("weight-timing-disabled") << QStringLiteral("disabled") << 65 << false;
        QTest::newRow("unsettled-load-does-not-replace-capture") << QStringLiteral("resting") << 27 << true;
        QTest::newRow("captured-after-lift") << QStringLiteral("captured") << 27 << true;
        QTest::newRow("reselect-same-pitcher-keeps-capture") << QStringLiteral("reselect") << 27 << true;
        QTest::newRow("steam-mode-round-trip-keeps-capture") << QStringLiteral("modeRoundTrip") << 27 << true;
        QTest::newRow("select-other-pitcher-clears-capture") << QStringLiteral("otherPitcher") << 65 << false;
        QTest::newRow("lifted-before-it-settled") << QStringLiteral("liftedUncaptured") << 65 << false;
        QTest::newRow("cup-resting-at-start") << QStringLiteral("restingUncaptured") << 65 << false;
    }

    void plannedSteamDurationMatchesTheActualStart()
    {
        QFETCH(QString, milkState);
        QFETCH(int, expectedSeconds);
        QFETCH(bool, scaled);
        Fixture f;
        f.prepareMilkCapture();
        f.settings.brew()->setMilkAutoCaptureEnabled(true);
        f.setRate(0.27);
        f.settings.brew()->setLastSteamMilkG(220.91);
        const QStringList capturedFirst{QStringLiteral("resting"), QStringLiteral("captured"),
            QStringLiteral("reselect"), QStringLiteral("modeRoundTrip"), QStringLiteral("otherPitcher")};
        if (capturedFirst.contains(milkState)) {
            f.captureMilk();
            QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
        }
        if (milkState == QLatin1String("manual")) {
            QVERIFY(f.preparation.setMilkTimeLocked(false));
            f.setWeight(150.0);
        } else if (milkState == QLatin1String("disabled")) {
            f.settings.brew()->setMilkAutoCaptureEnabled(false);
            f.setWeight(150.0);
        } else if (milkState == QLatin1String("resting") || milkState == QLatin1String("restingUncaptured")) {
            f.setWeight(200.0); // 150 g on the scale, not captured
        } else if (milkState == QLatin1String("captured") || milkState == QLatin1String("liftedUncaptured")) {
            f.setWeight(160.0); // 110 g on the scale, then the pitcher is lifted
            f.setWeight(0.0);
        } else if (milkState == QLatin1String("reselect")) {
            f.settings.brew()->setSelectedSteamCup(0);
        } else if (milkState == QLatin1String("modeRoundTrip")) {
            f.setWeight(0.0);
            QVERIFY(f.preparation.selectMode(QStringLiteral("espresso")));
            QVERIFY(f.preparation.selectMode(QStringLiteral("steam")));
        } else if (milkState == QLatin1String("otherPitcher")) {
            // The pitcher still on the scale has not settled as the new one.
            f.settings.brew()->tryAddSteamPitcherPreset(QStringLiteral("Second pitcher"), 20, 20, 160.0);
            f.settings.brew()->setSteamPitcherWeight(1, 40.0);
            f.settings.brew()->setSelectedSteamCup(1);
        }
        f.settings.brew()->setSteamTimeout(65);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), expectedSeconds);
        const auto* brew = f.settings.brew();
        const auto cachedPitcher = brew->getSteamPitcherPreset(brew->selectedSteamPitcher());
        QCOMPARE(f.preparation.plannedSteamDurationSec(cachedPitcher,
            brew->milkAutoCaptureEnabled(), brew->steamTimeout()),
            expectedSeconds);
        QSignalSpy immediate(&f.preparation, &PreparationController::steamTimeoutImmediateRequested);
        QSignalSpy started(&f.machine, &MachineState::shotStarted);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        // updatePhase changes its getter immediately, then queues phaseChanged
        // and shotStarted. Wait through that delivery so preparation has run its
        // actual start handler, including cases that do not change the timeout.
        QTRY_COMPARE(started.count(), 1);
        QCOMPARE(f.machine.phase(), MachineState::Phase::Steaming);
        QCOMPARE(f.settings.brew()->steamTimeout(), expectedSeconds);
        QCOMPARE(immediate.count(), scaled ? 1 : 0);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), expectedSeconds);
        // Once running, later milk/rate changes must not advertise a different
        // duration from the timeout actually controlling this operation.
        f.setRate(0.5);
        f.setWeight(250.0);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), expectedSeconds);
        f.settings.brew()->setSteamTimeout(70);
        QCOMPARE(f.preparation.plannedSteamDurationSec(), 70);
        QCOMPARE(f.preparation.plannedSteamDurationSec(cachedPitcher,
            brew->milkAutoCaptureEnabled(), 70), 70);
    }

    // #2058: the scale reads -450 g empty because nothing tares it, and the pitcher
    // (50 g + 100 g milk) is already on it when the sample is offered.
    void pitcherPlacedBeforeArmingIsMeasuredFromTheEmptyReading()
    {
        Fixture f;
        f.addTestPitcher();
        f.settings.brew()->setMilkAutoCaptureEnabled(true);
        f.setWeight(-450.0);
        f.advance(1000);
        f.setWeight(-300.0);
        f.advance(5000);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 0);

        QVERIFY(f.preparation.startMilkAttempt(QStringLiteral("client-a/review")));
        QVERIFY(f.preparation.milk()->active());
        QCOMPARE(f.preparation.milk()->virtualZero(), -450.0);
        QCOMPARE(f.preparation.milkScaleLoadG(), 150.0);
        f.advance(2500);
        QCOMPARE(f.preparation.snapshot().milkCaptureSequence, 1);
        QCOMPARE(f.preparation.snapshot().lastMilkGrams, 100.0);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 100.0);
    }

    void steamEndRestoresSelectedPresetAndReleasesPermissionOnce()
    {
        Fixture f;
        f.prepareMilkCapture();
        f.captureMilk();
        QSignalSpy ended(&f.preparation,
                         &PreparationController::steamSessionEndedRequested);
        QSignalSpy immediate(&f.preparation,
                             &PreparationController::steamTimeoutImmediateRequested);
        f.device.setSimulatedState(DE1::State::Steam, DE1::SubState::Steaming);
        QTRY_COMPARE(immediate.count(), 1);

        f.settings.brew()->setSteamTimeout(77);
        f.settings.brew()->setSteamFlow(88);
        f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
        QTRY_COMPARE(ended.count(), 1);

        QCOMPARE(f.settings.brew()->steamTimeout(), 20);
        QCOMPARE(f.settings.brew()->steamFlow(), 20);
        QCOMPARE(ended.count(), 1);
        QCOMPARE(f.preparation.sessionMeasuredMilkG(), 0.0);
        QVERIFY(!f.preparation.steamTimeoutScaled());
        QVERIFY(f.preparation.milkTimeLocked());

        // Further idle updates do not release this same session a second time.
        f.preparation.evaluateForTesting();
        QCOMPARE(ended.count(), 1);
    }
};

QTEST_MAIN(tst_PreparationController)
#include "tst_preparationcontroller.moc"
