// Whole file compiles to nothing without DECENZA_SIMULATOR — see the rationale
// in CMakeLists.txt. (moc then reports "No relevant classes found" for the
// headers on those builds; that note is expected, not a fault.)
#ifdef DECENZA_SIMULATOR

#include "de1simulator.h"
#include "ble/de1logging.h"
#include "machine/models/machinemodel.h"
#include <QDebug>
#include <QDateTime>
#include <QtMath>
#include <QRandomGenerator>
#include <algorithm>
#include <numeric>

// Alias the shared DE1 helpers — never copy a body. The simulator IS the machine
// as far as the rest of the app is concerned, so its story belongs under [DE1]
// beside the real one; the "Simulator" tag is what distinguishes them. With BLE
// disabled in simulator mode, nothing else fills the connections page's DE1 view,
// which filters [DE1] at INFO and above.
#define SIM_LOG(msg)  DE1_LOG_TAGGED("Simulator", msg)
#define SIM_INFO(msg) DE1_INFO_TAGGED("Simulator", msg)
#define SIM_WARN(msg) DE1_WARN_TAGGED("Simulator", msg)

DE1Simulator::DE1Simulator(QObject* parent)
    : QObject(parent)
{
    m_tickTimer.setInterval(TICK_INTERVAL_MS);
    connect(&m_tickTimer, &QTimer::timeout, this, &DE1Simulator::onSimulationTimerTick);
    m_steamCoolTimer.setInterval(1000);
    connect(&m_steamCoolTimer, &QTimer::timeout, this, [this] {
        // 140 to 60 C in about 80 s. A real machine needs more than an hour.
        m_steamTemp = STEAM_RESTING_C + (m_steamTemp - STEAM_RESTING_C) * 0.985;
        if (m_steamTemp < STEAM_RESTING_C + 5.0) m_steamCoolTimer.stop();
        publishSample();
    });
    m_bengleTimer.setInterval(1000);
    connect(&m_bengleTimer, &QTimer::timeout, this, [this] {
        const bool wakes = m_bengle->passTime(1.0, m_state);
        if (m_state == DE1::State::Idle) setIdle();
        if (!wakes) return;
        SIM_INFO(QStringLiteral("A scheduled wake starts"));
        wakeUp();
    });
    initNoisePermutation();
}

void DE1Simulator::initNoisePermutation()
{
    m_noiseSeed = QRandomGenerator::global()->generate();

    std::array<int, 256> p;
    std::iota(p.begin(), p.end(), 0);

    QRandomGenerator rng(m_noiseSeed);
    for (int i = 255; i > 0; i--) {
        int j = rng.bounded(i + 1);
        std::swap(p[i], p[j]);
    }

    // Duplicate for overflow
    for (int i = 0; i < 256; i++) {
        m_perm[i] = p[i];
        m_perm[256 + i] = p[i];
    }
}

double DE1Simulator::perlinNoise1D(double x)
{
    int xi = static_cast<int>(std::floor(x)) & 255;
    double xf = x - std::floor(x);

    // Fade function: 6t^5 - 15t^4 + 10t^3 (Ken Perlin's improved version)
    double u = xf * xf * xf * (xf * (xf * 6.0 - 15.0) + 10.0);

    int a = m_perm[xi];
    int b = m_perm[xi + 1];

    double gradA = (m_perm[a] / 128.0) - 1.0;
    double gradB = (m_perm[b] / 128.0) - 1.0;

    double valueA = gradA * xf;
    double valueB = gradB * (xf - 1.0);

    return valueA + u * (valueB - valueA);
}

double DE1Simulator::fractalNoise(double x, int octaves)
{
    // Fractal Brownian Motion - multiple octaves of Perlin noise
    double result = 0.0;
    double amplitude = 1.0;
    double frequency = 1.0;
    double maxValue = 0.0;

    for (int i = 0; i < octaves; i++) {
        result += amplitude * perlinNoise1D(x * frequency);
        maxValue += amplitude;
        amplitude *= 0.5;
        frequency *= 2.0;
    }

    return result / maxValue;  // Normalize to -1..1
}

double DE1Simulator::channelNoise(double time)
{
    if (QRandomGenerator::global()->generateDouble() < CHANNEL_PROBABILITY) {
        if (m_channelIntensity < 0.1) {
            m_channelIntensity = 0.5 + QRandomGenerator::global()->generateDouble() * 0.5;
            m_lastChannelTime = time;
        }
    }

    if (m_channelIntensity > 0.01) {
        double timeSinceChannel = time - m_lastChannelTime;
        double decay = qExp(-timeSinceChannel / (CHANNEL_DURATION * 0.5));
        m_channelIntensity *= decay;

        return 1.0 - (m_channelIntensity * CHANNEL_RESISTANCE_DROP);
    }

    return 1.0;
}

void DE1Simulator::setProfile(const Profile& profile)
{
    m_profile = profile;
    SIM_INFO(QStringLiteral("Profile set: %1 (%2 frames)")
                 .arg(profile.title()).arg(profile.steps().size()));
}

