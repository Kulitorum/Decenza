#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QDateTime>
#include <QSet>
#include <optional>

#include "settlingconstants.h"
#include "../profile/profile.h"

class DE1Device;
class ScaleDevice;
class Settings;
class MachineState;
struct ShotSample;

// Shot clock, tare state, weight timestamps, and the settling pass after a SAW stop.
// Stop and weight-exit decisions run in WeightProcessor.
class ShotTimingController : public QObject {
    Q_OBJECT
    Q_PROPERTY(double shotTime READ shotTime NOTIFY shotTimeChanged)
    Q_PROPERTY(bool tareComplete READ isTareComplete NOTIFY tareCompleteChanged)
    Q_PROPERTY(double currentWeight READ currentWeight NOTIFY weightChanged)
    Q_PROPERTY(bool sawSettling READ isSawSettling NOTIFY sawSettlingChanged)

public:
    enum class TareState { Idle, Complete };
    Q_ENUM(TareState)

    explicit ShotTimingController(DE1Device* device, QObject* parent = nullptr);

    // Properties
    double shotTime() const;
    // Receive-time mapping shared by asynchronous sensors, including SAW settling.
    std::optional<double> sensorTime(qint64 receivedAtMs) const;
    double extractionDuration() const { return m_extractionEndTime; }
    bool isTareComplete() const { return m_tareState == TareState::Complete; }
    double currentWeight() const { return m_weight; }
    bool isSawSettling() const { return m_sawSettling; }

    // Configuration
    void setScale(ScaleDevice* scale);
    void setSettings(Settings* settings);
    void setMachineState(MachineState* machineState);
    void setCurrentProfile(const Profile* profile);

    // Shot lifecycle
    void startShot();   // Called when espresso cycle starts
    void endShot();

    // Transition reason tracking
    bool wasWeightExit(int frameNumber) const { return m_weightExitFrames.contains(frameNumber); }

    // #1161: backed by m_stopAtWeightTriggered, reset ONLY in startShot() after the
    // settling-cancel emit that saves the prior shot — NOT m_sawTriggeredThisShot,
    // which every settle-end path clears *before* emitting shotProcessingReady, so
    // the synchronous save would read false.
    bool wasSawTriggered() const { return m_stopAtWeightTriggered; }
    // The target the last weight stop used, 0 without one. Not the start-of-shot target when it
    // was changed during the shot.
    double targetWeightAtStop() const { return m_targetWeightAtStop; }

    // Data ingestion
    void onShotSample(const ShotSample& sample, double pressureGoal, double flowGoal,
                      double tempGoal, int frameNumber, bool isFlowMode);
    // Called by WeightProcessor (via QueuedConnection from worker thread)
    void onWeightSample(double weight, double flowRate, double flowRateShort = 0);

    // From WeightProcessor::preShotZeroOffsetChanged. Cleared after each shot is saved.
    void setAppliedZeroOffset(double offsetG) { m_appliedZeroOffsetG = offsetG; }

    // Queued from WeightProcessor.
    void onSawTriggered(double weightAtStop, double flowRateAtStop, double targetWeight, double expectedDrip = 0.0);

    // The machine ended the shot by itself. It does not say why, so this counts as its weight
    // stop when the cup is within the expected drip of the target. The shot then settles as
    // after an app stop but teaches nothing, since the app did not time it.
    void recordMachineStop(double targetWeight);

    void recordWeightExit(int frameNumber);

    // Tare control
    void tare();

    // Hot water started while the last espresso is still settling. Ends settling
    // before the hot water's tare can reach the reading; see SAW_LEARNING.md.
    void endSettlingForHotWater();

signals:
    void extractionClockStarted();
    void shotTimeChanged();
    void tareCompleteChanged();
    void weightChanged();
    void sawSettlingChanged();

    // Unified sample output (all data with consistent timestamp)
    void sampleReady(double time, double pressure, double flow, double temp,
                     double pressureGoal, double flowGoal, double tempGoal,
                     int frameNumber, bool isFlowMode);
    void weightSampleReady(double time, double weight, double flowRate);
    void weightBaselineReady(double time, double weight);
    void weightSourceUsed(const QString& source);
    // By the app or by the machine itself.
    void stoppedAtWeight();

    // drip: grams that landed after the stop.
    void sawLearningComplete(double drip, double flowAtStop, double overshoot, double expectedDrip);

    // Immediately without SAW, otherwise after settling.
    void shotProcessingReady();

private slots:
    void onDisplayTimerTick();
    void onSettlingComplete();

private:
    QString servingWeightSource() const;
    void recordStop(double weightAtStop, double flowRateAtStop, double targetWeight);
    void startSettlingTimer();
    // Ends settling, unless a disturbed reading is still waiting for the sample that
    // would confirm it -- then the scale went quiet mid-disturbance.
    void completeSettling();
    // `disturbance` is None for a cup lift.
    void abandonSettling(double reading, double flowShort, Settling::SettleDisturbance disturbance);
    void finishAbandonedSettle(double savedG);
    void tracePostSettle(double weight);
    void flushPostSettleTrace(const QString& reason = QString());
    QString postSettleEndReason() const;

