// DE1Simulator frame stepping.
//
// The simulator drives every shot pulled without a machine attached, so a fault
// here reads as a fault in the profile. That is how this was found: an A-Flow
// shot poured its entire yield through `Flow Start` at the pour flow rate and
// never reached `Flow Extraction`, which looked like a profile-editor bug and was
// not — the profile was correct and matched the plugin exactly.
//
// The cause was `frameTime >= frame.seconds && frame.seconds > 0`: a zero-length
// frame never timed out, so it ran forever. **A zero-length frame is a DISABLED
// frame.** Both upstream plugins say "this step is off" that way, and Decenza
// reads them back the same way — `rampDownEnabled` and `secondFillEnabled` are
// literally `frame.seconds > 0`.
//
// It hid because a disabled frame usually also carries an exit condition, which
// advanced past it within a tick. Only `Flow Start` — disabled with `exit_if
// false` — had nothing else to end it.

#include <QtTest>
#include <QSignalSpy>

#include "../src/simulator/de1simulator.h"
#include "../src/ble/de1device.h"
#include "../src/machine/features/cupwarmer.h"
#include "../src/machine/features/pistonpurge.h"
#include "../src/machine/features/scalecalibration.h"
#include "../src/simulator/simulatedbengle.h"
#include "../src/machine/models/machinemodels.h"
#include "../src/profile/profile.h"
#include "../src/profile/profileframe.h"

namespace {

// Durations are deliberately short: the simulator runs on a 100 ms wall-clock
// tick, so frame lengths are real seconds and a leisurely fixture makes a slow
// test. Nothing here depends on the values being realistic.
ProfileFrame frame(const QString& name, double seconds, double flow = 2.0) {
    ProfileFrame f;
    f.name = name;
    f.seconds = seconds;
    f.flow = flow;
    f.pressure = 6.0;
    f.pump = QStringLiteral("flow");
    f.temperature = 93.0;
    f.transition = QStringLiteral("fast");
    f.volume = 0.0;       // no volume exit — the length is the only thing under test
    f.exitIf = false;     // and no exit condition, which is the case that hid the bug
    return f;
}

Profile profileOf(const QList<ProfileFrame>& frames) {
    Profile p;
    p.setTitle(QStringLiteral("Simulator Frame Test"));
    p.setSteps(frames);
    p.setTargetWeight(0.0);   // never stop on weight; let the frames run out
    p.setTargetVolume(0.0);
    return p;
}

// Run the simulator forward once, collecting the frame numbers it reports.
//
// Stops as soon as the last frame is seen — waiting for the shot to finish adds
// the whole ending phase and tells us nothing more. The wall-clock bound is not
// belt-and-braces: a frame that never expires is the exact failure under test,
// and without the bound that failure is a hung suite rather than a red test.
QList<int> framesVisited(const Profile& profile, int maxMs = 20000) {
    DE1Simulator sim;
    sim.setPreheatSecondsForTesting(0.1);
    sim.setProfile(profile);

    const int lastFrame = int(profile.steps().size()) - 1;
    QList<int> visited;
    QObject::connect(&sim, &DE1Simulator::shotSampleReceived,
                     [&visited](const ShotSample& s) {
                         if (visited.isEmpty() || visited.last() != s.frameNumber)
                             visited << s.frameNumber;
                     });

    sim.startEspresso();
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < maxMs && sim.isRunning() && !visited.contains(lastFrame))
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    sim.stop();
    return visited;
}

QString describe(const QList<int>& visited) {
    QStringList s;
    for (int f : visited) s << QString::number(f);
    return s.join(QStringLiteral(" -> "));
}

// The app's side and the simulated machine, wired as main.cpp does.
struct SimulatedMachine {
    static constexpr int kBengle = 128;

    DE1Device device;
    DE1Simulator sim;
    ShotSample last;

