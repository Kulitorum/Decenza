#include "core/diagnosticlogging.h"
#include "weightprocessor.h"
#include "../ble/scales/scalelogging.h"
#include "sawlogging.h"
#include "sawprediction.h"
#include <QtMath>
#include <QDebug>
#include <chrono>

// Aliases, not copies (see sawlogging.h). Feed-liveness/stall/interval lines answer
// "did the readings arrive", a [Scale] question, not a [SAW] one.
#define SCALEFEED_LOG(msg)  SCALE_LOG_TAGGED("ScaleFeed", msg)
#define SCALEFEED_WARN(msg) SCALE_WARN_TAGGED("ScaleFeed", msg)

#define SAWW_LOG(msg)  SAW_LOG_STDERR("Worker", msg)
#define SAWW_INFO(msg) SAW_INFO_STDERR("Worker", msg)
#define SAWW_WARN(msg) SAW_WARN_STDERR("Worker", msg)

// One liveness episode per shot/tare, independent of the held weight.
constexpr auto kConstantSampleLogKey = QLatin1String("constantWeightAlive");
// Collapse key for the disagreement line: measured interval in 50 ms buckets, capped.
// Bucketed rather than constant so an episode's worst window still speaks; capped
// because logcollapse.h requires a caller keying on measured data to bound its keys.
constexpr int kRateDisagreeBucketMs = 50;
constexpr int kRateDisagreeMaxBucket = 20;

// Largest pre-shot zero we will treat as drift and subtract. Measured drift is
// 0.1-0.5 g; 2 g leaves room for a worse scale while staying far below any cup, so a
// forgotten untared cup can never be mistaken for a zero offset and silently erased.
constexpr double kMaxPreShotZeroOffsetG = 2.0;

namespace {
qint64 monotonicMsNow()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}

WeightProcessor::WeightProcessor(QObject* parent)
    : QObject(parent)
{
}

void WeightProcessor::clearAwaitingTare(bool zeroObserved, qint64 wallClockMs,
                                        const QString& reason)
{
    if (!m_awaitingTare) return;
    m_awaitingTare = false;
    // The pre-tare hold was DEBUG because the tare normally lands moments later. When the
    // wait is abandoned with the hold still on, it did not, and stop-at-weight is blocked.
    if (!zeroObserved && m_oscillationDetected && m_oscillationIsPreTare) {
        m_oscillationIsPreTare = false;
        SAWW_WARN(QStringLiteral("Tare never reached zero (%1) — stop-at-weight stays blocked "
                                 "until the scale reads zero").arg(reason));
    }
    m_tareLandedSamples = 0;
    m_tareGraceSamples = -1;
    // Only on the observed path. The grace path stamped its own anchor at the last
    // granted arrival, which is earlier and is the honest one — see processWeight().
    if (zeroObserved) m_tareWaitEndedMs = wallClockMs;
    if (m_preTareSamplesSkipped > 0) {
        SAWW_LOG(QStringLiteral("Tare wait ended (%1): %2 pre-tare sample(s) skipped")
                     .arg(reason).arg(m_preTareSamplesSkipped));
        m_preTareSamplesSkipped = 0;
    }
    // Only a zero we actually saw is worth re-anchoring on. On the abandoned path the
    // reading never came back to zero, so telling consumers "tare landed" would hand
    // them the untared cup as their new baseline.
    if (zeroObserved) emit tareLanded();
}