void DE1Simulator::setDose(double grams)
{
    m_dose = qBound(10.0, grams, 25.0);
    SIM_INFO(QStringLiteral("Dose set to %1 g").arg(m_dose, 0, 'f', 1));
}

void DE1Simulator::setGrindSetting(const QString& setting)
{
    // Lower number = finer = more resistance
    bool ok;
    double grindValue = setting.toDouble(&ok);

    if (ok && grindValue > 0) {
        m_grindFactor = qBound(0.5, REFERENCE_GRIND / grindValue, 3.0);
        SIM_LOG(QStringLiteral("Grind setting %1 -> factor %2")
                    .arg(setting).arg(m_grindFactor, 0, 'f', 3));
    } else if (setting.isEmpty()) {
        // The default. dyeGrinderSetting is free text and starts empty, and
        // main.cpp calls setGrindSetting() unconditionally during simulator init,
        // so this is the expected path on a fresh profile — nothing is wrong.
        m_grindFactor = 1.0;
        SIM_LOG(QStringLiteral("No grind setting, using neutral factor 1.0"));
    } else {
        // Non-empty and still not a number — "medium-fine", "3 clicks". Also not
        // wrong (the field is free text by design), so it stays off the WARN tier;
        // worth a line because it explains why the simulator ignored what you typed.
        m_grindFactor = 1.0;
        SIM_LOG(QStringLiteral("Grind setting \"%1\" is not numeric, using neutral "
                               "factor 1.0").arg(setting));
    }
}

void DE1Simulator::setModel(const MachineModel& model)
{
    if (m_state == DE1::State::PistonPurge) stop();  // only a Bengle can go on with it
    // The Bengle is the only one with a scale of its own.
    if (model.integratedScale()) {
        m_bengle.emplace();
        if (qEnvironmentVariableIntValue("DECENZA_SIM_PISTON_PURGE") != 0) m_bengle->requirePurge();
        m_bengleTimer.start();
    } else {
        m_bengleTimer.stop();
        m_bengle.reset();
    }
    SIM_INFO(QStringLiteral("Simulating a %1").arg(model.name()));
}

void DE1Simulator::setMilkProbe(bool attached)
{
    m_milkProbe = attached;
    publishSample();
}

void DE1Simulator::writeRegister(uint32_t address, uint32_t value)
{
    if (m_bengle && m_bengle->write(address, value, m_reportedWeight))
        publishSample();
}

std::optional<uint32_t> DE1Simulator::readRegister(uint32_t address) const
{
    return m_bengle ? m_bengle->read(address) : std::nullopt;
}

void DE1Simulator::setState(DE1::State state, DE1::SubState subState)
{
    bool stateChanged = (m_state != state);
    bool subStateChanged = (m_subState != subState);

    if (stateChanged) {
        if (m_state == DE1::State::Espresso && state == DE1::State::Idle)
            m_sinceEspressoEnded.start();
        else
            m_sinceEspressoEnded.invalidate();
        const bool asleep = state == DE1::State::Sleep;
        if (m_bengle && asleep != (m_state == DE1::State::Sleep)) m_bengle->showSavedLights(asleep);
    }
    m_state = state;
    m_subState = subState;

    if (stateChanged) {
        SIM_INFO(QStringLiteral("State -> %1").arg(DE1::stateToString(state)));
        emit this->stateChanged();
    }
    if (subStateChanged) {
        SIM_LOG(QStringLiteral("SubState -> %1").arg(DE1::subStateToString(state, subState)));
        emit this->subStateChanged();
    }
}

void DE1Simulator::setIdle()
{
    setState(DE1::State::Idle, m_bengle && m_bengle->asksForPurge() ? DE1::SubState::PurgeNeeded
                                                                     : DE1::SubState::Ready);
}

bool DE1Simulator::acceptsUnattendedStart(DE1::State requested) const
{
    return requested == DE1::State::HotWater && m_state == DE1::State::Idle
        && m_sinceEspressoEnded.isValid()
        && m_sinceEspressoEnded.elapsed() <= ESPRESSO_HOT_WATER_WINDOW_MS;
}

void DE1Simulator::startEspresso()
{
    if (m_state == DE1::State::Sleep) {
        wakeUp();
    }

    if (m_state != DE1::State::Idle) {
        SIM_WARN(QStringLiteral("Cannot start espresso — machine is not idle (state %1)")
                     .arg(DE1::stateToString(m_state)));
        return;
    }

    SIM_INFO(QStringLiteral("Starting espresso"));

    resetYield();
    m_currentFrameIndex = 0;
    m_frameStartTime = 0.0;
    m_frameVolume = 0.0;
    m_puckFilled = false;
    m_channelIntensity = 0.0;
    m_lastChannelTime = 0.0;

    m_pressure = 0.0;
    m_flow = 0.0;
    m_pressureVelocity = 0.0;
    m_flowVelocity = 0.0;
    m_targetPressure = 0.0;
    m_targetFlow = 0.0;

    m_plumbingVolume = 0.0;
    m_plumbingPressure = 0.0;

    m_puckResistance = BASELINE_RESISTANCE;
    m_baseResistance = BASELINE_RESISTANCE;

    // Each shot is unique
    initNoisePermutation();

    startOperation(DE1::State::Espresso);
    setState(DE1::State::Espresso, DE1::SubState::Heating);
}

