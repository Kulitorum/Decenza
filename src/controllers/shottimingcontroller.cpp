#include "core/diagnosticlogging.h"
#include "shottimingcontroller.h"
#include "../ble/de1device.h"
#include "../ai/portaltailanalyzer.h"
#include "../ble/scaledevice.h"
#include "../core/settings.h"
#include "../machine/machinestate.h"
#include "../machine/sawlogging.h"
#include "../profile/profile.h"
#include <QDebug>
#include <QScopeGuard>
#include <cmath>

using namespace Settling;

// Aliases, not copies — see sawlogging.h. "Timing" as the source: this file owns
// the stop decision and the settling pass that follows it, as distinct from the
// learning store ([SAW][Learning]) and the weight worker ([SAW][Worker]).
#define SAWT_LOG(msg)  SAW_LOG_STDERR("Timing", msg)
#define SAWT_INFO(msg) SAW_INFO_STDERR("Timing", msg)
#define SAWT_WARN(msg) SAW_WARN_STDERR("Timing", msg)

namespace {
enum class SettledBy { Stillness, Silence, Average };

// One wording per criterion, whichever path (sample or timer) completes it.
QString settledLine(SettledBy by, double settledG, qint64 heldMs, bool byTimer, double currentG = 0.0)
{
    QString line;
    switch (by) {
    case SettledBy::Stillness:
        line = QStringLiteral("Weight stabilized at %1 g (stable for %2 ms")
                   .arg(settledG, 0, 'f', 2).arg(heldMs);
        break;
    case SettledBy::Silence:
        line = QStringLiteral("Weight stabilized at %1 g (no change for %2 ms")
                   .arg(settledG, 0, 'f', 2).arg(heldMs);
        break;
    case SettledBy::Average:
        line = QStringLiteral("Weight settled by avg at %1 g (avg stable for %2 ms, current %3 g")
                   .arg(settledG, 0, 'f', 1).arg(heldMs).arg(currentG, 0, 'f', 2);
        break;
    }
    if (byTimer)
        line += QStringLiteral(", detected by timer");
    return line + QLatin1Char(')');
}
}  // namespace

ShotTimingController::ShotTimingController(DE1Device* device, QObject* parent)
    : QObject(parent)
    , m_device(device)
{
    m_displayTimer.setInterval(50);
    connect(&m_displayTimer, &QTimer::timeout, this, &ShotTimingController::onDisplayTimerTick);

    // Interval set by startSettlingTimer().
    m_settlingTimer.setSingleShot(true);
    connect(&m_settlingTimer, &QTimer::timeout, this, &ShotTimingController::completeSettling);
}

double ShotTimingController::shotTime() const
{
    if (!m_extractionStarted) {
        return 0.0;
    }
    // Wall clock during active extraction only. During settling the frozen
    // extraction end time stops the display at the right duration (graph
    // timestamps are computed separately in onShotSample/onWeightSample).
    if (m_shotActive && m_displayTimeBase > 0) {
        qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_displayTimeBase;
        return elapsed / 1000.0;
    }
    if (m_extractionEndTime > 0) {
        return m_extractionEndTime;
    }
    return m_currentTime;
}

std::optional<double> ShotTimingController::sensorTime(qint64 receivedAtMs) const
{
    if (!m_extractionStarted || m_displayTimeBase <= 0 || (!m_shotActive && !m_sawSettling))
        return std::nullopt;
    const double time = (receivedAtMs - m_displayTimeBase) / 1000.0;
    return time >= 0 ? std::optional<double>(time) : std::nullopt;
}

QString ShotTimingController::servingWeightSource() const
{
    using WeightSource = PortalTailAnalyzer::WeightSource;
    if (!m_scale || !m_scale->isConnected() || m_scale->isSimulated())
        return PortalTailAnalyzer::weightSourceToString(WeightSource::Unknown);
    return PortalTailAnalyzer::weightSourceToString(
        m_scale->isFlowScale() ? WeightSource::FlowScaleVirtual : WeightSource::PhysicalScale);
}

void ShotTimingController::setScale(ScaleDevice* scale)
{
    // Signal connections to scale are managed externally in main.cpp
    m_scale = scale;
}

void ShotTimingController::setSettings(Settings* settings)
{
    m_settings = settings;
}

void ShotTimingController::setMachineState(MachineState* machineState)
{
    m_machineState = machineState;
}

void ShotTimingController::setCurrentProfile(const Profile* profile)
{
    m_currentProfile = profile;
}