void WeightProcessor::processWeight(double weight, std::optional<double> measuredFlow)
{
    qint64 wallClock = m_wallClock();

    // Spend one grace arrival here at the top: a granted arrival takes every early return
    // below, and nothing below reaches all of them. Rejected samples count too, so a
    // rejection run cannot hold the window open. The wait ends at the start of the
    // arrival AFTER the last granted one, which is what makes "granted" mean granted.
    if (m_tareGraceSamples >= 0) {
        if (m_tareGraceSamples == 0) {
            clearAwaitingTare(false, wallClock,
                              QStringLiteral("no zero within grace after flow start"));
        } else if (--m_tareGraceSamples == 0) {
            // Stamp the anchor HERE, not in clearAwaitingTare(): the wait ends lazily on the
            // next arrival, which on a quiet feed could be seconds later and would restart
            // the untared-cup window at an arbitrary moment.
            m_tareWaitEndedMs = wallClock;
        }
    }

    // Spike filter (#610): a Felicita sent 1649g instead of ~10g, causing a false SAW
    // stop. Auto-resets after 3 consecutive rejections to accept legitimate shifts (cup
    // removal, reconnect at a different offset).
    //
    // Extraction only: between shots, cup placement, tare drift and reconnects produce
    // legitimate 100g+ swings, and rejecting them froze the flow display.
    //
    // ONE step is exempt: the tare. It is asynchronous AT THE SCALE, so a sample still
    // carrying the loaded portafilter becomes the baseline and the drop to zero reads as
    // a >100 g spike (observed on-device: "Spike rejected: weight= 0 last= 364.6" twice,
    // then the escape hatch). DIRECTIONAL on purpose: only a large step DOWN to near
    // zero, only while awaiting a tare. #610 corruption travels upward, and exempting
    // large steps in general would open a filterless window whose end depends on events
    // that may never arrive.
    //
    // m_awaitingTare also gates the per-frame weight exit below; on an untared cup in a
    // shot where flow never starts, it stays shut all shot. Deliberate (see there).
    if (m_active && m_hasLastWeight && qAbs(weight - m_lastRawWeight) > 100.0) {
        if (m_awaitingTare && qAbs(weight) <= kTareLandedThresholdG
            && ++m_tareLandedSamples >= kTareLandedConfirmations) {
            // One packet is not enough: a spurious near-zero would consume the exemption,
            // leave the real tare step to be rejected and escape-hatched, and open the
            // per-frame exit on a pre-tare reading, firing the skipFrame its gate exists
            // to prevent. Same shape as the oscillation settle count.
            clearAwaitingTare(true, wallClock,
                              QStringLiteral("zero confirmed across the tare step"));
            m_consecutiveRejections = 0;
        } else if (m_awaitingTare && qAbs(weight) <= kTareLandedThresholdG) {
            // Unconfirmed: hold it out of the baseline, or a spurious zero displaces a
            // real pre-tare reading. Logged because this DISCARDS a sample; not WARN,
            // since holding the first near-zero is the normal case and would fail the
            // suite under failOnWarning().
            // Repeats with no confirmation are a scale alternating loaded and near-zero
            // readings (200, 0, 200, 0): each 200 is a 0 g step that resets the count, so
            // the wait never clears in preheat. Bounded by the markExtractionStart() grace.
            SAWW_LOG(QStringLiteral("Tare candidate held (unconfirmed): weight=%1 g last=%2 g "
                                    "confirmations=%3/%4")
                         .arg(weight, 0, 'f', 2).arg(m_lastRawWeight, 0, 'f', 2)
                         .arg(m_tareLandedSamples).arg(kTareLandedConfirmations));
            m_lastWallClockMs = wallClock;  // keep de-jitter timing accurate
            return;
        } else if (++m_consecutiveRejections < 3) {
            m_tareLandedSamples = 0;  // not near zero — any run of them is broken
            m_lastWallClockMs = wallClock;  // Keep de-jitter timing accurate
            // A rejected sample reading near zero is still evidence against a heavy cup.
            // Otherwise the real post-tare zero is rejected here, a later stale high
            // reading is accepted, and it revives the untared-cup streak (#1837).
            if (qAbs(weight) <= 50.0) {
                m_highWeightStreakSamples = 0;
            }
            // WARN: zero occurrences across 22,265 log lines and five sessions, and a
            // rejected sample next to a stop-at-weight decision is what a reader chasing
            // a mis-stopped shot needs.
            SAWW_WARN(QStringLiteral("Spike rejected: weight=%1 g last=%2 g")
                          .arg(weight, 0, 'f', 2).arg(m_lastRawWeight, 0, 'f', 2));
            return;
        } else {
            SAWW_WARN(QStringLiteral("Spike filter reset after %1 consecutive rejections "
                                     "— accepting new baseline: %2 g")
                          .arg(m_consecutiveRejections).arg(weight, 0, 'f', 2));
            m_consecutiveRejections = 0;
        }
    } else {
        // A near-zero with no big step (the common case) still satisfies the tare wait,
        // confirmed the same way. The sample is accepted either way; only the flag waits.
        if (m_awaitingTare && qAbs(weight) <= kTareLandedThresholdG) {
            if (++m_tareLandedSamples >= kTareLandedConfirmations)
                clearAwaitingTare(true, wallClock, QStringLiteral("zero confirmed"));
        } else {
            m_tareLandedSamples = 0;
        }
        m_consecutiveRejections = 0;
    }
    // Equal samples arrive via weightSampleReceived (#1176) so a static weight through
    // preheat does not trip a false stall; see the diagnostic after the de-jitter block.
    const bool sampleValueUnchanged = m_hasLastWeight && weight == m_lastRawWeight;
    m_hasLastWeight = true;
    m_lastRawWeight = weight;

    // A tare's residual creeps during preheat, measured at -0.1 to -0.5 g across six
    // shots. A BIAS, not noise: SAW stops late and the recorded weight is short by it,
    // every shot, same direction.
    // Below the m_lastRawWeight store on purpose: three log lines print that as the raw
    // reading. The spike filter compares deltas, so a constant offset cancels.
    weight -= m_preShotZeroOffset;

    // De-jitter: a busy main thread (QML rendering) delivers queued BLE events in a
    // burst, processed here within ~1ms, so wall-clock timestamps cluster, LSLR sees
    // dt≈0 and returns 0, and SAW is blind for the pour. Batched arrivals (gap < 20ms)
    // get synthetic timestamps spaced by the calibrated interval (10Hz, 5Hz, 2Hz alike).
    constexpr qint64 kBatchThresholdMs = 20;    // Below this, events are batched
    constexpr qint64 kReconnectGapMs = 2000;    // Above this, ignore as reconnect
    constexpr qint64 kRateWindowMs = 1000;

    qint64 sinceLast = m_lastWallClockMs > 0 ? (wallClock - m_lastWallClockMs) : -1;
    m_lastWallClockMs = wallClock;

    // Calibrate from the ARRIVAL RATE. Non-batched gaps alone are INTER-BURST gaps: a
    // 10 Hz feed in 5-frame bursts every 500 ms calibrated to ~496 ms instead of 100 ms,
    // the synthetic clock ran past `maxAhead` and pinned frames ([0, 496, 992, 992,
    // 992]), flowRateShort read 0.00 and SAW was blind mid-pour — ~175 ms and 0.36 g
    // past threshold on a Half Decent WiFi scale. Arrivals per wall-clock window are
    // immune to bunching: 10 in 1000 ms is 100 ms/sample however they came.
    if (m_rateWindowStartMs == 0 || sinceLast > kReconnectGapMs) {
        // Pre-reconnect measurements describe a different stream. Through the helper:
        // m_rateRecentCount is a FILL count the median uses as an index bound, valid
        // only while writes restart at zero; clearing it alone would read the
        // pre-reconnect value for two windows (~2 s).
        resetRateCalibration(wallClock);
    }
    ++m_rateWindowCount;
    const qint64 rateSpanMs = wallClock - m_rateWindowStartMs;
    if (rateSpanMs >= kRateWindowMs && m_rateWindowCount >= 2) {
        // count-1 intervals span the window. qMax: a burst on one wall-clock millisecond
        // would give a 0 interval and identical timestamps, the failure being fixed.
        const int measured =
            qMax(1, static_cast<int>(rateSpanMs / (m_rateWindowCount - 1)));
        // MEDIAN of the last few windows, not the minimum or the latest. A stalled
        // transport QUEUES samples: the backlog lands in one window with twice the
        // arrivals and half the true interval, and a minimum latches onto it for the
        // ring's depth. One main-thread hitch, from a field log:
        //
        //     measured=609 committed=99  (arrivals=4  over 1828 ms)  starved window
        //     measured=96  committed=42  (arrivals=12 over 1066 ms)  42 latched
        //     measured=100 committed=42  (arrivals=11 over 1004 ms)  still latched
        //
        // 42 ms against a true ~100 ms over-reads flow 2.4x for ~3 s after a hitch.
        // Not the burst oscillation held as QEXPECT_FAIL by
        // cadenceEstimateDoesNotTrackTheLowTail: a majority of contaminated windows,
        // the one shape a median cannot reject.
        m_rateRecent[m_rateRecentNext] = measured;
        m_rateRecentNext = (m_rateRecentNext + 1) % kRateRecentWindows;
        if (m_rateRecentCount < kRateRecentWindows) ++m_rateRecentCount;
        // Not std::sort: GCC 13 at -O3 rejects sorting a 3-element array under
        // -Werror=array-bounds (__final_insertion_sort names `__first + 16` in an
        // unreachable branch). Clang does not, so a Linux-only break (CI run 33570498092).
        // Upper of the two while filling: pinned so it cannot flip silently, NOT argued
        // as safer, since a larger interval under-reads flow and SAW fires late.
        const int committed =
            m_rateRecentCount == 1 ? m_rateRecent[0]
          : m_rateRecentCount == 2 ? qMax(m_rateRecent[0], m_rateRecent[1])
          : qMax(qMin(m_rateRecent[0], m_rateRecent[1]),
                 qMin(qMax(m_rateRecent[0], m_rateRecent[1]), m_rateRecent[2]));

        // Silent while the estimator is stable. Both tails speak: a starved window and
        // the catch-up window behind it are one episode, and the catch-up one moves
        // the estimate.
        if (committed > 0
            && qAbs(measured - committed) * 100 > kRateDisagreementPct * committed) {
            // SCALEFEED, not SAWW: see the file header.
            const QString key =
                QString::number(qMin(measured / kRateDisagreeBucketMs, kRateDisagreeMaxBucket));
            LogCollapse::Collapsed collapsed;
            if (m_rateDisagreeLog.shouldLog(key, key, wallClock, &collapsed)) {
                SCALEFEED_LOG(QStringLiteral("De-jitter rate window disagrees: measured=%1 ms "
                                        "committed=%2 ms (arrivals=%3 over %4 ms)")
                             .arg(measured).arg(committed)
                             .arg(m_rateWindowCount).arg(rateSpanMs)
                             + LogCollapse::suffixSimilar(collapsed));
            }
        } else if (committed > 0) {
            // An agreeing window ends the episode, within one window of the real end:
            // flush() dates a tally to the moment it fires, so deferring to a shot
            // boundary would print an idle episode inside the next shot.
            for (const auto& [bucket, collapsed] : m_rateDisagreeLog.flushAll(wallClock)) {
                SCALEFEED_LOG(QStringLiteral("De-jitter rate window disagreement run ended "
                                             "(measured ~%1 ms)")
                                  .arg(bucket.toInt() * kRateDisagreeBucketMs)
                              + LogCollapse::suffixSimilar(collapsed));
            }
        }
        m_estimatedIntervalMs = committed;
        if (m_djIntervalMinMs == 0 || committed < m_djIntervalMinMs)
            m_djIntervalMinMs = committed;
        if (committed > m_djIntervalMaxMs) m_djIntervalMaxMs = committed;
        m_rateWindowStartMs = wallClock;
        m_rateWindowCount = 1;
    }

    // One proof per shot/tare episode; the feed summary and stall events carry outcomes.
    if (sampleValueUnchanged && (m_active || m_preheatActive) && m_tareComplete) {
        const QString aliveText = QStringLiteral("Constant-weight samples are arriving");
        LogCollapse::Collapsed collapsed;
        if (m_constantSampleLog.shouldLog(kConstantSampleLogKey, aliveText,
                                          wallClock, &collapsed)) {
            SCALEFEED_LOG(aliveText + LogCollapse::suffix(collapsed));
        }
    }

    // A genuine (non-spike) sample ends any stall.
    if (m_scaleFeedStale) {
        qint64 gapMs = 0;
        if (m_feedStallStartMs > 0) {
            gapMs = wallClock - m_feedStallStartMs;
        } else {
            // Unreachable today (checkScaleFeedStall sets both). Warn rather than emit 0
            // silently: "recovered after 0.0 s" would be plausible but wrong evidence.
            SCALEFEED_WARN(QStringLiteral("scaleFeedResumed with no recorded stall-start — "
                                          "emitting gap 0 (investigate: a stall was flagged "
                                          "without m_feedStallStartMs being set)"));
        }
        emit scaleFeedResumed(gapMs);
    }
    // Recovery cancels confirmation, so enforce never latches on a self-recovering blip.
    resetStallTracking();

    // Burst depth. Resetting on the first non-batched arrival stops it ratcheting across
    // bursts, which bounds the lead allowance; counted first because the allowance
    // feeds the timestamp.
    if (sinceLast >= 0 && sinceLast <= kBatchThresholdMs) {
        ++m_burstFrames;
        ++m_djBatchedArrivals;
    } else {
        m_burstFrames = 1;
    }
    ++m_djArrivals;
    if (m_burstFrames > m_djMaxBurstFrames) m_djMaxBurstFrames = m_burstFrames;

    qint64 sampleTs;
    if (sinceLast < 0 || sinceLast > kBatchThresholdMs) {
        // Non-batched: wall-clock is ground truth.
        sampleTs = wallClock;
        if (m_lastSampleTs > 0 && sampleTs <= m_lastSampleTs) {
            // A full CADENCE step, not +1 ms. Synthetic ahead of wall-clock is the normal
            // state on a bursty transport (a burst delivers a period of sample time at
            // one instant), and +1 ms on every burst's first frame injects a ~200 g/s
            // spike into the LSLR fit. Simulated, a true 2.00 g/s pour read 2.25-2.59 g/s
            // with +1 ms and exactly 2.00 g/s with the cadence step. The lead is capped
            // below regardless. `<=`: an equal timestamp is a duplicate, the defect this
            // block exists to stop.
            sampleTs = m_lastSampleTs + (m_estimatedIntervalMs > 0 ? m_estimatedIntervalMs : 1);
        }
        // NO bootstrap seed from this gap: on a bursty feed it is an INTER-BURST gap
        // (~492 ms for a 100 ms cadence) and the lead allowance inflates with it.
        // Simulated: synthetic ran 1960 ms ahead inside one 8 ms burst; when the window
        // corrected to 100 ms the allowance collapsed to 700 ms, the cap bit every frame,
        // and four samples landed 1 ms apart at 0.00 g/s. Unseeded, batched frames stamp
        // wall-clock until the first window closes: wrong for under a second, but
        // bounded. Same feed: bad post-warm-up samples 9 -> 0, settled lead 1000 ms ->
        // 392 ms, both inside SAW's 5 s suppression.
    } else if (m_estimatedIntervalMs > 0) {
        // A burst is a cadence period of SAMPLE time at one instant of ARRIVAL time, so
        // synthetic leading wall-clock is the model working: five 100 ms samples need
        // 400 ms of lead. Two intervals of lead crushed a five-frame burst into 200 ms,
        // which LSLR read as a stalled feed.
        // The allowance TRACKS THE BURST ((N-1) intervals for N frames) because any flat
        // value caps N: a flat 1000 ms was exact to 11 frames at 10 Hz and read 0.00 g/s
        // at 14. +2 intervals of slack; the 1000 ms floor covers a short burst on a slow
        // scale. Bounded: the burst counter resets on the first non-batched arrival, and
        // gaps past kReconnectGapMs restart calibration.
        // Simulated (NOT ctest) to 20 frames at 10 Hz and 8 at 5 Hz; ctest reaches 14 at
        // 10 Hz (longBurstDoesNotCapTheLeadAllowance). Still wrong: 2 Hz in 5-frame
        // bursts, whose 2.5 s silence exceeds kReconnectGapMs and kScaleStaleMs — a feed
        // already called stalled, so out of scope.
        const qint64 leadAllowanceMs =
            qMax(qint64(1000),
                 static_cast<qint64>(m_burstFrames + 2) * m_estimatedIntervalMs);
        sampleTs = m_lastSampleTs + m_estimatedIntervalMs;
        qint64 maxAhead = wallClock + leadAllowanceMs;
        if (sampleTs > maxAhead) {
            // STRICTLY monotonic even when capped: pinning to `maxAhead` gives later
            // frames one value, no span, and LSLR's fill gate zeroes flowRateShort
            // mid-pour. Unreachable in steady state; for a genuinely late burst +1 ms is
            // honest — the ordering is known, the spacing is not.
            sampleTs = qMax(maxAhead, m_lastSampleTs + 1);
        }
    } else {
        // Batched but uncalibrated: use wall-clock (LSLR may see dt≈0 until calibrated)
        sampleTs = wallClock;
        if (m_active && !m_uncalibratedBatchWarned) {
            // Every arrival feeds the rate window, batched or not, so the wait is for
            // wall-clock, not for a particular kind of arrival.
            SAWW_WARN(QStringLiteral("De-jitter: batched event before calibration — LSLR may "
                                     "return 0 until the first arrival-rate window closes "
                                     "(~1 s of samples)"));
            m_uncalibratedBatchWarned = true;
        }
    }
    m_lastSampleTs = sampleTs;

    ScaleFlow::append(m_weightSamples, {sampleTs, weight});

    // Compute flow rates (always, even outside extraction — for QML display and settling)
    const double flowRate = measuredFlow.value_or(computeLSLR(1000));

    const int shortWindowMs = ScaleFlow::shortWindowMs(m_weightSamples);
    const double flowRateShort = measuredFlow.value_or(computeLSLR(shortWindowMs));

    emit flowRatesReady(weight, flowRate, flowRateShort);

    if (!m_active) return;

    // Tare oscillation guard (Bookoo, any scale): a large negative swing mid-extraction
    // means the scale is resetting. As de1app's on_tare_seen: clear the LSLR and wait for
    // ~0g before re-arming. A single reading below -5 g is a clear tare-reset signal.
    if (m_tareComplete && weight < -5.0) {
        m_tareComplete = false;
        m_oscillationDetected = true;
        m_settleCount = 0;
        m_weightSamples.clear();

        m_hasLastWeight = false;  // Accept first reading at any weight after recovery
        // setTareComplete(true) arrives with the tare COMMAND, so the first samples of a
        // shot can still be the scale's pre-tare reading. Same handling, but it is the
        // normal start of a shot with a cup on the scale, not a fault.
        m_oscillationIsPreTare = m_awaitingTare;
        if (m_oscillationIsPreTare) {
            SAWW_LOG(QStringLiteral("Pre-tare reading %1 g — stop-at-weight held until the tare "
                                    "lands at zero").arg(weight, 0, 'f', 2));
        } else {
            SAWW_WARN(QStringLiteral("Scale oscillation detected (weight=%1 g) — stop-at-weight "
                                     "blocked, awaiting settle").arg(weight, 0, 'f', 2));
        }
    }

    // 3 consecutive near-zero readings (~0.4s at 5Hz, ~1.0s at 2Hz) before re-arming, so
    // SAW does not re-arm mid-oscillation. Mirrors de1app's _tare_awaiting_zero /
    // on_tare_seen.
    if (!m_tareComplete && m_oscillationDetected) {
        if (qAbs(weight) < 2.0) {
            if (++m_settleCount >= 3) {
                m_tareComplete = true;
                m_oscillationDetected = false;
                m_settleCount = 0;
                m_weightSamples.clear();
                m_hasLastWeight = false;  // Accept first reading at any weight after recovery
                if (m_oscillationIsPreTare)
                    SAWW_LOG(QStringLiteral("Tare landed at zero, stop-at-weight armed"));
                else
                    SAWW_INFO(QStringLiteral("Scale settled after oscillation, stop-at-weight re-armed"));
            }
        } else {
            m_settleCount = 0;
        }
    }

    if (!m_tareComplete) {
        if (wallClock - m_lastTareWarnMs >= 5000) {
            SAWW_LOG(QStringLiteral("Active but tare not complete — skipping stop-at-weight, "
                                    "weight=%1 g").arg(weight, 0, 'f', 2));
            m_lastTareWarnMs = wallClock;
        }
        // The tare is untrusted here, so neither is a streak built before it.
        m_highWeightStreakSamples = 0;
        return;
    }

    // Sanity check: unreasonable weight early in extraction (likely untared cup)
    if (m_extractionStartTime > 0) {
        double extractionTime = (wallClock - m_extractionStartTime) / 1000.0;
        // The window opens when JUDGING starts: flow start or the end of the tare wait,
        // whichever is later. The grace is bounded in ARRIVALS and the window in SECONDS,
        // so on a 2 Hz scale (Bookoo) six granted arrivals are 3.0 s, the whole window.
        // CLAMPED, because a stalled feed could otherwise put the window anywhere. Late
        // is the dangerous direction: past ~10 s a >50 g reading is real coffee, and a
        // false positive latches (m_untaredCupSignalled freezes the streak, holding
        // withinWindow true), so every later heavy sample returns here ahead of the SAW
        // stop and the per-frame exit for the rest of the shot.
        // The bound is the grace's worst case (six arrivals at 2 Hz, ~3.0 s) plus margin,
        // so the window never passes ~7 s of flow. Accepted: a feed stalling longer than
        // the window after the last granted arrival leaves the shot unjudged, which is
        // the stall detector's business (kScaleStaleMs).
        constexpr qint64 kMaxAnchorShiftMs = 4000;
        const qint64 windowAnchor = qMin(qMax(m_extractionStartTime, m_tareWaitEndedMs),
                                         m_extractionStartTime + kMaxAnchorShiftMs);
        const double judgedTime = (wallClock - windowAnchor) / 1000.0;
        // A streak under way keeps confirming past 3.0s, or one starting at 2.9s loses
        // its confirming sample to the boundary and never fires. A streak can still only
        // START inside the window.
        bool withinWindow = judgedTime < 3.0 || m_highWeightStreakSamples > 0;
        if (withinWindow && weight > 50.0) {
            if (m_awaitingTare) {
                // A stale PRE-tare reading, not a forgotten cup: skip it without accusing
                // the user or building the streak.
                ++m_preTareSamplesSkipped;
                return;
            }
            SAWW_WARN(QStringLiteral("Sanity check: weight %1 g at %2 s into extraction — "
                                     "skipping stop-at-weight (likely untared cup)")
                          .arg(weight, 0, 'f', 2).arg(extractionTime, 0, 'f', 1));
            // Debounce against corruption (the #1837 tare race is handled above): one bad
            // packet reading 60 g from zero is under the spike filter's 100 g bar and would
            // accuse the user on one sample. Same count as kTareLandedConfirmations.
            constexpr int UNTARED_CUP_CONFIRM_SAMPLES = 2;
            if (!m_untaredCupSignalled &&
                ++m_highWeightStreakSamples >= UNTARED_CUP_CONFIRM_SAMPLES) {
                m_untaredCupSignalled = true;
                emit untaredCupDetected();
            }
            return;
        }
        m_highWeightStreakSamples = 0;
    }

    // Suppress SAW during preinfusion frames (matches de1app: SAW only after
    // current frame >= number_of_preinfuse_frames)
    bool pastPreinfusion = (m_currentFrame >= m_preinfuseFrameCount);

    // Counts the samples that MATTER (mid-pour, past preinfusion, real weight in the
    // cup, flow exactly zero), which the 5 s-throttled log below cannot.
    if (pastPreinfusion && !m_stopTriggered && m_targetWeight > 0
        && weight > 5.0 && flowRateShort <= 0.0) {
        ++m_djBlindSamples;
    }
    if (pastPreinfusion && !m_stopTriggered && m_targetWeight > 0 && flowRateShort < 0.5) {
        if (wallClock - m_lastLowFlowLogMs >= 5000) {
            double shortDt = 0;
            qsizetype shortN = 0;
            if (m_weightSamples.size() >= 2) {
                qint64 cutoff = m_weightSamples.last().timestamp - shortWindowMs;
                qsizetype si = m_weightSamples.size() - 1;
                while (si > 0 && m_weightSamples[si - 1].timestamp >= cutoff) --si;
                shortDt = (m_weightSamples.last().timestamp - m_weightSamples[si].timestamp) / 1000.0;
                shortN = m_weightSamples.size() - si;
            }
            // `samples` counts the whole 1 s buffer, so a short `shortDt` beside it is
            // ambiguous. shortN separates them: many samples in a short span is collapse
            // (de-jitter, ours), few is a delivery gap (the transport's). computeLSLR()
            // returns 0 under the gate, so 0.00 there is "no measurement", not "no flow".
            const double gateSec = shortWindowMs * ScaleFlow::kMinWindowFill / 1000.0;
            const QString what = shortDt < gateSec
                ? QStringLiteral("Flow unmeasurable (short window under gate)")
                : QStringLiteral("Flow too low");
            SAWW_LOG(QStringLiteral("%1 for stop-at-weight check: flowShort=%2 g/s "
                                    "weight=%3 g target=%4 g samples=%5 shortN=%6 "
                                    "shortWindow=%7 ms shortDt=%8 s gate=%9 s interval=%10 ms")
                         .arg(what)
                         .arg(flowRateShort, 0, 'f', 2).arg(weight, 0, 'f', 2)
                         .arg(m_targetWeight, 0, 'f', 2).arg(m_weightSamples.size())
                         .arg(shortN)
                         .arg(shortWindowMs).arg(shortDt, 0, 'f', 3)
                         .arg(gateSec, 0, 'f', 3)
                         .arg(m_estimatedIntervalMs));
            m_lastLowFlowLogMs = wallClock;
        }
    }
    // Ignore SAW for the first 5 seconds of extraction (matches de1app).
    // Prevents false triggers from tare settling, puck swelling, scale noise.
    double extractionElapsed = (m_extractionStartTime > 0) ? (wallClock - m_extractionStartTime) / 1000.0 : 0.0;
    if (pastPreinfusion && !m_stopTriggered && m_targetWeight > 0 && flowRateShort >= 0.5
        && extractionElapsed > 5.0) {
        if (!m_flowBecameValidLogged && m_extractionStartTime > 0) {
            m_flowBecameValidLogged = true;
            double extractionTime = (wallClock - m_extractionStartTime) / 1000.0;
            // INFO: the moment SAW can act at all. LATE means the target has passed and
            // the shot overshoots, the failure a reader is trying to explain.
            SAWW_INFO(QStringLiteral("Flow became valid: flowShort=%1 g/s flowLong=%2 g/s "
                                     "weight=%3 g at %4 s")
                          .arg(flowRateShort, 0, 'f', 2).arg(flowRate, 0, 'f', 2)
                          .arg(weight, 0, 'f', 2).arg(extractionTime, 0, 'f', 1));
        }
        double cappedFlow = qMin(flowRateShort, 12.0);
        double expectedDrip = getExpectedDrip(cappedFlow);
        double stopThreshold = m_targetWeight - expectedDrip;

        if (weight >= stopThreshold) {
            m_stopTriggered = true;
            qint64 triggerMs = monotonicMsNow();
            // INFO: every input to the stop, the whole answer to "why did my shot stop
            // where it did".
            SAWW_INFO(QStringLiteral("Stop triggered: weight=%1 g threshold=%2 g "
                                     "flow=%3 g/s (short) expectedDrip=%4 g target=%5 g")
                          .arg(weight, 0, 'f', 2).arg(stopThreshold, 0, 'f', 2)
                          .arg(flowRateShort, 0, 'f', 2).arg(expectedDrip, 0, 'f', 2)
                          .arg(m_targetWeight, 0, 'f', 2));
            emit sawTriggered(weight, flowRateShort, m_targetWeight, expectedDrip);
            emit stopNow(triggerMs);
        }
    }

    // Per-frame weight exit, gated on the tare having landed: it compares ABSOLUTE
    // weight, meaningless while the zero is mid-move, and a pre-tare reading (~360 g
    // portafilter) clears any exitWeight. Unlike the SAW stop it has no
    // extractionElapsed > 5 s guard, so it needs this one.
    if (!m_awaitingTare && m_currentFrame >= 0 && m_currentFrame < m_frameExitWeights.size()) {
        double exitWeight = m_frameExitWeights[m_currentFrame];
        if (exitWeight > 0 && weight >= exitWeight && !m_frameWeightSkipSent.contains(m_currentFrame)) {
            // On a mixed frame the firmware can advance on its own while our blind
            // SkipToNext is in flight, double-advancing the profile; the arbiter defers
            // when the firmware is near and trending toward its own exit.
            const FrameExitCondition fwExit =
                (m_currentFrame < m_frameExitConditions.size())
                    ? m_frameExitConditions[m_currentFrame]
                    : FrameExitCondition{};
            if (fwExit.kind != FrameExitCondition::Kind::None) {
                if (m_stepExitArbiter.evaluate(m_currentFrame, fwExit,
                                               m_currentPressure, m_currentFlow)
                    == StepExitArbiter::Verdict::Defer) {
                    // Do not send and do not mark sent — re-evaluate next sample.
                    // If the firmware advances meanwhile, the next sample sees a
                    // new m_currentFrame and never skips the frame it already left.
                    return;
                }
            }
            SAWW_LOG(QStringLiteral("Frame-weight exit: weight %1 g >= %2 g on frame %3")
                         .arg(weight, 0, 'f', 2).arg(exitWeight, 0, 'f', 2).arg(m_currentFrame));
            m_frameWeightSkipSent.insert(m_currentFrame);
            emit skipFrame(m_currentFrame);
        }
    }
}