    SimulatedMachine() {
        device.setSimulationMode(true);
        device.setSimulator(&sim);
        const auto follow = [this] { device.setSimulatedState(sim.state(), sim.subState()); };
        QObject::connect(&sim, &DE1Simulator::stateChanged, &device, follow);
        QObject::connect(&sim, &DE1Simulator::subStateChanged, &device, follow);
        QObject::connect(&sim, &DE1Simulator::shotSampleReceived,
                         &device, &DE1Device::emitSimulatedShotSample);
        QObject::connect(&device, &DE1Device::shotSampleReceived,
                         [this](const ShotSample& sample) { last = sample; });
        sim.setPreheatSecondsForTesting(0.1);
    }
};

} // namespace

class tst_De1Simulator : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    // Firmware 1359 accepts an untapped HotWater only straight after an espresso
    // returns to Idle. The 5 s expiry needs a clock and is left to the live check.
    void unattendedHotWaterOnlyRightAfterAnEspresso() {
        DE1Simulator sim;
        sim.wakeUp();
        QVERIFY(!sim.acceptsUnattendedStart(DE1::State::HotWater));

        sim.startEspresso();
        sim.stop();
        QVERIFY(sim.acceptsUnattendedStart(DE1::State::HotWater));
        QVERIFY(!sim.acceptsUnattendedStart(DE1::State::Espresso));

        QList<ShotSample> waterSamples;
        connect(&sim, &DE1Simulator::shotSampleReceived, this,
                [&waterSamples](const ShotSample& sample) { waterSamples.append(sample); });
        sim.startHotWater();
        // The host integrates these samples when no physical scale is present.
        QTRY_VERIFY(waterSamples.size() >= 2);
        QVERIFY(waterSamples.first().groupFlow > 0);
        QVERIFY(waterSamples.last().timer > waterSamples.first().timer);
        sim.stop();
        QVERIFY(!sim.acceptsUnattendedStart(DE1::State::HotWater));
    }

    // The firmware ends a purge itself: nothing asks the simulator for Idle.
    void steamPurgeEndsByItself() {
        DE1Simulator sim;
        sim.wakeUp();
        sim.setSteamPurgeSecondsForTesting(0.2);
        sim.startSteamPurge();
        QCOMPARE(sim.state(), DE1::State::SteamRinse);
        QTRY_COMPARE(sim.state(), DE1::State::Idle);
    }

    void choosingAModelChangesTheMachineAtOnce() {
        SimulatedMachine m;
        QVERIFY(m.device.firmwareVersion().contains(QStringLiteral("model=DE1PRO")));
        QCOMPARE(m.sim.state(), m.device.state());  // else a plate stays cold on a machine shown as idle

        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        QVERIFY(m.device.model().integratedScale());
        QVERIFY(m.device.firmwareVersion().contains(QStringLiteral("model=Bengle")));
        QVERIFY(m.last.weight);
        QVERIFY(!m.last.milkTemperature);

        m.sim.setMilkProbe(true);
        QVERIFY(m.device.canStopAtMilkTemperature());

        m.device.setSimulatedModel(4);
        QVERIFY(!m.device.model().integratedScale());
        QVERIFY(m.device.firmwareVersion().contains(QStringLiteral("model=DE1XL")));
        QVERIFY(!m.last.weight);
        QVERIFY(!m.last.milkTemperature);
        QVERIFY(!m.device.canStopAtMilkTemperature());
    }

    // The simulated Bengle undoes the register scaling with its own numbers, so another register
    // or another scale ends the shot at another weight or not at all.
    void aBengleEndsTheShotAtTheWeightItWasSent() {
        SimulatedMachine m;
        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        m.device.setIntegratedScaleStopWeight(5.0);
        m.sim.setProfile(profileOf({frame(QStringLiteral("Pour"), 60.0, 6.0)}));
        m.sim.startEspresso();
        QTRY_COMPARE_WITH_TIMEOUT(m.sim.subState(), DE1::SubState::Ending, 20000);
        m.sim.publishSample();
        QVERIFY2(*m.last.weight >= 5.0 && *m.last.weight < 7.0,
                 qPrintable(QString::number(*m.last.weight)));

        m.sim.stop();
        m.device.tareIntegratedScale();
        QCOMPARE(*m.last.weight, 0.0);
    }

    // The registers answer over the simulated connection, as a real machine's do over Bluetooth.
    void aBengleHoldsItsCupWarmerUntilItLosesPower() {
        SimulatedMachine m;
        CupWarmer warmer(&m.device);
        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        QTRY_VERIFY(warmer.state().on.has_value());
        QCOMPARE(*warmer.state().on, false);

        QSignalSpy settled(&warmer, &MachineFeature::settled);
        warmer.execute(QStringLiteral("switch"), {{QStringLiteral("on"), true}});
        QTRY_COMPARE(settled.count(), 1);
        QVERIFY(settled.at(0).at(0).toBool());
        QCOMPARE(*warmer.state().on, true);

        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        QTRY_VERIFY(warmer.state().on.has_value());
        QCOMPARE(*warmer.state().on, false);
    }

    void aBengleWarmsCupsOnlyWhileAwakeAndIdle() {
        SimulatedBengle bengle;
        const auto plate = [&bengle] { return *bengle.read(Bengle::MMR::CUP_WARMER_TEMPERATURE); };
        bengle.write(Bengle::MMR::CUP_WARMER_TARGET, 70, 0);
        bengle.write(Bengle::MMR::CUP_WARMER_ON, 1, 0);
        const uint32_t cold = plate();
        bengle.passTime(600, DE1::State::Sleep);
        QCOMPARE(plate(), cold);
        bengle.passTime(600, DE1::State::Idle);
        QCOMPARE(plate(), 700u);
    }

    // What the app sends, unpacked by the simulated machine with numbers of its own.
    void aBengleWakesAndWarmsCupsByItsSchedule() {
        SimulatedBengle bengle;
        const auto send = [&bengle](const QList<RegisterWrite>& writes) {
            for (const RegisterWrite& write : writes) bengle.write(write.address, write.value, 0);
        };
        const auto warming = [&bengle] { return *bengle.read(Bengle::MMR::WARM_AHEAD_HEATING) != 0; };
        const auto pass = [&bengle](int minutes, int seconds = 0) {
            return bengle.passTime(minutes * 60 + seconds, DE1::State::Sleep);
        };
        const MachineModel& model = MachineModels::forNumber(SimulatedMachine::kBengle);
        send({model.cupWarmer()->target(70)});
        send(model.cupWarmer()->warmAhead(true, 30));
        const int mondayAt6 = (24 + 6) * 3600;
        send(model.wakeSchedule()->store({{1, 7 * 60, 9 * 60}}, mondayAt6));

        QVERIFY(!pass(29, 59));
        QVERIFY(!warming());
        QVERIFY(!pass(0, 1));
        QVERIFY(warming());
        QVERIFY(!pass(29, 59));
        QVERIFY(pass(0, 1));   // 7:00
        QVERIFY(!pass(0, 1));  // put to sleep by hand, it stays asleep
        QVERIFY(warming());
        pass(120);
        QVERIFY(!warming());
    }

    void aBengleCalibratesItsScaleWithOneFailure() {
        SimulatedBengle bengle;
        const ScaleCalibrationFeature& feature = *MachineModels::forNumber(SimulatedMachine::kBengle).scaleCalibration();
        const auto run = [&](const RegisterWrite& command) {
            bengle.write(command.address, command.value, 0);
            bengle.passTime(15, DE1::State::Idle);
            ScaleCalibrationState state;
            const uint32_t address = feature.liveRegisters().constFirst();
            feature.read(address, bengle.read(address), state);
            return *state.report;
        };
        using Step = ScaleCalibrationState::Step;
        using Problem = ScaleCalibrationState::Problem;
        QCOMPARE(run(feature.zero()).step, Step::Done);
        QCOMPARE(run(feature.measure()).sensor, 1);
        QCOMPARE(run(feature.measure()).problem, Problem::NotSettled);
        const auto last = run(feature.measure());
        QCOMPARE(last.sensor, 2);
        QCOMPARE(last.step, Step::Done);
        QCOMPARE(last.problem, Problem::None);
    }

    void aBenglePurgesOnceTheAppSaysItCan() {
        SimulatedMachine m;
        const PistonPurgeFeature& feature = *MachineModels::forNumber(SimulatedMachine::kBengle).pistonPurge();
        const auto status = [&] {
            PistonPurgeState state;
            const uint32_t address = feature.liveRegisters().constFirst();
            feature.read(address, m.sim.readRegister(address), state);
            return *state.status;
        };
        qputenv("DECENZA_SIM_PISTON_PURGE", "1");
        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        qunsetenv("DECENZA_SIM_PISTON_PURGE");
        m.sim.wakeUp();
        QVERIFY(status().required);
        QCOMPARE(m.sim.subState(), DE1::SubState::Ready);

        m.device.writeRegister(feature.announce(), QStringLiteral("test"));
        QTRY_COMPARE(m.sim.subState(), DE1::SubState::PurgeNeeded);
        m.sim.setPurgeStageSecondsForTesting(0.1);
        m.device.requestState(DE1::State::PistonPurge);
        QCOMPARE(m.sim.state(), DE1::State::PistonPurge);
        m.sim.stop();
        QCOMPARE(status().result, PistonPurgeState::Result::Stopped);
        QVERIFY(status().required);

        m.device.requestState(DE1::State::PistonPurge);
        QTRY_COMPARE_WITH_TIMEOUT(m.sim.state(), DE1::State::Idle, 10000);
        QCOMPARE(status().result, PistonPurgeState::Result::Done);
        QVERIFY(status().required);  // until it has parked
        QTRY_VERIFY(!status().required);
        QCOMPARE(m.sim.subState(), DE1::SubState::Ready);
    }

    // The simulated machine moves within the request, before the app has begun to wait for it.
    void aPurgeThatStartsAtOnceIsSeenToStart() {
        SimulatedMachine m;
        PistonPurge purge(&m.device);
        const auto shown = [&purge](const char* key) { return purge.snapshot().value(QLatin1String(key)); };
        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        QTRY_VERIFY(shown("required").isValid());
        QCOMPARE(purge.execute(QStringLiteral("start"), {}), QString());
        QCOMPARE(shown("step"), QVariant(QStringLiteral("running")));
        QCOMPARE(shown("awaiting"), QVariant(false));
    }

    void aBengleEndsTheSteamAtTheMilkTemperatureItWasSent() {
        SimulatedMachine m;
        m.device.setSimulatedModel(SimulatedMachine::kBengle);
        m.sim.setMilkProbe(true);
        m.device.setMilkTemperatureTarget(6.0);
        m.sim.startSteam();
        QTRY_COMPARE_WITH_TIMEOUT(m.sim.state(), DE1::State::Idle, 5000);
        m.sim.publishSample();
        QVERIFY2(*m.last.milkTemperature >= 6.0 && *m.last.milkTemperature < 7.0,
                 qPrintable(QString::number(*m.last.milkTemperature)));
    }

    void aFrameWithBothAnExitConditionAndZeroLengthAdvancesOnlyOnce() {
        // The OTHER half of the fix, which the test below cannot reach.
        //
        // executeFrame had three independent `if`s — exit condition, frame
        // length, volume — each calling advanceToNextFrame(). Safe only while
        // they could not both hold. Removing the zero-length guard makes them
        // hold together routinely: a disabled frame carrying an exit condition
        // advances on the condition AND on its 0 s length, skipping the frame
        // after it. Both later tests also read `frame`/`frameTime`, captured
        // before the first advance, so they judge the frame already left.
        //
        // Every frame in the test below sets exitIf = false, and
        // checkExitCondition returns immediately when that is false — so the
        // exit-condition branch is dead there and reverting the `return`s would
        // not change its result. This fixture gives frame 1 BOTH a satisfied
        // exit condition and zero length, which is the case that double-advances.
        ProfileFrame trap = frame(QStringLiteral("Pause"), 0.0);
        trap.exitIf = true;
        trap.exitType = QStringLiteral("flow_under");
        trap.exitFlowUnder = 9.0;   // flow starts well below this, so it fires at once

        const Profile p = profileOf({
            frame(QStringLiteral("Fill"), 0.5),
            trap,
            frame(QStringLiteral("Pressure Up"), 0.5),
            frame(QStringLiteral("Pour"), 0.5, 4.0),
        });

        const QList<int> visited = framesVisited(p);
        QVERIFY2(visited.contains(2),
                 qPrintable(QStringLiteral("frame 2 was skipped — frame 1 advanced twice in "
                                           "one tick, once on its exit condition and once on "
                                           "its zero length. Frames seen: %1")
                            .arg(describe(visited))));
        QVERIFY2(visited.contains(3),
                 qPrintable(QStringLiteral("frame 3 never ran. Frames seen: %1")
                            .arg(describe(visited))));
    }

    void zeroLengthFramesExpireAndRealOnesDoNot() {
        // The shape of a real A-Flow profile with every optional step switched
        // off, which is how the bug reached a shot:
        //
        //   0 Fill            0.5 s   real
        //   1 2nd Fill        0 s     disabled  ) adjacent pair — must not
        //   2 Pause           0 s     disabled  ) deadlock or double-skip
        //   3 Pressure Up     0.5 s   real
        //   4 Flow Start      0 s     disabled  — the lone one, no exit condition,
        //                                        which is why only this one showed
        //   5 Flow Extraction 0.5 s   real
        //
        // No frame here carries an exit condition or a volume cap, so frame
        // length is the only thing that can end one. That is deliberate: the
        // disabled frames used to be carried past by their exit conditions, which
        // is exactly why the fault stayed hidden for so long.
        const Profile p = profileOf({
            frame(QStringLiteral("Fill"), 0.5),
            frame(QStringLiteral("2nd Fill"), 0.0),
            frame(QStringLiteral("Pause"), 0.0),
            frame(QStringLiteral("Pressure Up"), 0.5),
            frame(QStringLiteral("Flow Start"), 0.0),
            frame(QStringLiteral("Flow Extraction"), 0.5, 4.0),
        });

        const QList<int> visited = framesVisited(p);

        // The zero-length frames expired: the shot reached the far side of them.
        QVERIFY2(visited.contains(5),
                 qPrintable(QStringLiteral("frame 5 never ran — a zero-length frame did not "
                                           "expire and swallowed the shot. Frames seen: %1")
                            .arg(describe(visited))));

        // And the real frames were not stepped over. This is the other half of
        // the fix: advancing at most once per tick. With three independent
        // advance paths, a disabled frame could advance on its exit condition and
        // again on its zero length, jumping the frame after it.
        for (int real : {0, 3, 5})
            QVERIFY2(visited.contains(real),
                     qPrintable(QStringLiteral("frame %1 has a real duration and was skipped. "
                                               "Frames seen: %2")
                                .arg(real).arg(describe(visited))));

        // Order is monotonic — no frame revisited, none run out of sequence.
        for (qsizetype i = 1; i < visited.size(); ++i)
            QVERIFY2(visited[i] > visited[i - 1],
                     qPrintable(QStringLiteral("frames ran out of order: %1")
                                .arg(describe(visited))));
    }
};

QTEST_MAIN(tst_De1Simulator)
#include "tst_de1simulator.moc"