void ShotTimingController::startShot()
{
    flushPostSettleTrace(postSettleEndReason());
    // A new shot during settling: emit shotProcessingReady so the previous shot is
    // saved before the reset. m_extractionEndTime must survive until then, because
    // onShotEnded() reads extractionDuration() synchronously.
    if (m_sawSettling) {
        SAWT_WARN(QStringLiteral("Cancelling settling timer - new shot started, saving previous shot"));
        m_sawTriggeredThisShot = false;
        m_sawSettling = false;
        m_settlingTimer.stop();
        m_displayTimer.stop();
        emit sawSettlingChanged();
        emit shotProcessingReady();
    }

    // Safe now — the previous shot has been saved above.
    m_currentTime = 0;
    m_extractionEndTime = 0;
    m_shotActive = true;

    // Reset weight state
    m_weight = 0;
    m_flowRate = 0;
    m_smoothedFlowRate = 0.0;
    m_flowRateInitialized = false;
    m_stopAtWeightTriggered = false;
    m_weightExitFrames.clear();
    m_currentFrameNumber = -1;
    m_extractionStarted = false;

    // Reset SAW learning state
    m_sawSettling = false;
    m_sawTriggeredThisShot = false;
    m_machineStopped = false;
    m_flowRateAtStop = 0.0;
    m_weightAtStop = 0.0;
    m_targetWeightAtStop = 0.0;
    m_expectedDripAtStop = 0.0;
    m_lastStableWeight = 0.0;
    m_lastWeightChangeTime = 0;
    m_settlingPeakWeight = 0.0;
    m_settleStartWeight = 0.0;
    m_settleFlowRefGps = -1.0;
    m_disturbedRun = 0;
    m_settleRateRecovery = {};
    m_lastCleanSettlingAvg = 0.0;

    m_tareState = TareState::Idle;

    m_displayTimeBase = QDateTime::currentMSecsSinceEpoch();
    m_displayTimer.start();

    emit shotTimeChanged();
    emit tareCompleteChanged();
    emit weightChanged();
}

void ShotTimingController::endShot()
{
    // shotEnded also fires for flush/steam/hot water; only startShot() (espresso) sets this.
    const bool wasEspresso = m_shotActive;
    m_shotActive = false;
    // m_currentTime is the last Pouring sample: Ending-phase samples never reach
    // onShotSample.
    m_extractionEndTime = m_currentTime;

    if (m_sawTriggeredThisShot) {
        startSettlingTimer();
        // The shot's end arrives queued, so hot water started at the Idle report
        // can already be pouring; its flow-start call found no settle to end.
        // End this one now, before the water's tare lands.
        if (m_machineState && m_machineState->phase() == MachineState::Phase::HotWater) {
            endSettlingForHotWater();
            emit shotTimeChanged();
            return;
        }
        // Display timer keeps running for the graph; shotProcessingReady
        // follows settling.
        SAWT_LOG(QStringLiteral("Triggered - waiting for weight to settle before processing shot"));
    } else {
        m_displayTimer.stop();
        if (wasEspresso)
            SAWT_LOG(QStringLiteral("Shot ended without a stop-at-weight trigger — processing it now"));
        emit shotProcessingReady();
    }

    emit shotTimeChanged();
}

void ShotTimingController::onShotSample(const ShotSample& sample, double pressureGoal,
                                         double flowGoal, double tempGoal,
                                         int frameNumber, bool isFlowMode)
{
    // Keep capturing samples during settling (shows pressure/flow declining after stop)
    bool isSettling = m_sawSettling;
    if (!m_shotActive && !isSettling) {
        return;
    }

    if (!isSettling && frameNumber != m_currentFrameNumber) {
        if (m_currentProfile && frameNumber >= 0 && frameNumber < m_currentProfile->steps().size()) {
            const auto& frame = m_currentProfile->steps()[frameNumber];
            DIAG_DEBUG(SHOT, "ShotTimingController") << "FRAME CHANGE:" << m_currentFrameNumber << "->" << frameNumber
                     << "name:" << frame.name << "exitWeight:" << frame.exitWeight;
        }
        m_currentFrameNumber = frameNumber;

        // Extraction starts on the first frame we see. The DE1 may skip preheating
        // frames (0-1) if the group is already hot, jumping straight to frame 2+.
        if (!m_extractionStarted) {
            m_extractionStarted = true;
            m_displayTimeBase = QDateTime::currentMSecsSinceEpoch();
            emit extractionClockStarted();
            DIAG_DEBUG(SHOT, "ShotTimingController") << "EXTRACTION STARTED at frame" << frameNumber;
        }
    }

    double time = (QDateTime::currentMSecsSinceEpoch() - m_displayTimeBase) / 1000.0;
    m_currentTime = time;

    // shotTimeChanged deferred to ShotDataModel's 33ms flush timer (avoid blocking BLE handler)

    emit sampleReady(time, sample.groupPressure, sample.groupFlow, sample.headTemp,
                     pressureGoal, flowGoal, tempGoal, frameNumber, isFlowMode);

    // Weight is cached from onWeightSample and emitted here with the same timestamp
    // as the other curves. The LSLR smoother stays clean through the Ending phase,
    // so the real flow is emitted; it decays to zero as dripping stops.
    if (m_extractionStarted && m_weight >= 0.1) {
        emit weightSampleReady(time, m_weight, m_flowRate);
    }
}