void DE1Simulator::startSteam()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting steam"));
    if (m_bengle) m_bengle->fillPitcher();
    startOperation(DE1::State::Steam);
    setState(DE1::State::Steam, DE1::SubState::Pouring);
}

void DE1Simulator::setTargetSteamTemp(double targetC)
{
    // Cools over time with the heater off, since Descaling waits for it. Otherwise snaps
    // to target: the UI only cares that "Heating steam..." clears.
    if (targetC <= 0.0) {
        if (m_steamTemp > STEAM_RESTING_C + 5.0) m_steamCoolTimer.start();
        return;
    }
    m_steamCoolTimer.stop();
    if (qFuzzyCompare(targetC, m_steamTemp)) return;
    m_steamTemp = targetC;
    SIM_LOG(QStringLiteral("Target steam temp %1C -> simulated %2C")
                .arg(targetC, 0, 'f', 1).arg(m_steamTemp, 0, 'f', 1));
    // The Steam tick replaces m_steamTemp with 140°C + noise, so publishing the target would put
    // a spike in the steam graph (the +5s/-5s buttons reach this mid-steam).
    if (m_state == DE1::State::Steam) return;
    publishSample();
}

void DE1Simulator::startHotWater()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting hot water"));
    resetYield();
    startOperation(DE1::State::HotWater);
    setState(DE1::State::HotWater, DE1::SubState::Pouring);
}

void DE1Simulator::startFlush()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting flush"));
    resetYield();
    startOperation(DE1::State::HotWaterRinse);
    setState(DE1::State::HotWaterRinse, DE1::SubState::Pouring);
}

// Every operation that dispenses into the cup must call this before it starts:
// m_outputVolume is shared by espresso, hot water and flush, so without the reset
// a pour starts from the PREVIOUS operation's total and the scale's tare, taken
// against that number, mis-zeroes the whole operation.
void DE1Simulator::resetYield()
{
    m_totalVolume = 0.0;
    m_outputVolume = 0.0;
    m_scaleWeight = 0.0;
    m_reportedWeight = 0.0;
    m_weightFlow = 0.0;
    if (m_bengle) m_bengle->emptyCup();
    emit scaleWeightChanged(0.0);
}

void DE1Simulator::setCupWeight(double grams, double time)
{
    m_weightFlow = (grams - m_scaleWeight) * 1000.0 / TICK_INTERVAL_MS;
    m_scaleWeight = grams;
    m_reportedWeight = qMax(0.0, grams + fractalNoise(time * 2.0 + 200, 2) * SCALE_NOISE_AMP);
    emit scaleWeightChanged(m_reportedWeight);
}

void DE1Simulator::startDescale()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting descale"));
    m_descaleStep = 8;  // DescaleInit
    m_descaleStepStart = 0.0;
    startOperation(DE1::State::Descale);
    setState(DE1::State::Descale, static_cast<DE1::SubState>(m_descaleStep));
}

void DE1Simulator::startClean()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting clean"));
    m_descaleStep = 13;  // CleanInit (clean substates are 13-16)
    m_descaleStepStart = 0.0;
    startOperation(DE1::State::Clean);
    setState(DE1::State::Clean, static_cast<DE1::SubState>(m_descaleStep));
}

void DE1Simulator::startAirPurge()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting air purge (transport mode)"));
    m_descaleStepStart = 0.0;  // reused as the air-purge start marker
    startOperation(DE1::State::AirPurge);
    setState(DE1::State::AirPurge, DE1::SubState::Ready);  // no dedicated air-purge substate
}

void DE1Simulator::startSteamPurge()
{
    if (m_state == DE1::State::Sleep) wakeUp();
    SIM_INFO(QStringLiteral("Starting steam purge"));
    startOperation(DE1::State::SteamRinse);
    setState(DE1::State::SteamRinse, DE1::SubState::Ready);
}

void DE1Simulator::startPistonPurge()
{
    if (!m_bengle || !m_bengle->canPurge() || m_state != DE1::State::Idle) {
        SIM_WARN(QStringLiteral("Cannot start a piston purge (state %1)")
                     .arg(DE1::stateToString(m_state)));
        return;
    }
    SIM_INFO(QStringLiteral("Starting piston purge"));
    startOperation(DE1::State::PistonPurge);
    setState(DE1::State::PistonPurge, static_cast<DE1::SubState>(1));
}

void DE1Simulator::stop()
{
    SIM_INFO(QStringLiteral("Stop requested"));
    if (m_state == DE1::State::PistonPurge) m_bengle->endPurge(false);
    // A stop mid-extraction ends like the profile running out: Ending, then Idle.
    if (m_state == DE1::State::Espresso
        && (m_subState == DE1::SubState::Preinfusion || m_subState == DE1::SubState::Pouring)) {
        enterEnding();
        return;
    }
    stopOperation();
}