    DE1Device* m_device = nullptr;
    QPointer<ScaleDevice> m_scale;
    Settings* m_settings = nullptr;
    MachineState* m_machineState = nullptr;
    const Profile* m_currentProfile = nullptr;

    // Timing state (wall clock)
    double m_currentTime = 0;      // seconds; advances during settling for the graph
    double m_extractionEndTime = 0; // Frozen at extraction end (for timer display and saved duration)
    bool m_shotActive = false;

    // Weight state
    double m_weight = 0;
    double m_flowRate = 0;
    double m_smoothedFlowRate = 0.0;
    bool m_flowRateInitialized = false;
    bool m_stopAtWeightTriggered = false;
    QSet<int> m_weightExitFrames;
    int m_currentFrameNumber = -1;
    bool m_extractionStarted = false;

    // SAW learning state
    bool m_sawTriggeredThisShot = false;
    bool m_machineStopped = false;
    double m_flowRateAtStop = 0.0;
    double m_weightAtStop = 0.0;
    double m_targetWeightAtStop = 0.0;
    double m_expectedDripAtStop = 0.0;
    QTimer m_settlingTimer;
    bool m_sawSettling = false;  // event-based, not timer-backed
    double m_lastStableWeight = 0.0;
    qint64 m_lastWeightChangeTime = 0; // ms
    double m_settlingPeakWeight = 0.0; // for cup-lift detection
    double m_settleStartWeight = 0.0;  // m_weight when settling began; see Settling::settleBaseG()
    double m_settleFlowRefGps = -1.0;  // Settling::settleFlowRefGps(), set on the first sample
    bool m_settleAmountCheck = true;   // the profile's drip is bounded (espresso group)
    int m_disturbedRun = 0;            // consecutive disturbed settling samples
    Settling::RateRiseRecovery m_settleRateRecovery;
    // The first of them, held until the next sample decides whether it was a glitch.
    double m_pendingReadingG = 0.0;
    double m_pendingFlowGps = 0.0;
    Settling::SettleDisturbance m_pendingDisturbance = Settling::SettleDisturbance::None;

    // Rolling average for settling stability detection: tolerates oscillation by
    // checking whether the average has stopped drifting. Scale cadences vary 4–10 Hz
    // (Decent v1 ~4 Hz, most WiFi/v2 scales ~10 Hz); the window absorbs one full
    // BLE drop-out without losing the trend.
    // Both "drip still ongoing" log sites throttle on this interval; unthrottled,
    // one fires every 50 ms tick and the other per sample — 100+ lines a shot.
    static constexpr int DRIP_ONGOING_LOG_THROTTLE_MS = 1000;
    double m_settlingWindow[Settling::SETTLING_WINDOW_SIZE] = {};
    int m_settlingWindowCount = 0;
    int m_settlingWindowIndex = 0;
    double m_lastSettlingAvg = 0.0;
    // Most recent rolling-window avg observed while the stability gate held
    // (drift < SETTLING_AVG_THRESHOLD, weight ≤ avg + SETTLING_ABOVE_AVG_MARGIN,
    // avg ≥ m_weightAtStop − 0.5) for at least SETTLING_CLEAN_CAPTURE_MS. The
    // cup-removal fallback when the cup is lifted before SETTLING_STABLE_MS.
    // 0 ⇒ none observed yet this settling cycle.
    double m_lastCleanSettlingAvg = 0.0;
    qint64 m_settlingAvgStableSince = 0; // When the rolling avg stopped drifting
    qint64 m_lastDripOngoingLogMs = 0;

    // After-settle trace: one DEBUG line per shot with the reading for 5 s after the
    // saved weight was taken, to see whether it kept moving. Sample-driven, no timer.
    static constexpr int POST_SETTLE_TRACE_S = 5;
    struct PostSettleTrace {
        double savedG;
        double zeroOffsetG;  // the offset the saved value was corrected by
        qint64 startMs;
        int nextSecond = 1;
        QString text;
        double lastG = 0;
        double maxRiseG = 0;
        double largestStepG = 0;
        double elapsedSec = 0;
    };
    std::optional<PostSettleTrace> m_postSettle;
    double m_appliedZeroOffsetG = 0.0;

    // Tare state machine
    TareState m_tareState = TareState::Idle;

    // Display timer (for smooth UI updates between BLE samples)
    QTimer m_displayTimer;
    qint64 m_displayTimeBase = 0;

#ifdef DECENZA_TESTING
    friend class tst_Settling;
#endif
};