void ShotTimingController::onWeightSample(double weight, double flowRate, double flowRateShort)
{
    if (m_sawSettling) {
        // The upward twins of a cup lift: more weight than drip can add, or weight
        // arriving faster than drip can run. A hand left on the cup reads this way (Oct
        // 2026: 36 g of coffee climbed to 57 g and was saved). A lone disturbed sample is
        // dropped, not acted on: one corrupted packet is not a hand, and feeding it to
        // the window would break the stability gate.
        if (m_settleFlowRefGps < 0.0)
            m_settleFlowRefGps = settleFlowRefGps(m_flowRateAtStop, flowRateShort);
        const SettleDisturbance candidate = classifySettleSample(
            weight, flowRateShort, settleBaseG(m_weightAtStop, m_settleStartWeight),
            m_flowRateAtStop, m_settleFlowRefGps, m_settleAmountCheck);
        const SettleDisturbance disturbance = m_settleRateRecovery.filter(
            candidate, weight, m_weight, m_disturbedRun > 0, m_pendingReadingG);
        m_disturbedRun = disturbance != SettleDisturbance::None ? m_disturbedRun + 1 : 0;
        if (m_disturbedRun > 0 && m_disturbedRun < DISTURBED_SAMPLES) {
            m_pendingReadingG = weight;
            m_pendingFlowGps = flowRateShort;
            m_pendingDisturbance = disturbance;
            return;
        }

        if (weight > m_settlingPeakWeight) {
            m_settlingPeakWeight = weight;
        }

        // Cup removal: any drop of CUP_REMOVED_DROP_G below the settling peak, which
        // catches a multi-step removal. Drip only ADDS weight, so the drop alone is the
        // signal; a lift reads as the cup's tared-out mass, tens of grams negative
        // (shot 5470 logged -28.0), so no minimum weight is required.
        //
        // A lift landing near ZERO on a small shot is a sub-20 g drop and gets through;
        // lowering the threshold needs a corpus, and the settling corpus has no cup-lift.
        if (disturbance != SettleDisturbance::None || isCupLift(weight, m_settlingPeakWeight)) {
            abandonSettling(weight, flowRateShort, disturbance);
            return;
        }

        emit weightSourceUsed(servingWeightSource());
        m_weight = weight;
        m_flowRate = flowRate;
        emit weightChanged();

        // Graph the drip on the wall clock; shotTime() is frozen at extraction end.
        double time = (QDateTime::currentMSecsSinceEpoch() - m_displayTimeBase) / 1000.0;
        emit weightSampleReady(time, weight, flowRate);

        m_settlingWindow[m_settlingWindowIndex] = weight;
        m_settlingWindowIndex = (m_settlingWindowIndex + 1) % SETTLING_WINDOW_SIZE;
        if (m_settlingWindowCount < SETTLING_WINDOW_SIZE)
            m_settlingWindowCount++;

        qint64 now = QDateTime::currentMSecsSinceEpoch();

        double delta = qAbs(weight - m_lastStableWeight);
        qint64 stableMs = now - m_lastWeightChangeTime;
        // How long the run this sample BROKE had lasted, or -1. `stableMs` is zeroed
        // below on a moving sample, so this keeps the length for the log. Only a
        // NEAR-MISS (half the threshold) is logged: during a drip most samples move,
        // and logging each would add ~100 redundant lines a shot.
        qint64 endedStillMs = -1;
        if (delta >= SETTLING_STILL_DELTA_G) {
            m_lastStableWeight = weight;
            m_lastWeightChangeTime = now;
            // The run of stillness ends AT this sample, so it is 0 ms long. Left
            // stale, the fast path below would record a sample that MOVED the scale
            // as the settled weight.
            //
            // A real disturbance can reach here: an increase within
            // maxPlausibleDripG() of the stop weight, or a drop under
            // CUP_REMOVED_DROP_G.
            if (stableMs >= SETTLING_STABLE_MS / 2)
                endedStillMs = stableMs;
            stableMs = 0;
        }

        double avg = 0;
        for (int i = 0; i < m_settlingWindowCount; i++)
            avg += m_settlingWindow[i];
        avg /= m_settlingWindowCount;

        double avgDrift = qAbs(avg - m_lastSettlingAvg);

        // Only a broken stability run explains a delay; routine samples are in the shot data.
        if (endedStillMs >= 0) {
            SAWT_LOG(QStringLiteral("Stillness interrupted: weight=%1 g delta=%2 g avg=%3 g drift=%4 g endedStableMs=%5")
                         .arg(weight, 0, 'f', 1).arg(delta, 0, 'f', 2).arg(avg, 0, 'f', 1)
                         .arg(avgDrift, 0, 'f', 2).arg(endedStillMs));
        }

        // Fast path: absolute stillness
        if (stableMs >= SETTLING_STABLE_MS) {
            SAWT_INFO(settledLine(SettledBy::Stillness, weight, stableMs, false));
            completeSettling();
        }
        // Rolling average path: tolerates oscillations
        else if (m_settlingWindowCount >= SETTLING_WINDOW_SIZE) {
            // Sanity guard: drip only adds weight, so the settled average must be
            // at least the weight when SAW triggered.  If it's below, the scale is
            // still recovering from pump-vibration artifacts — don't declare stable.
            bool avgBelowStop = (m_weightAtStop > 0 && avg < m_weightAtStop - SETTLING_AVG_BELOW_STOP_G);

            // Drip-still-ongoing guard: a weight well above the rolling average means
            // the window still holds earlier drip samples and the average is lagging.
            // A slow drip (e.g. 0.15 g/sample at 4Hz) drifts just below
            // SETTLING_AVG_THRESHOLD, so the drift check alone is insufficient.
            bool weightAboveAvg = (weight > avg + SETTLING_ABOVE_AVG_MARGIN);

            if (avgDrift < SETTLING_AVG_THRESHOLD && !avgBelowStop && !weightAboveAvg) {
                if (m_settlingAvgStableSince == 0)
                    m_settlingAvgStableSince = now;

                qint64 avgStableMs = now - m_settlingAvgStableSince;
                // Capture the clean avg only after the gate has held continuously
                // for SETTLING_CLEAN_CAPTURE_MS (#1280). Capturing on every gate fire
                // caught transient averages nowhere near the true cup weight: a scan
                // of 953 real shots found 2 such false positives vs 2 real recoveries.
                if (avgStableMs >= SETTLING_CLEAN_CAPTURE_MS) {
                    if (m_lastCleanSettlingAvg <= 0.0) {
                        SAWT_LOG(QStringLiteral("First clean-avg capture at %1 g "
                                                "(gate held %2 ms, SAW trigger %3 g)")
                                     .arg(avg, 0, 'f', 1).arg(avgStableMs)
                                     .arg(m_weightAtStop, 0, 'f', 1));
                    }
                    m_lastCleanSettlingAvg = avg;
                }
                if (avgStableMs >= SETTLING_STABLE_MS) {
                    SAWT_INFO(settledLine(SettledBy::Average, avg, avgStableMs, false, weight));
                    m_weight = avg;
                    completeSettling();
                }
            } else {
                if (avgBelowStop && m_settlingAvgStableSince > 0)
                    SAWT_LOG(QStringLiteral("Avg %1 g below stop weight %2 g - not settling yet")
                                 .arg(avg, 0, 'f', 1).arg(m_weightAtStop, 0, 'f', 1));
                if (weightAboveAvg && m_settlingAvgStableSince > 0) {
                    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                    if (nowMs - m_lastDripOngoingLogMs >= DRIP_ONGOING_LOG_THROTTLE_MS) {
                        SAWT_LOG(QStringLiteral("Weight %1 g still above avg %2 g - drip still ongoing")
                                     .arg(weight, 0, 'f', 1).arg(avg, 0, 'f', 1));
                        m_lastDripOngoingLogMs = nowMs;
                    }
                }
                m_settlingAvgStableSince = 0;
            }
            m_lastSettlingAvg = avg;
        } else {
            m_lastSettlingAvg = avg;
        }

        return;
    }

    if (m_postSettle)
        tracePostSettle(weight);

    if (!m_shotActive || !m_extractionStarted) {
        return;
    }

    emit weightSourceUsed(servingWeightSource());
    m_weight = weight;

    // Apply EMA smoothing to flow rate for display/recording (alpha=0.3, ~0.6s at 5Hz)
    // Combined with 1s LSLR window gives ~1.6s effective smoothing
    constexpr double alpha = 0.3;
    if (!m_flowRateInitialized) {
        m_smoothedFlowRate = flowRate;
        m_flowRateInitialized = true;
    } else {
        m_smoothedFlowRate = alpha * flowRate + (1.0 - alpha) * m_smoothedFlowRate;
    }
    m_flowRate = m_smoothedFlowRate;

    // Preserve measured pre-drip baselines; onShotSample only publishes positive weights.
    if (std::abs(weight) < 0.1)
        emit weightBaselineReady((QDateTime::currentMSecsSinceEpoch() - m_displayTimeBase) / 1000.0, weight);
    emit weightChanged();

    // Weight is graphed from onShotSample. SOW and per-frame weight checks run in
    // WeightProcessor on its own worker thread, off the main thread's stop path.
}