void WeightProcessor::configure(double targetWeight, int preinfuseFrameCount,
                                QVector<double> frameExitWeights,
                                QVector<FrameExitCondition> frameExitConditions,
                                QVector<double> learningDrips, QVector<double> learningFlows,
                                bool sawConverged, double sensorLagSeconds)
{
    m_targetWeight = targetWeight;
    m_preinfuseFrameCount = preinfuseFrameCount;
    m_frameExitWeights = frameExitWeights;
    m_frameExitConditions = frameExitConditions;
    m_learningDrips = learningDrips;
    m_learningFlows = learningFlows;
    m_sawConverged = sawConverged;
    m_sensorLagSeconds = sensorLagSeconds;
}

void WeightProcessor::setTargetWeight(double weight)
{
    if (m_targetWeight == weight) return;
    // DEBUG: a profile load moves it through intermediate values within ms.
    SAWW_LOG(QStringLiteral("targetWeightG=%1 -> %2 active=%3")
                .arg(m_targetWeight).arg(weight).arg(m_active));
    m_targetWeight = weight;
}

void WeightProcessor::setCurrentFrame(int frameNumber, double pressure, double flow)
{
    m_currentPressure = pressure;
    m_currentFlow = flow;
    if (frameNumber != m_currentFrame) {
        // So a deferred weight skip is never sent for a frame the firmware has left.
        m_stepExitArbiter.onFrameAdvanced(frameNumber);
    }
    m_currentFrame = frameNumber;
    // The DE1 tick (~5Hz) keeps coming while the scale is silent; processWeight() cannot
    // detect a fully silent feed.
    checkScaleFeedStall(frameNumber);
}