void DE1Simulator::skipFrame()
{
    if (m_state != DE1::State::Espresso ||
        (m_subState != DE1::SubState::Preinfusion && m_subState != DE1::SubState::Pouring)) {
        SIM_WARN(QStringLiteral("Skip frame ignored — not pouring (state %1, subState %2)")
                     .arg(DE1::stateToString(m_state), DE1::subStateToString(m_state, m_subState)));
        return;
    }
    SIM_INFO(QStringLiteral("Skip frame requested at frame %1").arg(m_currentFrameIndex));
    advanceToNextFrame();
}

void DE1Simulator::goToSleep()
{
    stopOperation();
    setState(DE1::State::Sleep, DE1::SubState::Ready);
    m_groupTemp = 20.0;
    m_mixTemp = 20.0;
}

void DE1Simulator::wakeUp()
{
    if (m_state == DE1::State::Sleep) {
        SIM_INFO(QStringLiteral("Waking up"));
        // A real machine would go through Heating; skipped for UX
        m_groupTemp = 93.0;
        m_mixTemp = 91.5;
        setIdle();
    }
}

void DE1Simulator::startOperation(DE1::State state)
{
    Q_UNUSED(state);
    m_running = true;
    m_shotTimer.start();
    m_operationTimer.start();
    m_tickTimer.start();
    emit runningChanged();
}

void DE1Simulator::stopOperation()
{
    m_tickTimer.stop();
    m_running = false;
    m_pressure = 0.0;
    m_flow = 0.0;
    m_pressureVelocity = 0.0;
    m_flowVelocity = 0.0;
    m_weightFlow = 0.0;

    setIdle();
    emit runningChanged();
}

void DE1Simulator::onSimulationTimerTick()
{
    double elapsed = m_operationTimer.elapsed() / 1000.0;
    double dt = TICK_INTERVAL_MS / 1000.0;

    if (m_state == DE1::State::Espresso) {
        if (m_subState == DE1::SubState::Ending) {
            executeEnding(dt);
        } else {
            executeFrame();
        }
    } else if (m_state == DE1::State::Steam) {
        m_steamTemp = 140.0 + fractalNoise(elapsed * 0.5, 2) * 3.0;
        m_pressure = 1.5 + fractalNoise(elapsed * 2.0, 2) * 0.3;
        m_flow = 1.2 + fractalNoise(elapsed * 1.5, 2) * 0.2;

        if (m_bengle && m_milkProbe) {
            m_bengle->heatMilk(dt);
            if (m_bengle->endsSteam()) {
                SIM_INFO(QStringLiteral("Milk is at %1 C, ending steam")
                             .arg(m_bengle->milkC(), 0, 'f', 1));
                stopOperation();
                return;
            }
        }
    } else if (m_state == DE1::State::HotWater || m_state == DE1::State::HotWaterRinse) {
        m_flow = 40.0 + fractalNoise(elapsed * 1.0, 2) * 5.0;
        m_pressure = 2.0 + fractalNoise(elapsed * 1.5, 2) * 0.3;

        m_outputVolume += m_flow * dt;
        setCupWeight(m_outputVolume, elapsed);  // 1:1 for water
    } else if (m_state == DE1::State::Descale || m_state == DE1::State::Clean) {
        // Descale: substates 8→12 (5 steps), Clean: substates 13→16 (4 steps).
        // The simulator advances these states on an accelerated fixed interval;
        // real-machine descale timing is tracked separately by DE1Device.
        int maxStep = (m_state == DE1::State::Descale) ? 12 : 16;
        double stepElapsed = elapsed - m_descaleStepStart;
        if (stepElapsed >= DESCALE_STEP_DURATION_SECONDS) {
            if (m_descaleStep < maxStep) {
                m_descaleStep++;
                m_descaleStepStart = elapsed;
                setState(m_state, static_cast<DE1::SubState>(m_descaleStep));
                SIM_LOG(QStringLiteral("Descale/clean step %1").arg(m_descaleStep));
            } else {
                SIM_INFO(QStringLiteral("Descale/clean complete"));
                stopOperation();
                return;
            }
        }

        m_flow = 3.0 + fractalNoise(elapsed * 0.8, 2) * 1.0;
        m_pressure = 1.5 + fractalNoise(elapsed * 1.2, 2) * 0.5;
    } else if (m_state == DE1::State::AirPurge) {
        // Transport mode: the pump runs until the tank is dry. Real hardware takes
        // a while; this uses a short fixed duration (m_descaleStepStart is the start).
        static constexpr double AIRPURGE_DURATION = 12.0;  // seconds
        if (elapsed - m_descaleStepStart >= AIRPURGE_DURATION) {
            SIM_INFO(QStringLiteral("Air purge complete"));
            stopOperation();
            return;
        }
        m_flow = 2.0 + fractalNoise(elapsed * 0.6, 2) * 1.0;
        m_pressure = 0.5 + fractalNoise(elapsed * 1.0, 2) * 0.3;
    } else if (m_state == DE1::State::SteamRinse) {
        // The firmware ends a purge itself; nothing asks for Idle.
        if (elapsed >= m_steamPurgeSeconds) {
            SIM_INFO(QStringLiteral("Steam purge complete"));
            stopOperation();
            return;
        }
    } else if (m_state == DE1::State::PistonPurge) {
        const int stage = 1 + static_cast<int>(elapsed / m_purgeStageSeconds);
        if (!DE1::purgeStageName(static_cast<uint8_t>(stage))) {
            SIM_INFO(QStringLiteral("Piston purge complete"));
            m_bengle->endPurge(true);
            stopOperation();
            return;
        }
        setState(DE1::State::PistonPurge, static_cast<DE1::SubState>(stage));
    }

    // 5Hz, every other tick. The app integrates water volume from these when no scale serves.
    m_tickCount++;
    const bool sampled = m_state == DE1::State::Espresso || m_state == DE1::State::Steam
        || m_state == DE1::State::HotWater || m_state == DE1::State::HotWaterRinse;
    if (sampled && m_tickCount % 2 == 0)
        publishSample();
}