// The first sample at or after each whole second since the save, labelled with its
// actual elapsed time so a gap in the feed cannot put a value on the wrong second.
// The shot's zero correction is cleared once it is saved, so each sample is put back
// into the saved value's frame (emitted = raw - applied offset).
void ShotTimingController::tracePostSettle(double weight)
{
    PostSettleTrace& t = *m_postSettle;
    const qint64 elapsedMs = QDateTime::currentMSecsSinceEpoch() - t.startMs;
    if (elapsedMs > (POST_SETTLE_TRACE_S + 2) * 1000) {
        flushPostSettleTrace(QStringLiteral("scale feed paused"));
        return;
    }
    const double w = weight + m_appliedZeroOffsetG - t.zeroOffsetG;
    if (w < t.savedG - CUP_REMOVED_DROP_G) {
        t.text += QStringLiteral("  dropped over %1 g at +%2s (cup lifted or re-tared)")
                      .arg(CUP_REMOVED_DROP_G, 0, 'f', 0).arg(elapsedMs / 1000.0, 0, 'f', 1);
        flushPostSettleTrace();
        return;
    }
    t.largestStepG = qMax(t.largestStepG, w - t.lastG);
    t.maxRiseG = qMax(t.maxRiseG, w - t.savedG);
    t.lastG = w;
    t.elapsedSec = elapsedMs / 1000.0;
    if (elapsedMs < t.nextSecond * 1000)
        return;
    t.text += QStringLiteral("  +%1s %2").arg(elapsedMs / 1000.0, 0, 'f', 1).arg(w, 0, 'f', 1);
    t.nextSecond = static_cast<int>(elapsedMs / 1000) + 1;
    if (t.nextSecond > POST_SETTLE_TRACE_S)
        flushPostSettleTrace();
}

