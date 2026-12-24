#pragma once

#include "scaleflow.h"
#include <QObject>
#include <QThread>
#include <QList>
#include <QVector>
#include <QSet>
#include <QDateTime>
#include <functional>
#include <optional>

#include "core/logcollapse.h"
#include "stepexitarbiter.h"

// Runs on a dedicated worker thread so SAW and per-frame-exit decisions do not wait
// on main-thread congestion. Every slot arrives queued, so no locking is needed. stopNow
// is handled directly on this thread and posted to DE1Device at high priority (main.cpp);
// other signals leave queued.
// processWeight() comes at the scale's own rate (2-10 Hz) but NOT evenly: a transport
// may hand over several samples at once (the de-jitter block). setCurrentFrame() comes
// at ~5Hz from DE1 shot samples.
// stopNow -> DE1Device::stopOperationUrgent(); sawTriggered -> SAW learning;
// skipFrame -> DE1Device::skipToNextFrame(); flowRatesReady -> ShotTimingController.

class WeightProcessor : public QObject {
    Q_OBJECT

public:
    explicit WeightProcessor(QObject* parent = nullptr);

public slots:
    // measuredFlow: g/s as the scale itself measures it, used in place of the slope of the
    // weights. Such a scale may zero itself mid-shot, which a slope reads as negative flow.
    void processWeight(double weight, std::optional<double> measuredFlow = std::nullopt);
    void configure(double targetWeight, int preinfuseFrameCount,
                   QVector<double> frameExitWeights,
                   QVector<FrameExitCondition> frameExitConditions,
                   QVector<double> learningDrips, QVector<double> learningFlows,
                   bool sawConverged, double sensorLagSeconds = 0.38);
    // Also mid-shot, from the adjustment buttons.
    void setTargetWeight(double weight);
    // pressure/flow: firmware readings from the same DE1 shot sample, for the step-exit
    // arbiter. Defaulted for callers that only have a frame number.
    void setCurrentFrame(int frameNumber, double pressure = 0.0, double flow = 0.0);
    // True in EspressoPreheating, false on any other phase: widens stall detection to the
    // warm-up so the BLE connection-priority backoff can begin before the pour.
    void setShotCycleActive(bool active);
    void setTareComplete(bool complete);
    void startExtraction();
    void markExtractionStart();  // Flow start; idempotent, espresso-only
    void stopExtraction();
    // The PAIR of startExtraction: disarms on espresso-cycle exit even when
    // flow never began, which stopExtraction (gated on shotEnded) misses.
    void endShotCycle();
    void resetForRetare();  // Clear LSLR buffer after auto-tare during preheat
    // The offset is PER-SHOT, and every surface mirroring it (readout, MQTT, MCP, widget)
    // keeps subtracting it from the idle scale until cleared.
    // Called on shotProcessingReady, which TRIGGERS the save: the clear lands after the
    // save only because it is queued onto this worker while onShotEnded runs directly. A
    // direct same-thread connection would run before the shot is read. Not at
    // espresso-cycle exit either: that is emitted synchronously while shotEnded is queued,
    // so it would jump the drip samples and saved finalWeightG mid-capture. A mid-pour
    // disconnect, which never reaches shotEnded, clears here too (espressoCycleEnded
    // wiring in main.cpp).
    void clearPreShotZeroOffset();

#ifdef DECENZA_TESTING
public:
    // Test support: override wall-clock source. Must be called before moveToThread()
    // because std::function is not thread-safe for concurrent read/write.
    void setWallClock(std::function<qint64()> fn) {
        Q_ASSERT(thread() == QThread::currentThread());
        m_wallClock = std::move(fn);
    }
    // The committed cadence estimate. Asserted directly rather than through flow: the
    // estimate only reaches flow via the batched branch, so a flow-watching test would
    // pass on any evenly-paced feed.
    int estimatedIntervalMsForTesting() const { return m_estimatedIntervalMs; }
#endif

signals:
    // triggerMs: monotonic, for latency tracing.
    void stopNow(qint64 triggerMs);
    void sawTriggered(double weightAtStop, double flowRateAtStop, double targetWeight, double expectedDrip);
    void skipFrame(int frameNumber);
    void flowRatesReady(double weight, double flowRate, double flowRateShort);
    void untaredCupDetected();
    // The scale's own zero, seen to arrive. On the fire-and-forget tare paths (espresso,
    // hot water) MachineState::tareCompleted fires when the COMMAND goes out, tens of ms
    // before the zeroed sample, so a consumer re-anchoring on it still holds a pre-tare
    // reading. (They coincide on the wait-for-zero path in MachineState::tareScale().)
    // Not emitted when the wait is abandoned unobserved; see clearAwaitingTare().
    void tareLanded();
    // Published so surfaces reading the scale directly (readout, MQTT, MCP) subtract the
    // same zero and agree with what SAW stops on and what is saved as finalWeightG.
    // 0 clears it.
    void preShotZeroOffsetChanged(double offsetG);
    // BLE connection-priority backstop: no sample for > kScaleStaleMs while weight is
    // expected. Evaluated on the DE1 tick, so it fires while the scale is silent. Pure
    // observation, like the two below. Enforce mode ignores gapMs; observe mode logs it.
    void scaleFeedStalled(qint64 gapMs);
    // Once, on the stall→genuine-sample edge. gapMs: first post-silence sample minus
    // last pre-silence sample.
    void scaleFeedResumed(qint64 gapMs);
    // Once, when a suspected stall PERSISTS past kScaleStallConfirmMs with no resume.
    // This, not scaleFeedStalled, is what enforce mode latches on and observe mode
    // records as the real "would back off".
    void scaleFeedStallConfirmed(qint64 gapMs);

private:
    double computeLSLR(int windowMs) const { return ScaleFlow::slopeGps(m_weightSamples, windowMs); }
    // The one exit from the tare wait, so its fields cannot be half-cleared and the
    // pre-tare tally is always reported. zeroObserved: the zero arrived (tareLanded is
    // emitted), versus the grace after flow start ran out.
    void clearAwaitingTare(bool zeroObserved, qint64 wallClockMs, const QString& reason);
    void flushConstantSampleLog();
    double getExpectedDrip(double currentFlowRate) const;
    void checkScaleFeedStall(int frameNumber);
    // Clears the three stall fields together: a half-reset (confirmed without stale)
    // would gate the real enforce backoff.
    void resetStallTracking();
    // Clears the arrival-rate state together: a partial clear serves a discarded
    // measurement (see the reconnect branch in processWeight()). The current clock
    // STARTS a fresh window (mid-stream reconnect); 0 leaves calibration DORMANT until
    // the next sample opens one (per-shot resets). Never zero m_rateWindowStartMs
    // unconditionally: 0 is the "open a window" trigger, so the count would never reach
    // two and the estimate would stay uncalibrated.
    void resetRateCalibration(qint64 windowStartMs = 0);
    // Resets every per-shot diagnostic counter together; also arms m_djSummaryPending.
    void resetShotDiagnostics();