ShotSample DE1Simulator::sample() const
{
    ShotSample sample;
    sample.timestamp = QDateTime::currentMSecsSinceEpoch();
    if (m_running) sample.timer = m_shotTimer.elapsed() / 1000.0;
    sample.groupPressure = m_pressure;
    sample.groupFlow = m_flow;
    sample.mixTemp = m_mixTemp;
    sample.headTemp = m_groupTemp;
    sample.steamTemp = m_steamTemp;

    if (m_state == DE1::State::Espresso) {
        sample.frameNumber = m_currentFrameIndex;
        if (m_currentFrameIndex < m_profile.steps().size()) {
            const ProfileFrame& frame = m_profile.steps()[m_currentFrameIndex];
            sample.setTempGoal = frame.temperature;
            // Nominal offset so the mix goal is distinguishable from the basket goal.
            sample.setMixTempGoal = frame.temperature + 1.0;
            if (frame.isFlowControl())
                sample.setFlowGoal = frame.flow;
            else
                sample.setPressureGoal = frame.pressure;
        }
    }

    if (m_bengle) {
        sample.weight = m_bengle->netWeightG(m_reportedWeight);
        sample.weightFlow = m_weightFlow;
        if (m_milkProbe) sample.milkTemperature = m_bengle->milkC();
    }
    return sample;
}

void DE1Simulator::publishSample()
{
    emit shotSampleReceived(sample());
}