// Why an unfinished trace is being closed when the next shot starts.
QString ShotTimingController::postSettleEndReason() const
{
    if (!m_postSettle)
        return QString();
    const qint64 elapsedMs = QDateTime::currentMSecsSinceEpoch() - m_postSettle->startMs;
    return elapsedMs <= POST_SETTLE_TRACE_S * 1000 ? QStringLiteral("cut short by the next shot")
                                                   : QStringLiteral("scale feed stopped");
}

void ShotTimingController::flushPostSettleTrace(const QString& reason)
{
    if (!m_postSettle)
        return;
    if (!m_postSettle->text.isEmpty() || !reason.isEmpty()) {
        SAWT_LOG(QStringLiteral("After settle (saved %1 g):%2%3")
                     .arg(m_postSettle->savedG, 0, 'f', 1)
                     .arg(m_postSettle->text,
                          reason.isEmpty() ? QString() : QStringLiteral("  (%1)").arg(reason)));
    }
    // Diagnostic only: neither a slow rise nor cup contact certifies a new beverage yield.
    if (m_postSettle->maxRiseG >= 0.5) {
        const auto& t = *m_postSettle;
        const auto savedAt = QDateTime::fromMSecsSinceEpoch(t.startMs);
        SAWT_INFO(QStringLiteral("Post-save weight changed: outcome=unverified-change settledAt=%1 "
                                 "savedG=%2 laterG=%3 deltaG=%4 maxRiseG=%5 largestStepG=%6 elapsedSec=%7 "
                                 "savedYieldUnchanged=true learningUnchanged=true")
            .arg(savedAt.toOffsetFromUtc(savedAt.offsetFromUtc()).toString(Qt::ISODate))
            .arg(t.savedG, 0, 'f', 1).arg(t.lastG, 0, 'f', 1)
            .arg(t.lastG - t.savedG, 0, 'f', 1).arg(t.maxRiseG, 0, 'f', 1).arg(t.largestStepG, 0, 'f', 1)
            .arg(t.elapsedSec, 0, 'f', 1));
    }
    m_postSettle.reset();
}

void ShotTimingController::tare()
{
    if (m_scale && m_scale->isConnected()) {
        m_scale->tare();
        m_scale->resetFlowCalculation();  // Avoid flow rate spikes after tare
    }

    // Fire-and-forget: weight samples are ignored until extraction starts anyway.
    m_weight = 0;
    m_tareState = TareState::Complete;
    emit tareCompleteChanged();
    emit weightChanged();
}

