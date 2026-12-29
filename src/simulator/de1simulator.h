#pragma once

// Whole file compiles to nothing without DECENZA_SIMULATOR — see the rationale
// in CMakeLists.txt. (moc then reports "No relevant classes found" for the
// headers on those builds; that note is expected, not a fault.)
#ifdef DECENZA_SIMULATOR

#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <array>
#include <optional>
#include "../ble/protocol/de1characteristics.h"
#include "../ble/de1device.h"
#include "../profile/profile.h"
#include "simulatedbengle.h"

/**
 * Physics model based on research from:
 * - Coffee ad Astra: Puck resistance studies (R² ∝ Flow² / ΔP)
 * - Darcy's law for flow through porous media
 * - Thermal mass modeling for group head
 * - Perlin noise for natural-looking variations
 */
class DE1Simulator : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(DE1::State state READ state NOTIFY stateChanged)
    Q_PROPERTY(DE1::SubState subState READ subState NOTIFY subStateChanged)

public:
    // The simulator deliberately completes descale in five short steps so
    // maintenance can be exercised without waiting for the real 12-minute run.
    static constexpr int DESCALE_STEP_DURATION_SECONDS = 15;

    explicit DE1Simulator(QObject* parent = nullptr);

    bool isRunning() const { return m_running; }
    DE1::State state() const { return m_state; }
    DE1::SubState subState() const { return m_subState; }

    void setProfile(const Profile& profile);
    void setDose(double grams);
    void setGrindSetting(const QString& setting);

    // Starts over as this model, with nothing written to it yet. With the environment variable
    // DECENZA_SIM_PISTON_PURGE=1 a Bengle requires a piston purge.
    void setModel(const MachineModel& model);
    // Read only by a model that can have one.
    void setMilkProbe(bool attached);
    void writeRegister(uint32_t address, uint32_t value);
    // Empty for one the machine does not answer.
    std::optional<uint32_t> readRegister(uint32_t address) const;
    // The tick loop does this during an operation. A real machine also does it when idle.
    void publishSample();

    // The firmware's GHC rule for a request no one tapped for. Models build 1359:
    // HotWater within ESPRESSO_HOT_WATER_WINDOW_MS of an espresso returning to Idle.
    static constexpr qint64 ESPRESSO_HOT_WATER_WINDOW_MS = 5000;
    // A steam purge ends by itself on real hardware. Its length has not been
    // timed yet: this is a guess, to correct once one is (add-steam-purge 4.3).
    static constexpr double STEAM_PURGE_SECONDS = 3.0;
    bool acceptsUnattendedStart(DE1::State requested) const;
#ifdef DECENZA_TESTING
    void setSteamPurgeSecondsForTesting(double seconds) { m_steamPurgeSeconds = seconds; }
    void setPreheatSecondsForTesting(double seconds) { m_preheatSeconds = seconds; }
    void setPurgeStageSecondsForTesting(double seconds) { m_purgeStageSeconds = seconds; }
#endif

public slots:
    // Machine control (called from GHC buttons or app)
    void startEspresso();
    void startSteam();
    void startHotWater();
    void startFlush();
    void startDescale();
    void startClean();
    void startAirPurge();
    void startSteamPurge();
    void startPistonPurge();
    void stop();
    void goToSleep();
    void wakeUp();
    // Mirrors DE1::State::SkipToNext. No-op outside espresso (Preinfusion/Pouring).
    void skipFrame();

    // 0 means "heater off" (Off preset / steamDisabled). No thermal ramp: snaps
    // m_steamTemp to target (or to ambient ~25C when target is 0).
    void setTargetSteamTemp(double targetC);

signals:
    void runningChanged();
    void stateChanged();
    void subStateChanged();
    void shotSampleReceived(const ShotSample& sample);
    void scaleWeightChanged(double weight);

private slots:
    void onSimulationTimerTick();