    // 1 s rolling window for LSLR
    QList<ScaleFlow::Sample> m_weightSamples;

    // Spike filter against single-packet BLE corruption (#610), active extractions only.
    // Auto-resets after 3 consecutive rejections to accept legitimate shifts.
    double m_lastRawWeight = 0;
    // The zero at flow start (markExtractionStart()). Write only through
    // setPreShotZeroOffset(): every reset must notify, or the mirroring surfaces keep
    // subtracting last shot's number.
    double m_preShotZeroOffset = 0.0;
    void setPreShotZeroOffset(double offsetG);
    bool m_hasLastWeight = false;
    int m_consecutiveRejections = 0;
    // Held from startExtraction()/resetForRetare() until the tare lands at the scale:
    // the step from a loaded portafilter to zero is the app's own doing, not corruption.
    // Ends on confirmed near-zero samples or, at the latest, kTareGraceSamplesAfterFlow
    // samples after flow starts.
    bool m_awaitingTare = false;
    // Grace arrivals left for a tare in flight when flow began. -1: no grace running;
    // 0: the last granted arrival is used and the next one ends the wait.
    int m_tareGraceSamples = -1;
    // Lets the untared-cup window start at the first sample this class would JUDGE, not
    // at flow start (see processWeight()). 0 until a wait ends.
    qint64 m_tareWaitEndedMs = 0;
    // Pre-tare samples the sanity check skipped this wait, reported when it ends.
    int m_preTareSamplesSkipped = 0;
    // A tared scale reads within a gram or two of zero; 5 g leaves room for drift
    // and a wet basket without being wide enough to swallow a real cup.
    static constexpr double kTareLandedThresholdG = 5.0;
    // Consecutive near-zero samples required before the tare is believed. Single-packet
    // corruption is the documented failure mode this filter exists for (#610), and we
    // support sixteen scale types whose behaviour around a tare is unmeasured — so one
    // packet must not be able to consume the exemption. Costs ~200 ms during preheat.
    static constexpr int kTareLandedConfirmations = 2;
    // The DE1 starts flow on its own schedule, so the app's tare can still be in transit
    // when extraction begins and those arrivals carry the OLD zero. Three logged #1837
    // incidents topped out at 3 such arrivals, so 3 + 1 margin — plus the confirmations,
    // since the wait must not end between the first near-zero sample and its
    // confirmation: the held sample does not overwrite the stale reading, so the
    // confirming zero would be judged a >100 g spike. Composed, not 6, so raising either
    // input keeps it long enough. Bounded: a genuinely untared cup never reads near zero,
    // and the wait must end so the per-frame exit and the untared-cup popup come back.
    static constexpr int kTareGraceSamplesAfterFlow = 4 + kTareLandedConfirmations;
    int m_tareLandedSamples = 0;