void WeightProcessor::resetStallTracking()
{
    m_scaleFeedStale = false;
    m_scaleStallConfirmed = false;
    m_feedStallStartMs = 0;
}

void WeightProcessor::resetShotDiagnostics()
{
    // m_djIntervalMinMs uses 0 as unset, so a dropped line would carry the previous
    // shot's minimum into this summary, plausibly.
    m_djArrivals = 0;
    m_djBatchedArrivals = 0;
    m_djMaxBurstFrames = 0;
    m_djIntervalMinMs = 0;
    m_djIntervalMaxMs = 0;
    m_djBlindSamples = 0;
    m_djSummaryPending = true;
}

void WeightProcessor::resetRateCalibration(qint64 windowStartMs)
{
    // m_rateRecent[]'s contents are left alone: with the count and write index at zero,
    // no stale slot is inside [0, count).
    m_rateWindowStartMs = windowStartMs;
    m_rateWindowCount = 0;
    m_rateRecentCount = 0;
    m_rateRecentNext = 0;
    m_burstFrames = 0;
}

void WeightProcessor::checkScaleFeedStall(int frameNumber)
{
    // Weight is expected during an espresso cycle (extraction or preheat) once tared.
    // m_lastWallClockMs > 0 needs a sample since the last extraction reset (only
    // startExtraction()/resetForRetare(), NOT per gate), so it never fires before the
    // scale starts.
    const bool shotContext = (m_active || m_preheatActive) && m_tareComplete;
    if (!shotContext) return;
    if (m_lastWallClockMs <= 0) return;

    const qint64 gapMs = m_wallClock() - m_lastWallClockMs;

    if (!m_scaleFeedStale) {
        // SUSPECTED edge; enforce acts only on CONFIRMED. Before a stall,
        // m_lastWallClockMs IS the last good sample.
        if (gapMs <= kScaleStaleMs) return;
        m_scaleFeedStale = true;
        m_scaleStallConfirmed = false;
        // Freeze the gap origin. The resume gap and the CONFIRM threshold measure from
        // it, NOT from m_lastWallClockMs, which a rejected spike advances (#610), so a
        // dead feed emitting periodic corrupt spikes (the #1176/#610 overlap) still
        // confirms.
        m_feedStallStartMs = m_lastWallClockMs;
        SCALEFEED_WARN(QStringLiteral("Scale feed stalled > %1 ms while weight expected "
                                      "(frame %2 active=%3 preheat=%4) — SUSPECTED "
                                      "(not yet confirmed)")
                           .arg(kScaleStaleMs).arg(frameNumber)
                           .arg(m_active ? QStringLiteral("true") : QStringLiteral("false"))
                           .arg(m_preheatActive ? QStringLiteral("true")
                                                : QStringLiteral("false")));
        emit scaleFeedStalled(gapMs);
        return;
    }

    // Still stalled: a genuine sample would have emitted scaleFeedResumed and cancelled
    // confirmation.
    const qint64 confirmGapMs = m_wallClock() - m_feedStallStartMs;
    if (!m_scaleStallConfirmed && confirmGapMs >= kScaleStallConfirmMs) {
        m_scaleStallConfirmed = true;
        SCALEFEED_WARN(QStringLiteral("Scale feed stall CONFIRMED — still dead %1 ms (> %2 ms) "
                                      "with no recovery (frame %3 active=%4 preheat=%5)")
                           .arg(confirmGapMs).arg(kScaleStallConfirmMs).arg(frameNumber)
                           .arg(m_active ? QStringLiteral("true") : QStringLiteral("false"))
                           .arg(m_preheatActive ? QStringLiteral("true")
                                                : QStringLiteral("false")));
        emit scaleFeedStallConfirmed(confirmGapMs);
    }
}