void ShotTimingController::onDisplayTimerTick()
{
    // shotTimeChanged deferred to ShotDataModel's 33ms flush timer

    // Check settling stability here (in case scale stops sending samples)
    if (m_sawSettling && m_lastWeightChangeTime > 0) {
        qint64 now = QDateTime::currentMSecsSinceEpoch();

        // Fast path: no weight samples at all for SETTLING_STABLE_MS — apply drip guard
        // using the rolling average to catch BLE packet loss during an active drip.
        qint64 stableMs = now - m_lastWeightChangeTime;
        if (stableMs >= SETTLING_STABLE_MS) {
            double avg = 0;
            for (int i = 0; i < m_settlingWindowCount; i++)
                avg += m_settlingWindow[i];
            if (m_settlingWindowCount > 0)
                avg /= m_settlingWindowCount;
            if (stableMs >= SETTLING_SILENCE_OVERRIDE_MS) {
                // Weight hasn't changed by 0.1g in 2+ seconds — definitely stable.
                // The rolling avg is polluted by early rising samples and can't
                // catch up without new readings, so bypass the avg margin check.
                SAWT_INFO(settledLine(SettledBy::Silence, m_weight, stableMs, true));
                completeSettling();
            } else if (m_settlingWindowCount > 0 && m_weight > avg + SETTLING_ABOVE_AVG_MARGIN) {
                // BLE silence during potential active drip (1-2s): weight above
                // rolling avg. Wait for more samples before declaring stable.
                if (now - m_lastDripOngoingLogMs >= DRIP_ONGOING_LOG_THROTTLE_MS) {
                    SAWT_LOG(QStringLiteral("Timer: silent but weight %1 g still above avg %2 g "
                                            "- drip may still be ongoing")
                                .arg(m_weight, 0, 'f', 1).arg(avg, 0, 'f', 1));
                    m_lastDripOngoingLogMs = now;
                }
                m_settlingAvgStableSince = 0;
            } else {
                SAWT_INFO(settledLine(SettledBy::Stillness, m_weight, stableMs, true));
                completeSettling();
            }
        }
        // Rolling average path: check if avg has been stable long enough
        else if (m_settlingAvgStableSince > 0) {
            qint64 avgStableMs = now - m_settlingAvgStableSince;
            if (avgStableMs >= SETTLING_STABLE_MS) {
                double avg = 0;
                for (int i = 0; i < m_settlingWindowCount; i++)
                    avg += m_settlingWindow[i];
                avg /= m_settlingWindowCount;
                // Apply drip-still-ongoing guard (same threshold as onWeightSample,
                // checked at settlement decision time since no new sample is available).
                if (m_weight > avg + SETTLING_ABOVE_AVG_MARGIN) {
                    SAWT_LOG(QStringLiteral("Timer: weight %1 g still above avg %2 g "
                                            "- resetting stable clock")
                                .arg(m_weight, 0, 'f', 1).arg(avg, 0, 'f', 1));
                    m_settlingAvgStableSince = 0;
                } else {
                    SAWT_INFO(settledLine(SettledBy::Average, avg, avgStableMs, true, m_weight));
                    // #1280: mirror the onWeightSample capture on the
                    // BLE-silence completion path (design contract in design.md).
                    m_lastCleanSettlingAvg = avg;
                    m_weight = avg;
                    completeSettling();
                }
            }
        }
    }
}

void ShotTimingController::onSawTriggered(double weightAtStop, double flowRateAtStop, double targetWeight,
                                          double expectedDrip)
{
    // Queued from WeightProcessor. Settling runs after the shot ends.
    m_expectedDripAtStop = expectedDrip;
    recordStop(weightAtStop, flowRateAtStop, targetWeight);
    // The worker already logs the stop decision at INFO. Only trace delivery here.
    SAWT_LOG(QStringLiteral("Recorded stop from worker: weight=%1 g flow=%2 g/s target=%3 g")
                 .arg(weightAtStop, 0, 'f', 2).arg(flowRateAtStop, 0, 'f', 2)
                 .arg(targetWeight, 0, 'f', 2));
}

void ShotTimingController::recordMachineStop(double targetWeight)
{
    if (std::abs(targetWeight - m_weight) > maxPlausibleDripG(m_flowRate))
        return;
    m_machineStopped = true;
    // INFO: the answer to "why did my shot stop where it did", as for an app stop.
    SAWT_INFO(QStringLiteral("The machine ended the shot at its stop weight: weight=%1 g "
                             "target=%2 g flow=%3 g/s")
                  .arg(m_weight, 0, 'f', 2).arg(targetWeight, 0, 'f', 2)
                  .arg(m_flowRate, 0, 'f', 2));
    recordStop(m_weight, m_flowRate, targetWeight);
}

void ShotTimingController::recordStop(double weightAtStop, double flowRateAtStop, double targetWeight)
{
    m_stopAtWeightTriggered = true;
    m_sawTriggeredThisShot = true;
    m_flowRateAtStop = flowRateAtStop;
    m_weightAtStop = weightAtStop;
    m_targetWeightAtStop = targetWeight;
    emit stoppedAtWeight();
}

void ShotTimingController::recordWeightExit(int frameNumber)
{
    m_weightExitFrames.insert(frameNumber);
}

void ShotTimingController::completeSettling()
{
    if (m_disturbedRun > 0) {
        abandonSettling(m_pendingReadingG, m_pendingFlowGps, m_pendingDisturbance);
        return;
    }
    m_settlingTimer.stop();
    onSettlingComplete();
}