    // Same 2000ms as the de-jitter reconnect gap, kept separate so de-jitter tuning does
    // not move fault detection.
    static constexpr qint64 kScaleStaleMs = 2000;
    // A suspected stall CONFIRMS (enforce may latch) only after persisting this long.
    // PROVISIONAL: to be calibrated from PR Kulitorum/Decenza#1219 observe-mode data
    // (above the transient self-recovery cluster, below sustained stalls). Separate from
    // kScaleStaleMs so the suspected signal and the latch tune independently.
    static constexpr qint64 kScaleStallConfirmMs = 6000;
    bool m_scaleFeedStale = false;
    bool m_scaleStallConfirmed = false;
    // Last good sample before the current silent gap; 0 = no active stall.
    qint64 m_feedStallStartMs = 0;

    // State
    bool m_active = false;
    bool m_preheatActive = false;
    bool m_tareComplete = false;
    bool m_stopTriggered = false;
    int m_currentFrame = -1;
    qint64 m_extractionStartTime = 0;

    // Oscillation recovery (e.g. Bookoo mid-shot tare reset)
    bool m_oscillationDetected = false;  // true while waiting for scale to re-settle after oscillation
    bool m_oscillationIsPreTare = false; // the negative reading predates the tare landing, not a reset
    int m_settleCount = 0;               // consecutive near-zero readings since oscillation detected