void WeightProcessor::setShotCycleActive(bool active)
{
    if (m_preheatActive == active) return;
    m_preheatActive = active;
    // So a later cycle can re-detect; extraction owns its own reset.
    if (!active && !m_active) resetStallTracking();
}

void WeightProcessor::setTareComplete(bool complete)
{
    if (complete && m_oscillationDetected && !m_oscillationIsPreTare)
        SAWW_INFO(QStringLiteral("Tare confirmed after oscillation, stop-at-weight re-armed"));
    m_tareComplete = complete;
    if (complete) {
        // Re-arms SAW if called mid-shot (e.g. the scale reconnects after a BLE drop).
        m_oscillationDetected = false;
        m_settleCount = 0;
        m_hasLastWeight = false;  // Tare shifts weight baseline — accept first post-tare reading
    }
}

// Without this a static window's tally prints at the NEXT shot's first constant
// sample, stapling one shot's count onto another's.
void WeightProcessor::flushConstantSampleLog()
{
    const LogCollapse::Collapsed collapsed =
        m_constantSampleLog.flush(kConstantSampleLogKey, m_wallClock());
    if (collapsed.suppressed > 0) {
        SCALEFEED_LOG(QStringLiteral("Shot cycle ended: %1 more unchanged-weight samples after the "
                                     "first, over the %2 s since it")
                          .arg(collapsed.suppressed).arg(collapsed.spanMs / 1000));
    }
}