private:
    void setState(DE1::State state, DE1::SubState subState);
    // Idle, with what a Bengle then asks for.
    void setIdle();
    void startOperation(DE1::State state);
    void stopOperation();
    // Also publishes the zero to the scale.
    void resetYield();
    void setCupWeight(double grams, double time);
    ShotSample sample() const;

    // Profile execution
    void executeFrame();
    void enterEnding();
    void executeEnding(double dt);
    bool checkExitCondition(const ProfileFrame& frame);
    void advanceToNextFrame();

    // Physics simulation
    double simulatePuckResistance(double timeInShot, double totalWaterThrough);
    double calculateFlow(double pressure, double resistance);
    double calculatePressure(double flow, double resistance);

    // Noise generation for realistic variations
    double perlinNoise1D(double x);
    double fractalNoise(double x, int octaves);
    double channelNoise(double time);
    void initNoisePermutation();

    // State
    bool m_running = false;
    DE1::State m_state = DE1::State::Idle;  // as DE1Device::setSimulationMode() starts
    DE1::SubState m_subState = DE1::SubState::Ready;

    // Profile
    Profile m_profile;
    int m_currentFrameIndex = 0;
    double m_frameStartTime = 0.0;
    double m_frameVolume = 0.0;

    // Dose and grind affect puck resistance
    double m_dose = 18.0;        // grams
    double m_grindFactor = 1.0;  // finer grind = higher factor = more resistance

    // Timing
    QTimer m_tickTimer;
    QTimer m_steamCoolTimer;
    QElapsedTimer m_shotTimer;
    QElapsedTimer m_sinceEspressoEnded;  // valid only while Idle after an espresso
    QElapsedTimer m_operationTimer;
    static constexpr int TICK_INTERVAL_MS = 100;  // 10Hz simulation, send samples at 5Hz

    // Simulated machine state - actual values
    double m_pressure = 0.0;
    double m_flow = 0.0;
    double m_groupTemp = 93.0;   // Start preheated (machine must be hot to start shot)
    double m_mixTemp = 91.5;
    double m_steamTemp = 140.0;

    // System dynamics - for smooth ramping
    double m_pressureVelocity = 0.0;  // for inertia
    double m_flowVelocity = 0.0;
    double m_targetPressure = 0.0;
    double m_targetFlow = 0.0;

    // Volume tracking
    double m_totalVolume = 0.0;     // Total water into puck
    double m_outputVolume = 0.0;    // Water that has exited puck (yield)
    double m_scaleWeight = 0.0;
    double m_reportedWeight = 0.0;  // with the scale's noise
    double m_weightFlow = 0.0;      // g/s

    std::optional<SimulatedBengle> m_bengle;
    QTimer m_bengleTimer;  // what it does without being asked, also when idle
    bool m_milkProbe = false;

    // Plumbing state
    double m_plumbingVolume = 0.0;      // Water accumulated in hoses during preheat
    double m_plumbingPressure = 0.0;

    // Puck physics state
    double m_puckResistance = 4.0;
    double m_baseResistance = 4.0;  // Resistance before noise
    bool m_puckFilled = false;

    // Channeling simulation
    double m_channelIntensity = 0.0;  // 0-1
    double m_lastChannelTime = 0.0;

    // Ending phase tracking
    double m_endingStartTime = 0.0;
    double m_flowAtEndingStart = 0.0;
    double m_pressureAtEndingStart = 0.0;

    // Descale/clean simulation
    int m_descaleStep = 0;            // substate 8-12
    double m_descaleStepStart = 0.0;

    // Noise permutation table (for Perlin noise)
    std::array<int, 512> m_perm;
    uint32_t m_noiseSeed = 0;

    // ============ Physics Constants ============
    // Based on research from Coffee ad Astra, Barista Hustle, and espresso physics papers

    static constexpr double STEAM_RESTING_C = 25.0;  // the boiler with its heater off

    // Timing
    static constexpr double PREHEAT_DURATION = 5.0;       // seconds valve stays closed

    // Plumbing model (valve closed during preheat)
    // Water compresses in hoses, building pressure before valve opens
    static constexpr double PLUMBING_COMPLIANCE = 0.15;   // ml/bar
    static constexpr double PREHEAT_PUMP_FLOW = 2.5;      // ml/s pump rate during preheat

    // Puck resistance model (Darcy's law based)
    // R = k * P / Q - lower values = more flow at same pressure
    static constexpr double REFERENCE_DOSE = 18.0;        // grams
    static constexpr double REFERENCE_GRIND = 25.0;       // Grind setting where factor = 1.0
    static constexpr double BASELINE_RESISTANCE = 2.5;    // Fresh dry puck at reference dose/grind
    static constexpr double PEAK_RESISTANCE = 3.5;        // After coffee swells (~40% increase)
    static constexpr double MIN_RESISTANCE = 0.0;         // No minimum - test mode
    static constexpr double PUCK_FILL_VOLUME = 5.0;       // ml to saturate puck before dripping (18g dose fills ~5ml void space)

    // Resistance dynamics
    static constexpr double SWELLING_TIME = 5.0;          // Seconds for puck to fully swell
    static constexpr double DEGRADATION_RATE = 0.004;     // Resistance drop per ml water

    // Thermal model (75g steel group head)
    static constexpr double TEMP_RISE_RATE = 6.0;         // °C/s during preheat (with water flowing)
    static constexpr double TEMP_FALL_RATE = 0.3;         // °C/s cooling (thermal mass limits this)
    static constexpr double TEMP_APPROACH_RATE = 0.08;    // Exponential approach factor

    // System dynamics (pump, hoses, puck compression)
    static constexpr double PRESSURE_INERTIA = 0.4;       // Seconds to reach 63% of target
    static constexpr double FLOW_INERTIA = 0.3;           // Flow responds slightly faster
    static constexpr double MAX_PRESSURE = 12.0;          // DE1 pump maximum
    static constexpr double MAX_FLOW = 8.0;               // Vibration pump limit (ml/s)

    // Darcy's law constant: Flow = k * Pressure / Resistance
    static constexpr double DARCY_K = 1.8;

    // Yield curve (output vs input)
    // Once the puck is saturated, most water flows through as coffee — real espresso
    // extraction is ~85-90% efficient. 36ml SAV should produce ~30g in cup, not ~15g.
    static constexpr double DRIP_START_EFFICIENCY = 0.82; // Initial output/input ratio (puck already saturated)
    static constexpr double DRIP_MAX_EFFICIENCY = 0.92;
    static constexpr double EFFICIENCY_RAMP_ML = 8.0;     // ml output to reach max efficiency (fast — puck is already wet)

    // Noise characteristics - subtle for well-prepared puck
    static constexpr double NOISE_PRESSURE_AMP = 0.08;    // ±0.08 bar random variation
    static constexpr double NOISE_FLOW_AMP = 0.04;        // ±0.04 ml/s random variation
    static constexpr double NOISE_RESISTANCE_AMP = 0.03;  // ±3% resistance variation

    // Channeling disabled - simulates a well-prepared puck
    static constexpr double CHANNEL_PROBABILITY = 0.0;
    static constexpr double CHANNEL_DURATION = 1.5;       // (unused when probability is 0)
    static constexpr double CHANNEL_RESISTANCE_DROP = 0.15; // (unused when probability is 0)

    // Scale simulation
    static constexpr double COFFEE_DENSITY = 1.03;        // g/ml (dissolved solids increase density)
    static constexpr double SCALE_NOISE_AMP = 0.05;       // ±0.05g scale jitter

    // Ending: drip and vent after the pump stops.
    // Drip after the pump stops, as drip / flow-at-stop: the tablet's learned SAW lag
    // for D-Flow/Q was 0.92 s (1.08 g at 1.18 g/s, 2026-10-30).
    static constexpr double DRIP_TIME_CONSTANT_S = 0.9;
    static constexpr double PRESSURE_VENT_TIME_CONSTANT_S = 0.5;  // a guess, not measured
    // A real DE1 holds Espresso/Ending this long before reporting Idle, whether the
    // profile ran out or a stop was requested: 21 tablet shots (2026-10-30) went Idle
    // 4.4-6.1 s after the stop-at-weight stop, median 5.1 s.
    static constexpr double ENDING_SECONDS = 5.0;

    int m_tickCount = 0;  // For 5Hz sample output
    double m_steamPurgeSeconds = STEAM_PURGE_SECONDS;
    double m_preheatSeconds = PREHEAT_DURATION;
    double m_purgeStageSeconds = 2.0;  // a guess
};

#endif  // DECENZA_SIMULATOR