    // De-jitter: compensates for main thread event batching (see processWeight comments)
    qint64 m_lastWallClockMs = 0;
    qint64 m_lastSampleTs = 0;          // Synthetic
    // 0 until the first rate window closes (~1 s); deliberately no single-gap seed,
    // see processWeight().
    int m_estimatedIntervalMs = 0;
    bool m_uncalibratedBatchWarned = false;  // Once per shot
    // Counts EVERY arrival, batched or not, so a bursty transport reports its true
    // cadence, not its inter-burst gap (counting only non-batched gaps inflated the
    // interval on the WiFi scale until synthetic timestamps outran wall-clock).
    qint64 m_rateWindowStartMs = 0;
    int m_rateWindowCount = 0;
    // Recent closed-window measurements; the MEDIAN of them is the estimate — see
    // processWeight() for why not the minimum. Three windows is the shortest run that
    // rejects one bad window while still following a genuine rate change.
    static constexpr int kRateRecentWindows = 3;
    int m_rateRecent[kRateRecentWindows] = {0, 0, 0};
    int m_rateRecentNext = 0;
    int m_rateRecentCount = 0;
    // Arrivals deep into the current burst; sizes the synthetic lead allowance so
    // burst length is not silently capped. Reset by the first non-batched arrival.
    int m_burstFrames = 0;
    // Per-shot de-jitter diagnostics; no decision reads them.
    int m_djArrivals = 0;
    int m_djBatchedArrivals = 0;
    int m_djMaxBurstFrames = 0;
    int m_djIntervalMinMs = 0;
    int m_djIntervalMaxMs = 0;
    int m_djBlindSamples = 0;
    // One summary per SHOT. stopExtraction() runs on MachineState::shotEnded, which
    // fires on any flowing-to-not-flowing edge — steam, hot water and flush
    // included — so without this latch a flush after a shot would log a second
    // summary carrying that shot's counters, indistinguishable from a real one.
    bool m_djSummaryPending = false;
    // A closing rate window this far from the committed estimate (percent) is worth
    // a line. Loose enough that ordinary jitter stays silent.
    static constexpr int kRateDisagreementPct = 15;
    // A WINDOW, not kChangesOnly: a source already gated on a problem wants its
    // repeats, which are evidence rather than reassurance (logcollapse.h).
    // 5 s sizes one transport hitch (a 2-3 s episode) to a line rather than
    // rate-limiting a bad feed — on a 31 h field log, 93 -> 45 with the bucket key.
    // EPISODIC: flushed by the first agreeing window, in processWeight().
    LogCollapse m_rateDisagreeLog{5000};

    // Log throttle timestamps — reset each shot so warnings are never suppressed at shot start
    qint64 m_lastTareWarnMs = 0;
    qint64 m_lastLowFlowLogMs = 0;
    // The #1176 constant-weight liveness diagnostic. A LogCollapse, not a 2 s throttle:
    // that set the emission rate, not the information rate (a 100 s static window
    // produced 50 identical lines; one submitted log carried 567). Flushed in
    // endShotCycle() and resetForRetare() so counts cannot cross shots.
    LogCollapse m_constantSampleLog{LogCollapse::kChangesOnly};
    bool m_flowBecameValidLogged = false;  // flowShort 0→valid, once
    bool m_untaredCupSignalled = false;   // Once per extraction
    // Consecutive samples meeting the untared-cup condition (weight>50g in the first 3s,
    // or a streak under way). Reset by any sample inconsistent with a heavy cup,
    // including a spike-rejected one reading near zero, so a stale reading cannot revive
    // a streak the real zero broke. Debounces the popup against one CORRUPT reading; the
    // #1837 stale pre-tare sample is m_awaitingTare's job (UNTARED_CUP_CONFIRM_SAMPLES).
    int m_highWeightStreakSamples = 0;

    // Configuration (set at shot start; m_targetWeight may be updated mid-shot via setTargetWeight)
    double m_targetWeight = 0;
    int m_preinfuseFrameCount = 0;  // SAW suppressed until m_currentFrame >= this
    QVector<double> m_frameExitWeights;
    // Parallel to m_frameExitWeights. Empty/None: no firmware exit, no arbitration.
    QVector<FrameExitCondition> m_frameExitConditions;
    // Latest cached firmware sensor readings (DE1 tick, ~5Hz) for the arbiter.
    double m_currentPressure = 0.0;
    double m_currentFlow = 0.0;

    // SAW learning data snapshot (filtered to current scale type at configure time)
    QVector<double> m_learningDrips;
    QVector<double> m_learningFlows;
    bool m_sawConverged = false;
    double m_sensorLagSeconds = 0.38;  // SettingsCalibration::sensorLag(), for the first-shot default

    // Per-frame exit tracking (avoid duplicate skip commands)
    QSet<int> m_frameWeightSkipSent;

    // Prevents a double frame-advance on mixed (weight + firmware exit) frames.
    StepExitArbiter m_stepExitArbiter;

    // Wall-clock source (injectable for testing — avoids 77s of QTest::qWait)
    std::function<qint64()> m_wallClock = [] { return QDateTime::currentMSecsSinceEpoch(); };
};