void WeightProcessor::startExtraction()
{
    m_active = true;
    m_stopTriggered = false;
    m_extractionStartTime = 0;  // Set by markExtractionStart() when flow begins
    m_frameWeightSkipSent.clear();
    m_stepExitArbiter.reset();
    m_weightSamples.clear();

    m_lastRawWeight = 0;
    setPreShotZeroOffset(0.0);
    m_hasLastWeight = false;
    m_consecutiveRejections = 0;
    m_awaitingTare = true;
    m_tareLandedSamples = 0;
    m_tareGraceSamples = -1;  // Armed by markExtractionStart(), not here
    m_tareWaitEndedMs = 0;
    m_preTareSamplesSkipped = 0;
    m_currentFrame = -1;
    m_tareComplete = false;
    m_oscillationDetected = false;
    m_settleCount = 0;
    m_lastTareWarnMs = 0;
    m_lastLowFlowLogMs = 0;
    m_flowBecameValidLogged = false;
    m_untaredCupSignalled = false;
    m_highWeightStreakSamples = 0;
    m_lastWallClockMs = 0;
    m_lastSampleTs = 0;
    m_uncalibratedBatchWarned = false;
    // Left standing, the first window to close would divide the whole idle gap by a
    // handful of arrivals.
    resetRateCalibration();
    resetStallTracking();
    resetShotDiagnostics();
    // Keep m_estimatedIntervalMs — it calibrates across shots for the same scale
}