void DE1Simulator::executeFrame()
{
    if (m_profile.steps().isEmpty()) {
        SIM_WARN(QStringLiteral("No profile frames — nothing to run"));
        stopOperation();
        return;
    }

    double shotTime = m_shotTimer.elapsed() / 1000.0;
    double dt = TICK_INTERVAL_MS / 1000.0;

    // ========== PREHEAT PHASE (valve closed, building pressure in plumbing) ==========
    if (m_subState == DE1::SubState::Heating || m_subState == DE1::SubState::Stabilising) {
        double targetTemp = m_profile.steps().first().temperature;

        double tempDiff = targetTemp - m_groupTemp;
        if (tempDiff > 0) {
            double heatRate = TEMP_RISE_RATE * (1.0 + 0.3 * fractalNoise(shotTime * 0.3, 2));
            m_groupTemp += qMin(tempDiff, heatRate * dt);
        }
        m_mixTemp = m_groupTemp - 1.0 - fractalNoise(shotTime * 0.5, 2) * 0.5;

        // Valve closed: the pump pushes water into the plumbing, building pressure
        double targetPreheatPressure = 4.0;
        if (!m_profile.steps().isEmpty()) {
            const auto& firstFrame = m_profile.steps().first();
            targetPreheatPressure = firstFrame.isFlowControl() ? 4.0 : firstFrame.pressure;
        }
        targetPreheatPressure = qBound(2.0, targetPreheatPressure, 9.0);

        double pumpSpinUpTime = 1.5;
        double spinUpProgress = qBound(0.0, shotTime / pumpSpinUpTime, 1.0);
        double pumpSpeedFactor = spinUpProgress * spinUpProgress;

        double targetFlow = PREHEAT_PUMP_FLOW * pumpSpeedFactor;

        if (m_plumbingPressure >= targetPreheatPressure) {
            targetFlow = 0.0;
        }

        m_flow = targetFlow * (1.0 + fractalNoise(shotTime * 2.0, 2) * 0.05);
        m_plumbingVolume += m_flow * dt;

        // P = V / compliance (like a spring: more water = more pressure)
        m_plumbingPressure = m_plumbingVolume / PLUMBING_COMPLIANCE;

        if (m_plumbingPressure > MAX_PRESSURE * 0.8) {
            m_plumbingPressure = MAX_PRESSURE * 0.8;
            m_flow = 0.0;
        }

        m_pressure = m_plumbingPressure + fractalNoise(shotTime * 3.0, 2) * 0.15;
        m_pressure = qBound(0.0, m_pressure, MAX_PRESSURE);

        if (m_groupTemp >= targetTemp - 1.5) {
            setState(DE1::State::Espresso, DE1::SubState::Stabilising);
        }

        if (shotTime >= m_preheatSeconds && m_groupTemp >= targetTemp - 2.0) {
            m_frameStartTime = shotTime;
            SIM_LOG(QStringLiteral("Valve opening at %1 bar, releasing into puck")
                        .arg(m_plumbingPressure, 0, 'f', 2));

            if (m_profile.preinfuseFrameCount() > 0) {
                setState(DE1::State::Espresso, DE1::SubState::Preinfusion);
            } else {
                setState(DE1::State::Espresso, DE1::SubState::Pouring);
            }
        }
        return;
    }

    // ========== EXTRACTION PHASE ==========
    if (m_currentFrameIndex >= m_profile.steps().size()) {
        SIM_INFO(QStringLiteral("Shot complete (all frames done)"));
        enterEnding();
        return;  // executeEnding() will handle the drip
    }

    const ProfileFrame& frame = m_profile.steps()[m_currentFrameIndex];
    double frameTime = shotTime - m_frameStartTime;
    double extractionTime = shotTime - m_preheatSeconds;

    // ========== PUCK RESISTANCE ==========
    m_baseResistance = simulatePuckResistance(extractionTime, m_totalVolume);

    double channelFactor = channelNoise(shotTime);

    double resistanceNoise = 1.0 + fractalNoise(shotTime * 0.8, 3) * NOISE_RESISTANCE_AMP;

    m_puckResistance = m_baseResistance * channelFactor * resistanceNoise;
    m_puckResistance = qBound(MIN_RESISTANCE * 0.8, m_puckResistance, PEAK_RESISTANCE * 1.2);

    // ========== TEMPERATURE ==========
    double targetTemp = frame.temperature;
    double tempDiff = targetTemp - m_groupTemp;

    if (qAbs(tempDiff) > 0.1) {
        double rate = (tempDiff > 0) ? TEMP_RISE_RATE : -TEMP_FALL_RATE;
        double maxChange = rate * dt;
        double change = qBound(-qAbs(maxChange), tempDiff * TEMP_APPROACH_RATE, qAbs(maxChange));
        m_groupTemp += change;
    }
    double tempNoise = fractalNoise(shotTime * 0.4, 2) * 0.3;
    m_mixTemp = m_groupTemp - 1.5 + tempNoise;

    // ========== PRESSURE/FLOW CONTROL ==========
    double maxPuckFlow = calculateFlow(MAX_PRESSURE, m_puckResistance);

    if (frame.isFlowControl()) {
        // Flow control mode: we set flow, pressure follows
        m_targetFlow = frame.flow;

        if (frame.transition == "smooth" && frameTime < frame.seconds && frame.seconds > 0) {
            double progress = frameTime / frame.seconds;
            double startFlow = (m_currentFrameIndex > 0) ?
                m_profile.steps()[m_currentFrameIndex - 1].flow : 0;
            m_targetFlow = startFlow + (frame.flow - startFlow) * progress;
        }

        m_targetFlow = qMin(m_targetFlow, maxPuckFlow);

        // Flow approaches target with inertia (second-order response)
        double flowError = m_targetFlow - m_flow;
        double flowAccel = flowError / FLOW_INERTIA - m_flowVelocity * 2.0;  // Damped spring
        m_flowVelocity += flowAccel * dt;
        m_flow += m_flowVelocity * dt;

        m_pressure = calculatePressure(m_flow, m_puckResistance);

        if (frame.maxFlowOrPressure > 0 && m_pressure > frame.maxFlowOrPressure) {
            m_pressure = frame.maxFlowOrPressure;
            m_flow = calculateFlow(m_pressure, m_puckResistance);
        }
    } else {
        // Pressure control mode: we set pressure, flow follows
        m_targetPressure = frame.pressure;

        if (frame.transition == "smooth" && frameTime < frame.seconds && frame.seconds > 0) {
            double progress = frameTime / frame.seconds;
            double startPressure = (m_currentFrameIndex > 0) ?
                m_profile.steps()[m_currentFrameIndex - 1].pressure : 0;
            m_targetPressure = startPressure + (frame.pressure - startPressure) * progress;
        }

        // Pressure approaches target with inertia (second-order response)
        double pressureError = m_targetPressure - m_pressure;
        double pressureAccel = pressureError / PRESSURE_INERTIA - m_pressureVelocity * 2.0;
        m_pressureVelocity += pressureAccel * dt;
        m_pressure += m_pressureVelocity * dt;

        // Darcy's law
        m_flow = calculateFlow(m_pressure, m_puckResistance);

        if (frame.maxFlowOrPressure > 0 && m_flow > frame.maxFlowOrPressure) {
            m_flow = frame.maxFlowOrPressure;
            m_pressure = calculatePressure(m_flow, m_puckResistance);
        }
    }

    // ========== APPLY LIMITS AND NOISE ==========
    m_pressure = qBound(0.0, m_pressure, MAX_PRESSURE);
    m_flow = qBound(0.0, m_flow, qMin(MAX_FLOW, maxPuckFlow));

    // Coherent, not white, measurement noise
    double pressureNoise = fractalNoise(shotTime * 5.0, 2) * NOISE_PRESSURE_AMP;
    double flowNoise = fractalNoise(shotTime * 4.0 + 100, 2) * NOISE_FLOW_AMP;

    m_pressure = qMax(0.0, m_pressure + pressureNoise);
    m_flow = qMax(0.0, m_flow + flowNoise);

    // ========== VOLUME TRACKING ==========
    m_frameVolume += m_flow * dt;
    m_totalVolume += m_flow * dt;

    // ========== YIELD (SCALE WEIGHT) ==========
    if (!m_puckFilled && m_totalVolume >= PUCK_FILL_VOLUME) {
        m_puckFilled = true;
        SIM_LOG(QStringLiteral("Puck saturated, coffee starting to drip"));
    }

    if (m_puckFilled) {
        double extractionProgress = qMin(1.0, m_outputVolume / EFFICIENCY_RAMP_ML);
        // Smoothstep: 3x² - 2x³
        double sCurve = extractionProgress * extractionProgress * (3.0 - 2.0 * extractionProgress);
        double efficiency = DRIP_START_EFFICIENCY + (DRIP_MAX_EFFICIENCY - DRIP_START_EFFICIENCY) * sCurve;

        double pressureFactor = 0.8 + 0.2 * qMin(1.0, m_pressure / 9.0);

        double outputFlow = m_flow * efficiency * pressureFactor;
        m_outputVolume += outputFlow * dt;

        setCupWeight(m_outputVolume * COFFEE_DENSITY, shotTime);

        if (m_bengle && m_bengle->endsShotAt(m_reportedWeight)) {
            SIM_INFO(QStringLiteral("Stop weight reached at %1 g, ending the shot")
                         .arg(m_bengle->netWeightG(m_reportedWeight), 0, 'f', 1));
            enterEnding();
            return;
        }
    }

    // ========== FRAME TRANSITIONS ==========
    //
    // AT MOST ONE ADVANCE PER TICK. A disabled frame carrying an exit condition
    // would otherwise advance on the condition and again on its 0 s length,
    // skipping the following frame; `frame` and `frameTime` are also captured
    // before the first advance. Each branch returns.
    if (checkExitCondition(frame)) {
        advanceToNextFrame();
        return;
    }

    // A ZERO-LENGTH FRAME IS A DISABLED FRAME, and must expire on the first tick.
    //
    // Both parameter-editor plugins express "this step is off" as `seconds 0`,
    // and Decenza reads them back that way — `rampDownEnabled` and
    // `secondFillEnabled` are `frame.seconds > 0` (profileanalyzer.cpp).
    // `update_A-Flow` disables the Flow Start step the same way, commented
    // "disable step in case ramp up is used" (A_Flow code.tcl:283). Flow Start has
    // `exit_if false`, so only this test ends it.
    if (frameTime >= frame.seconds) {
        SIM_LOG(QStringLiteral("Frame %1 %2").arg(m_currentFrameIndex)
                    .arg(frame.seconds > 0 ? QStringLiteral("timeout")
                                           : QStringLiteral("skipped (zero length)")));
        advanceToNextFrame();
        return;
    }

    if (frame.volume > 0 && m_frameVolume >= frame.volume) {
        SIM_LOG(QStringLiteral("Frame %1 volume reached").arg(m_currentFrameIndex));
        advanceToNextFrame();
        return;
    }
}