void ShotTimingController::abandonSettling(double reading, double flowShort,
                                           SettleDisturbance disturbance)
{
    // Save what was in the cup before the disturbance; neither a lift nor a disturbance
    // teaches the predictor anything, so learning is skipped.
    const double baseG = settleBaseG(m_weightAtStop, m_settleStartWeight);
    const AbandonedSettle saved = abandonedSettleWeight(
        m_lastCleanSettlingAvg, baseG, m_weight, disturbance != SettleDisturbance::None);
    const QString savedFrom = QString::fromLatin1(abandonedSettleSourceText(saved.source));
    // INFO, like a lift: the usual cause is a hand on the cup, a user action rather than
    // a fault, and INFO is the tier the user's views show.
    if (disturbance == SettleDisturbance::OverRise) {
        SAWT_INFO(QStringLiteral("Reading %1 g is %2 g over the stop weight, more than "
                                 "drip can add (%3 g at %4 g/s) — saved %5 g, %6; "
                                 "skipping learning")
                      .arg(reading, 0, 'f', 1).arg(reading - baseG, 0, 'f', 1)
                      .arg(maxPlausibleDripG(m_flowRateAtStop), 0, 'f', 1)
                      .arg(m_flowRateAtStop, 0, 'f', 2)
                      .arg(saved.weightG, 0, 'f', 1).arg(savedFrom));
    } else if (disturbance == SettleDisturbance::RateRise) {
        SAWT_INFO(QStringLiteral("Weight rising %1 g/s at %2 g, faster than drip can run "
                                 "(%3 g/s at the stop) — saved %4 g, %5; skipping learning")
                      .arg(flowShort, 0, 'f', 1).arg(reading, 0, 'f', 1)
                      .arg(m_settleFlowRefGps, 0, 'f', 1)
                      .arg(saved.weightG, 0, 'f', 1).arg(savedFrom));
    } else {
        SAWT_INFO(QStringLiteral("Cup removed during settling (sample %1 g, peak %2 g) "
                                 "— saved %3 g, %4; skipping learning")
                      .arg(reading, 0, 'f', 1).arg(m_settlingPeakWeight, 0, 'f', 1)
                      .arg(saved.weightG, 0, 'f', 1).arg(savedFrom));
    }
    finishAbandonedSettle(saved.weightG);
}

void ShotTimingController::endSettlingForHotWater()
{
    if (!m_sawSettling)
        return;
    // A clean average is a settled shot that simply ran out of time, so it still
    // teaches SAW. Without one, save what a cup lift would: the reading at the
    // flow-start edge predates the hot water's tare, so it is still the coffee.
    if (m_lastCleanSettlingAvg > 0.0) {
        SAWT_INFO(QStringLiteral("Hot water started during settling — saved %1 g, the last "
                                 "steady reading")
                      .arg(m_lastCleanSettlingAvg, 0, 'f', 1));
        m_weight = m_lastCleanSettlingAvg;
        emit weightChanged();
        m_settlingTimer.stop();
        onSettlingComplete();
        return;
    }
    const AbandonedSettle saved = abandonedSettleWeight(
        0.0, settleBaseG(m_weightAtStop, m_settleStartWeight), m_weight, false);
    SAWT_INFO(QStringLiteral("Hot water started before the weight settled — saved %1 g, %2; "
                             "skipping learning")
                  .arg(saved.weightG, 0, 'f', 1)
                  .arg(QString::fromLatin1(abandonedSettleSourceText(saved.source))));
    finishAbandonedSettle(saved.weightG);
}

void ShotTimingController::finishAbandonedSettle(double savedG)
{
    m_weight = savedG;
    emit weightChanged();

    m_sawTriggeredThisShot = false;  // Prevent stale SAW state on next operation
    m_sawSettling = false;
    m_settlingTimer.stop();
    m_displayTimer.stop();
    emit sawSettlingChanged();
    emit shotProcessingReady();
}

void ShotTimingController::startSettlingTimer()
{
    SAWT_LOG(QStringLiteral("Starting settling (max 10s, or avg stable for %1 ms) "
                            "- current weight: %2 g")
                .arg(SETTLING_STABLE_MS).arg(m_weight, 0, 'f', 2));
    m_lastStableWeight = m_weight;
    m_settlingPeakWeight = m_weight;
    m_settleStartWeight = m_weight;
    m_settleFlowRefGps = -1.0;
    m_settleAmountCheck = !m_currentProfile
        || BeverageType::group(m_currentProfile->beverageType()) == QLatin1String("espresso");
    m_disturbedRun = 0;
    m_settleRateRecovery = {};
    m_lastWeightChangeTime = QDateTime::currentMSecsSinceEpoch();

    m_settlingWindowCount = 0;
    m_settlingWindowIndex = 0;
    m_lastSettlingAvg = m_weight;
    m_lastCleanSettlingAvg = 0.0;  // No clean avg yet this cycle (#1280)
    m_settlingAvgStableSince = 0;
    m_lastDripOngoingLogMs = 0;  // Allow first "drip ongoing" log immediately

    m_sawSettling = true;
    m_settlingTimer.setInterval(10000);
    m_settlingTimer.start();
    emit sawSettlingChanged();
}