void WeightProcessor::setPreShotZeroOffset(double offsetG)
{
    if (m_preShotZeroOffset == offsetG)
        return;
    m_preShotZeroOffset = offsetG;
    emit preShotZeroOffsetChanged(offsetG);
}

void WeightProcessor::clearPreShotZeroOffset()
{
    setPreShotZeroOffset(0.0);
}

void WeightProcessor::markExtractionStart()
{
    if (!m_active || m_extractionStartTime != 0) return;
    m_extractionStartTime = m_wallClock();
    // Again here: the summary divides arrivals by (now - m_extractionStartTime), so
    // counting from startExtraction() would put the preheat in the numerator only.
    resetShotDiagnostics();
    // Whatever the scale reads after flow begins is its post-tare zero even if it never
    // passes the near-zero window (an untared cup, say), so end the tare wait — but not
    // at this instant. In field logs the DE1 started flow ~50 ms after the app's tare, so
    // in-flight samples carry the OLD zero
    // (tst_WeightProcessor::tareLandingAfterFlowStartIsNotASpike). Hold the wait for a
    // bounded run of arrivals; the near-zero confirmation usually ends it in one or two.
    // Not warned: a scale settling just above the 5 g window would warn every shot, and
    // untaredCupDetected() already carries the real condition.
    // The #610 SAW stop cannot fire before this anyway (extractionElapsed is 0 until
    // now, and it needs > 5 s); the per-frame exit has its own !m_awaitingTare gate.
    // Tare state is read at THIS instant: the offset describes the zero when flow began.
    const bool tareWasObserved = !m_awaitingTare;
    if (m_awaitingTare) m_tareGraceSamples = kTareGraceSamplesAfterFlow;

    // Only if the tare was seen to land: otherwise m_lastRawWeight may be PRE-tare, and
    // one inside the bound would skew the yield and the SAW stop. No correction is the
    // safe direction.
    const double offset = (tareWasObserved && m_hasLastWeight
                           && qAbs(m_lastRawWeight) <= kMaxPreShotZeroOffsetG)
                              ? m_lastRawWeight
                              : 0.0;
    setPreShotZeroOffset(offset);
    if (qAbs(offset) >= 0.05) {
        SAWW_INFO(QStringLiteral("Pre-shot zero was %1 g - correcting every weight this "
                                 "shot, including the final weight, by that much")
                      .arg(offset, 0, 'f', 2));
    }
}