void DE1Simulator::enterEnding()
{
    m_endingStartTime = m_shotTimer.elapsed() / 1000.0;
    m_flowAtEndingStart = m_flow;
    m_pressureAtEndingStart = m_pressure;
    setState(DE1::State::Espresso, DE1::SubState::Ending);
}

void DE1Simulator::executeEnding(double dt)
{
    double shotTime = m_shotTimer.elapsed() / 1000.0;
    const double sinceStop = shotTime - m_endingStartTime;

    // The pump has stopped and the DE1 vents the group: flow decays from its value
    // at the stop, so the drip totals flow-at-stop x DRIP_TIME_CONSTANT_S.
    m_flow = m_flowAtEndingStart * qExp(-sinceStop / DRIP_TIME_CONSTANT_S);
    m_pressure = m_pressureAtEndingStart * qExp(-sinceStop / PRESSURE_VENT_TIME_CONSTANT_S);

    if (m_flow > 0.01) {
        m_totalVolume += m_flow * dt;

        if (m_puckFilled) {
            // During ending, efficiency is high - the water has been in contact longer
            double efficiency = DRIP_MAX_EFFICIENCY * 0.95;  // Slightly lower as pressure drops
            double outputFlow = m_flow * efficiency;
            m_outputVolume += outputFlow * dt;

            setCupWeight(m_outputVolume * COFFEE_DENSITY, shotTime);
        }
    }

    // Shot samples are sent by onSimulationTimerTick() - no need to duplicate here

    if (sinceStop >= ENDING_SECONDS) {
        SIM_INFO(QStringLiteral("Ending complete, shot complete"));
        stopOperation();
    }
}