void ShotTimingController::onSettlingComplete()
{
    // Reset flags FIRST to prevent re-triggering if another operation ends (e.g., steaming)
    m_sawTriggeredThisShot = false;
    m_sawSettling = false;

    m_displayTimer.stop();
    emit sawSettlingChanged();

    m_postSettle = PostSettleTrace{m_weight, m_appliedZeroOffsetG,
                                   QDateTime::currentMSecsSinceEpoch(), 1, QString()};
    m_postSettle->lastG = m_weight;

    // Emit shotProcessingReady on scope exit so the SAW path's log lines land in
    // the per-shot log (SAW_LEARNING.md) before the downstream slot closes the
    // capture window. Relies on direct (same-thread) connections.
    auto deferProcessing = qScopeGuard([this] { emit shotProcessingReady(); });

    if (m_machineStopped) {
        SAWT_LOG(QStringLiteral("The machine timed this stop, so there is nothing to learn"));
        return;
    }

    // Check a REAL scale is still serving. isConnected() alone is not enough: a
    // dropped physical scale is replaced by FlowScale, which is permanently
    // "connected" (its constructor calls setConnected(true)).
    //
    // FlowScale's drip is an integral of the DE1's own flow model, not an
    // observation, and systematically LOW: MachineState::onFlowSample() is gated on
    // isFlowing(), so it sees the stop-latency flow but none of the gravity drip.
    // Learned into the saved scale's pool (currentScaleType() falls back to it for a
    // virtual scale), it would make SAW stop late and overshoot on reconnect.
    //
    // FlowScale still SERVES SAW; it just must never train it.
    if (!m_scale || !m_scale->isConnected() || m_scale->isFlowScale()) {
        SAWT_WARN(QStringLiteral("No physical scale at settling (scale=%1), skipping learning")
                      .arg(m_scale ? m_scale->type() : QStringLiteral("none")));
        return;
    }

    // Validate flow rate at stop (low flow makes division unstable)
    if (m_flowRateAtStop < 0.5) {
        SAWT_WARN(QStringLiteral("Flow at stop too low (%1 g/s), skipping learning")
                      .arg(m_flowRateAtStop, 0, 'f', 2));
        return;
    }

    // Weight that came after the stop command. A negative drip means a corrupt
    // weight stream, most often a cup lift under CUP_REMOVED_DROP_G; left
    // unclamped so addSawLearningPoint's `drip < 0` reject sees it.
    const double drip = m_weight - m_weightAtStop;

    double overshoot = m_weight - m_targetWeightAtStop;

    // Validate settled weight is reasonable. Scale readings can go haywire after
    // the shot (drip tray interference, cup removal, scale oscillation). A 20g miss
    // is clearly a scale glitch; 10-15g can happen with a badly miscalibrated prediction
    // and the system needs to learn from those to recover.
    if (m_weight < 0 || qAbs(overshoot) > 20.0) {
        SAWT_WARN(QStringLiteral("Settled weight unreasonable (weight=%1 g overshoot=%2 g), "
                                 "skipping learning")
                      .arg(m_weight, 0, 'f', 2).arg(overshoot, 0, 'f', 2));
        return;
    }

    // Backstop for the one path that can break the per-sample gate's invariant
    // (m_weight >= m_settlingPeakWeight - CUP_REMOVED_DROP_G): `m_weight = avg`,
    // when the window straddles the sample that raised the peak.
    if (m_weight < m_settlingPeakWeight - CUP_REMOVED_DROP_G) {
        SAWT_WARN(QStringLiteral("Possible cup removal detected at settling complete "
                                 "(weight=%1 g peak=%2 g), skipping learning")
                      .arg(m_weight, 0, 'f', 2).arg(m_settlingPeakWeight, 0, 'f', 2));
        return;
    }

    // Up to 20 g, so badly miscalibrated predictions can still be learned from.
    if (drip > 20.0) {
        SAWT_WARN(QStringLiteral("Drip out of range (%1 g), skipping learning")
                      .arg(drip, 0, 'f', 2));
        return;
    }

    SAWT_INFO(QStringLiteral("Learning: final=%1 g target=%2 g drip=%3 g flow=%4 g/s overshoot=%5 g")
                .arg(m_weight, 0, 'f', 2).arg(m_targetWeightAtStop, 0, 'f', 2)
                .arg(drip, 0, 'f', 2).arg(m_flowRateAtStop, 0, 'f', 2)
                .arg(overshoot, 0, 'f', 2));

    // main.cpp persists drip and flow (not lag).
    emit sawLearningComplete(drip, m_flowRateAtStop, overshoot, m_expectedDripAtStop);
}