void WeightProcessor::endShotCycle()
{
    // stopExtraction() hangs off shotEnded, gated on flow having STARTED, while
    // startExtraction() arms during preheat — so a cycle aborted before flow (stop
    // tapped, machine abort, BLE drop) would leave SAW armed on the dead shot's target.
    // Not stopExtraction() itself: its diagnostics would log twice per shot.
    m_active = false;

    // Here, not in startExtraction(): flush() spans nowMs - lastEmitMs, so flushing at
    // the next START dates a static window to when the next shot began ("+N identical in
    // the preceding 32400 s" inside the following shot). Not stopExtraction() either:
    // this runs on every cycle exit, aborted-before-flow included.
    flushConstantSampleLog();
}

void WeightProcessor::stopExtraction()
{
    m_active = false;

    // For diagnosing SAW on slow-reporting scales (Bookoo ~2Hz).
    if (m_weightSamples.size() >= 3) {
        qint64 span = m_weightSamples.last().timestamp - m_weightSamples.first().timestamp;
        if (span > 0) {
            double avgIntervalMs = span / static_cast<double>(m_weightSamples.size() - 1);
            // Only the trailing 1 s buffer; the summary below carries the whole-shot
            // range and m_estimatedIntervalMs.
            SCALEFEED_LOG(QStringLiteral("Scale interval: avg %1 ms (%2 Hz) over %3 samples "
                                         "in the trailing 1 s")
                              .arg(static_cast<int>(avgIntervalMs))
                              .arg(1000.0 / avgIntervalMs, 0, 'f', 1)
                              .arg(m_weightSamples.size()));
        }
    }

    // The blind-sample count's own log line is throttled to one per 5 s.
    if (m_djSummaryPending && m_djArrivals > 0 && m_extractionStartTime > 0) {
        m_djSummaryPending = false;
        const qint64 elapsedMs = m_wallClock() - m_extractionStartTime;
        const double perSec = elapsedMs > 0 ? (m_djArrivals * 1000.0 / elapsedMs) : 0.0;
        SCALEFEED_LOG(QStringLiteral("De-jitter summary: %1 arrivals in %2 s (%3/s) | "
                                     "interval %4-%5 ms, committed %6 | batched %7% | "
                                     "max burst %8 | blind samples %9")
                          .arg(m_djArrivals).arg(elapsedMs / 1000.0, 0, 'f', 1)
                          .arg(perSec, 0, 'f', 1)
                          .arg(m_djIntervalMinMs).arg(m_djIntervalMaxMs)
                          .arg(m_estimatedIntervalMs)
                          .arg(m_djArrivals > 0 ? (m_djBatchedArrivals * 100 / m_djArrivals) : 0)
                          .arg(m_djMaxBurstFrames).arg(m_djBlindSamples));
    }

    // Weight samples are kept: settling still needs them for LSLR.
}

void WeightProcessor::resetForRetare()
{
    m_weightSamples.clear();

    m_lastRawWeight = 0;
    setPreShotZeroOffset(0.0);
    m_hasLastWeight = false;
    m_consecutiveRejections = 0;
    m_awaitingTare = true;  // Retare moves the zero point again — same reasoning
    m_tareLandedSamples = 0;
    m_tareGraceSamples = -1;
    m_tareWaitEndedMs = 0;
    m_preTareSamplesSkipped = 0;
    m_extractionStartTime = 0;
    m_stopTriggered = false;
    m_frameWeightSkipSent.clear();
    m_stepExitArbiter.reset();
    m_lastWallClockMs = 0;
    m_lastSampleTs = 0;
    resetRateCalibration();
    resetStallTracking();
    resetShotDiagnostics();  // pre-retare arrivals do not describe the shot that follows
    m_uncalibratedBatchWarned = false;  // Timestamps cleared — de-jitter needs recalibration
    m_lastTareWarnMs = 0;
    m_lastLowFlowLogMs = 0;
    flushConstantSampleLog();
    m_flowBecameValidLogged = false;
    m_highWeightStreakSamples = 0;
    // A retare mid-preheat (cup placed during preheat, #299) can follow a popup already
    // fired for an earlier stale reading; a new untared cup must still re-trigger it
    // (PR Kulitorum/Decenza#1838).
    m_untaredCupSignalled = false;
    SAWW_LOG(QStringLiteral("Reset for auto-retare"));
}

double WeightProcessor::getExpectedDrip(double currentFlowRate) const
{
    // Shared with SettingsCalibration::getExpectedDripFor via
    // SawPrediction::weightedDripPrediction so σ and the kernel stay in lockstep.
    if (m_learningDrips.isEmpty()) {
        // First-shot default, as de1app: flow × (sensor_lag + 0.1s DE1 machine lag).
        return qMin(currentFlowRate * (m_sensorLagSeconds + 0.1), 8.0);
    }

    const qsizetype maxEntries = m_sawConverged ? 12 : 8;
    const double recencyMax = 10.0;
    const double recencyMin = m_sawConverged ? 3.0 : 1.0;

    const qsizetype count = qMin(m_learningDrips.size(), maxEntries);
    QVector<double> drips = m_learningDrips.mid(0, count);
    QVector<double> flows = m_learningFlows.mid(0, count);

    const double prediction = SawPrediction::weightedDripPrediction(
        drips, flows, currentFlowRate, recencyMax, recencyMin);

    if (qIsNaN(prediction)) {
        // Total weight under the kMinTotalWeight floor: every entry's flow is far from
        // currentFlowRate.
        return qMin(currentFlowRate * (m_sensorLagSeconds + 0.1), 8.0);
    }
    return prediction;
}