bool DE1Simulator::checkExitCondition(const ProfileFrame& frame)
{
    if (!frame.exitIf) return false;

    if (frame.exitType == "pressure_over" && m_pressure > frame.exitPressureOver) {
        SIM_LOG(QStringLiteral("Exit condition: pressure over %1")
                    .arg(frame.exitPressureOver, 0, 'f', 2));
        return true;
    }
    if (frame.exitType == "pressure_under" && m_pressure < frame.exitPressureUnder && m_pressure > 0.5) {
        SIM_LOG(QStringLiteral("Exit condition: pressure under %1")
                    .arg(frame.exitPressureUnder, 0, 'f', 2));
        return true;
    }
    if (frame.exitType == "flow_over" && m_flow > frame.exitFlowOver) {
        SIM_LOG(QStringLiteral("Exit condition: flow over %1")
                    .arg(frame.exitFlowOver, 0, 'f', 2));
        return true;
    }
    if (frame.exitType == "flow_under" && m_flow < frame.exitFlowUnder && m_flow > 0.1) {
        SIM_LOG(QStringLiteral("Exit condition: flow under %1")
                    .arg(frame.exitFlowUnder, 0, 'f', 2));
        return true;
    }

    return false;
}

void DE1Simulator::advanceToNextFrame()
{
    int prevFrame = m_currentFrameIndex;
    double prevFrameDuration = (prevFrame >= 0 && prevFrame < m_profile.steps().size())
        ? m_profile.steps()[prevFrame].seconds : 0;
    double actualTime = m_shotTimer.elapsed() / 1000.0 - m_frameStartTime;

    m_currentFrameIndex++;
    m_frameStartTime = m_shotTimer.elapsed() / 1000.0;
    m_frameVolume = 0.0;

    SIM_LOG(QStringLiteral("Frame %1 ended after %2 s (expected %3 s)")
                .arg(prevFrame).arg(actualTime, 0, 'f', 1).arg(prevFrameDuration, 0, 'f', 1));

    if (m_currentFrameIndex >= m_profile.steps().size()) {
        SIM_LOG(QStringLiteral("All %1 frames complete, entering Ending")
                    .arg(m_profile.steps().size()));
        enterEnding();
        return;  // executeEnding() will handle the drip
    }

    const auto& nextFrame = m_profile.steps()[m_currentFrameIndex];
    SIM_LOG(QStringLiteral("Starting frame %1 - %2 (duration %3 s)")
                .arg(m_currentFrameIndex).arg(nextFrame.name)
                .arg(nextFrame.seconds, 0, 'f', 1));

    if (m_currentFrameIndex < m_profile.preinfuseFrameCount()) {
        setState(DE1::State::Espresso, DE1::SubState::Preinfusion);
    } else {
        setState(DE1::State::Espresso, DE1::SubState::Pouring);
    }
}

double DE1Simulator::simulatePuckResistance(double timeInExtraction, double totalWater)
{
    // More coffee = more resistance, finer grind = more resistance
    double doseFactor = m_dose / REFERENCE_DOSE;
    double combinedFactor = doseFactor * m_grindFactor;

    if (timeInExtraction < 0) {
        return BASELINE_RESISTANCE * combinedFactor;
    }

    // Phase 1: puck swelling (Coffee ad Astra: resistance peaks then declines)
    double swellingFactor = 1.0;
    if (timeInExtraction < SWELLING_TIME) {
        double swellProgress = timeInExtraction / SWELLING_TIME;
        swellingFactor = 1.0 + (PEAK_RESISTANCE / BASELINE_RESISTANCE - 1.0) *
                         qSin(swellProgress * M_PI / 2);
    } else {
        double timePastPeak = timeInExtraction - SWELLING_TIME;
        double decayStart = qExp(-timePastPeak * 0.3);
        swellingFactor = 1.0 + (PEAK_RESISTANCE / BASELINE_RESISTANCE - 1.0) * decayStart;
    }

    // Phase 2: Oil extraction causing resistance decline
    // Research shows 2-3.5x decline over full extraction
    double degradation = 1.0 - (totalWater * DEGRADATION_RATE);
    degradation = qMax(MIN_RESISTANCE / BASELINE_RESISTANCE, degradation);

    double resistance = BASELINE_RESISTANCE * combinedFactor * swellingFactor * degradation;

    // Very fine grind + high dose can choke the machine (resistance -> infinity, flow -> 0)
    return qBound(MIN_RESISTANCE * combinedFactor, resistance, PEAK_RESISTANCE * combinedFactor * 1.5);
}

double DE1Simulator::calculateFlow(double pressure, double resistance)
{
    // Darcy's law: Q = k * P / R
    if (resistance <= 0) return 0;
    return DARCY_K * pressure / resistance;
}

double DE1Simulator::calculatePressure(double flow, double resistance)
{
    // Inverse Darcy's law: P = Q * R / k
    return flow * resistance / DARCY_K;
}

#endif  // DECENZA_SIMULATOR
