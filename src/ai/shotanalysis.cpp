#include "shotanalysis.h"
#include "history/shothistorystorage.h"  // HistoryPhaseMarker

#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {

bool phaseAtTime(const QList<HistoryPhaseMarker>& phases, double t, bool* outIsFlowMode)
{
    if (phases.isEmpty()) return false;
    const HistoryPhaseMarker* active = &phases.first();
    for (const auto& phase : phases) {
        if (phase.time <= t) active = &phase;
        else break;
    }
    if (outIsFlowMode) *outIsFlowMode = active->isFlowMode;
    return true;
}

double lookupOrNaN(const QVector<QPointF>& data, double t)
{
    if (data.isEmpty()) return std::nan("");
    if (t < data.first().x() || t > data.last().x()) return std::nan("");
    for (qsizetype i = 1; i < data.size(); ++i) {
        if (data[i].x() >= t) {
            const double x0 = data[i - 1].x();
            const double x1 = data[i].x();
            const double y0 = data[i - 1].y();
            const double y1 = data[i].y();
            if (x1 <= x0) return y1;
            const double alpha = (t - x0) / (x1 - x0);
            return y0 + alpha * (y1 - y0);
        }
    }
    return data.last().y();
}

} // namespace

ShotAnalysis::ChannelingSeverity ShotAnalysis::detectChannelingFromDerivative(
    const QVector<QPointF>& conductanceDerivative,
    double pourStart, double pourEnd,
    const QVector<DetectionWindow>& windows,
    double* outMaxSpikeTime)
{
    if (outMaxSpikeTime) *outMaxSpikeTime = 0.0;
    if (conductanceDerivative.isEmpty()) return ChannelingSeverity::None;

    // An unrestricted fallback here would re-flag every lever/ramp shot.
    if (windows.isEmpty()) return ChannelingSeverity::None;

    const double analysisStart = pourStart + CHANNELING_DC_POUR_SKIP_SEC;
    // Flat-pressure profiles (E61, Classic Italian) see dC/dt climb at the end
    // as puck erosion raises flow: a dialing observation, not a puck failure.
    const double analysisEnd = pourEnd - CHANNELING_DC_POUR_SKIP_END_SEC;
    double maxSpike = 0.0;
    double maxSpikeTime = 0.0;
    int sustainedCount = 0;

    auto inAnyWindow = [&windows](double t) {
        for (const auto& w : windows) {
            if (t >= w.start && t <= w.end) return true;
        }
        return false;
    };

    // Both signs count: a channel raises conductance, and the post-channel
    // collapse (flow drops, pressure steady) gives sustained negative dC/dt.
    // The lever pressure rise, also negative, is masked by
    // buildChannelingWindows.
    for (const auto& pt : conductanceDerivative) {
        if (pt.x() < analysisStart) continue;
        if (pt.x() > analysisEnd) break;
        if (!inAnyWindow(pt.x())) continue;
        const double v = std::abs(pt.y());
        if (v > maxSpike) {
            maxSpike = v;
            maxSpikeTime = pt.x();
        }
        if (v > CHANNELING_DC_ELEVATED) ++sustainedCount;
    }

    if (outMaxSpikeTime) *outMaxSpikeTime = maxSpikeTime;

    if (sustainedCount > CHANNELING_DC_SUSTAINED_COUNT)
        return ChannelingSeverity::Sustained;
    if (maxSpike > CHANNELING_DC_TRANSIENT_PEAK)
        return ChannelingSeverity::Transient;
    return ChannelingSeverity::None;
}

QVector<ShotAnalysis::DetectionWindow> ShotAnalysis::buildChannelingWindows(
    const QVector<QPointF>& pressure,
    const QVector<QPointF>& flow,
    const QVector<QPointF>& pressureGoal,
    const QVector<QPointF>& flowGoal,
    const QList<HistoryPhaseMarker>& phases,
    double pourStart, double pourEnd)
{
    QVector<DetectionWindow> windows;
    if (pourEnd <= pourStart) return windows;

    // Legacy shots predating phase-marker storage: one whole-pour window, so
    // the detector runs unrestricted.
    if (phases.isEmpty()) {
        windows.append({pourStart, pourEnd});
        return windows;
    }

    // Pressure is the time grid: it always spans the full shot, while flow
    // can be missing during early fill on some scales.
    const QVector<QPointF>& grid = !pressure.isEmpty() ? pressure : flow;
    if (grid.isEmpty()) return windows;

    DetectionWindow current{-1.0, -1.0};
    auto flushCurrent = [&]() {
        if (current.start >= 0 && current.end > current.start) {
            if (!windows.isEmpty()
                && current.start - windows.last().end <= WINDOW_GAP_MERGE_SEC) {
                windows.last().end = current.end;
            } else {
                windows.append(current);
            }
        }
        current = {-1.0, -1.0};
    };

    // Same trims as detectChannelingFromDerivative, so windows do not
    // overstate coverage.
    const double analysisStart = pourStart + CHANNELING_DC_POUR_SKIP_SEC;
    const double analysisEnd = pourEnd - CHANNELING_DC_POUR_SKIP_END_SEC;

    for (const auto& pt : grid) {
        const double t = pt.x();
        if (t < analysisStart) continue;
        if (t > analysisEnd) break;

        bool isFlowMode = false;
        if (!phaseAtTime(phases, t, &isFlowMode)) {
            flushCurrent();
            continue;
        }

        const QVector<QPointF>& goalSeries = isFlowMode ? flowGoal : pressureGoal;
        const QVector<QPointF>& actualSeries = isFlowMode ? flow : pressure;

        const double goalNow = lookupOrNaN(goalSeries, t);
        const double goalPast = lookupOrNaN(goalSeries, t - WINDOW_HALF_SEC);
        const double goalFut = lookupOrNaN(goalSeries, t + WINDOW_HALF_SEC);
        const double actual = lookupOrNaN(actualSeries, t);

        if (std::isnan(goalNow) || std::isnan(goalPast) || std::isnan(goalFut)
            || std::isnan(actual)) {
            flushCurrent();
            continue;
        }
        if (goalNow < WINDOW_MIN_GOAL) {
            flushCurrent();
            continue;
        }

        // Low-pressure soak: see WINDOW_MIN_EXTRACTION_BAR.
        if (!isFlowMode && goalNow < WINDOW_MIN_EXTRACTION_BAR) {
            flushCurrent();
            continue;
        }

        const double relPast = std::abs(goalPast - goalNow) / goalNow;
        const double relFut = std::abs(goalFut - goalNow) / goalNow;
        if (relPast > WINDOW_STATIONARY_REL || relFut > WINDOW_STATIONARY_REL) {
            flushCurrent();
            continue;
        }

        const double convergenceErr = std::abs(actual - goalNow) / goalNow;
        if (convergenceErr > WINDOW_CONVERGED_REL) {
            flushCurrent();
            continue;
        }

        // Exclude samples where pressure is RISING fast, in either mode. Two
        // intentional ramps drop conductance the way a channel does:
        //   * Flow-mode lever rise: steady flow goal (e.g. 7.5 ml/s) while
        //     the puck builds pressure toward a ceiling exit (Cremina,
        //     Damian LRv3, 80's Espresso preinfusion).
        //   * Pressure-mode rise-and-hold: actual within 15 % of a locked
        //     goal (e.g. 7.8 bar) passes convergence while still ramping, and
        //     dC/dt clamps at its negative floor. Shot 889, a clean 35.6 g
        //     80's Espresso, falsely fired channeling this way.
        // Only rises are fenced. Real puck failures collapse flow under
        // roughly stable pressure, and falling pressure (bloom, pressure →
        // flow handoff) is a real signal or an expected transient.
        {
            const double pressureNow = lookupOrNaN(pressure, t);
            const double pressureFut = lookupOrNaN(pressure, t + WINDOW_HALF_SEC);
            if (!std::isnan(pressureNow) && !std::isnan(pressureFut)
                && pressureNow > 0.5
                && pressureFut > pressureNow * (1.0 + WINDOW_STATIONARY_REL)) {
                flushCurrent();
                continue;
            }
        }

        if (current.start < 0) {
            current.start = t;
        }
        current.end = t;
    }
    flushCurrent();

    return windows;
}

bool ShotAnalysis::shouldSkipChannelingCheck(const QString& beverageType,
                                               const QVector<QPointF>& flowData,
                                               double pourStart, double pourEnd)
{
    QString bev = beverageType.toLower();
    // No puck for dC/dt to score: paper filter, steeping, a steam health
    // check, or water through an empty portafilter.
    if (bev == QStringLiteral("filter")
        || bev == QStringLiteral("pourover")
        || bev == QStringLiteral("tea")
        || bev == QStringLiteral("steam")
        || bev == QStringLiteral("cleaning"))
        return true;

    if (pourStart < pourEnd && !flowData.isEmpty()) {
        double sum = 0;
        int count = 0;
        for (const auto& fp : flowData) {
            if (fp.x() < pourStart) continue;
            if (fp.x() > pourEnd) break;
            if (fp.y() > 0.05) { sum += fp.y(); ++count; }
        }
        if (count > 0 && (sum / count) > CHANNELING_MAX_AVG_FLOW)
            return true;
    }

    return false;
}

double ShotAnalysis::findValueAtTime(const QVector<QPointF>& data, double time)
{
    if (data.isEmpty()) return 0.0;
    for (const auto& pt : data) {
        if (pt.x() >= time) return pt.y();
    }
    return data.last().y();
}

ShotAnalysis::GrindCheck ShotAnalysis::analyzeFlowVsGoal(
    const QVector<QPointF>& flow,
    const QVector<QPointF>& flowGoal,
    const QList<HistoryPhaseMarker>& phases,
    double pourStart, double pourEnd,
    const QString& beverageType,
    const QStringList& analysisFlags,
    const QVector<QPointF>& pressure,
    double targetWeightG,
    double finalWeightG,
    bool profileKbResolved,
    const QVector<double>& framePressureLimitsBar)
{
    GrindCheck result;

    const QString bev = beverageType.toLower();
    const bool bevSkip = (bev == QStringLiteral("filter")
                          || bev == QStringLiteral("pourover")
                          || bev == QStringLiteral("tea")
                          || bev == QStringLiteral("steam")
                          || bev == QStringLiteral("cleaning"));
    if (analysisFlags.contains(QStringLiteral("grind_check_skip")) || bevSkip) {
        result.skipped = true;
        return result;
    }

    // Gusher arm (see YIELD_OVERSHOOT_RATIO_MIN): no pressure/flow window,
    // since a gusher never sustains pressure.
    if (targetWeightG > 0.0 && finalWeightG > 0.0
        && (finalWeightG / targetWeightG) > YIELD_OVERSHOOT_RATIO_MIN) {
        result.hasData = true;
        result.yieldOvershoot = true;
    }

    if (pourStart >= pourEnd || flow.isEmpty())
        return result;

    // Arm 1 counts only samples inside flow-mode phases: in pressure-controlled
    // phases the "flow goal" is a safety limiter (80's Espresso rise+decline,
    // Cremina lever, Londinium pour), the classic false-positive source. The
    // GRIND_*_SKIP_SEC trims apply within each range.
    struct Range { double start; double end; double limitBar = 0.0; };
    QVector<Range> flowModeRanges;
    // Without profile context (no exact alias, #1198 prefix hit or editor-type
    // default) the "flow goal" may be a limiter, ramp-down or pump-ramp curve,
    // so Arm 1 is skipped by leaving flowModeRanges empty
    // (skip-grind-arm1-when-kb-unresolved).
    if (profileKbResolved && !phases.isEmpty()) {
        // The pump-ramp trim belongs to the first flow-mode phase at
        // pourStart, where the pump leaves idle; an earlier fill phase is
        // dropped by the pour-window gate anyway and must not consume it.
        // The 0.1 s margin absorbs BLE timestamp jitter.
        //
        // Both trims must leave kMinPostTrimRangeSec: on extreme puck
        // failures the first flow-mode phase can be a fraction of a second,
        // and trimming it away would report no data instead of the gusher.
        constexpr double kMinPostTrimRangeSec = 1.0;
        bool firstFlowModeAtPourStartSeen = false;
        for (qsizetype i = 0; i < phases.size(); ++i) {
            if (!phases[i].isFlowMode) continue;
            double start = phases[i].time;
            double end = (i + 1 < phases.size()) ? phases[i + 1].time : pourEnd;
            if (!firstFlowModeAtPourStartSeen
                && phases[i].time + 0.1 >= pourStart) {
                if ((end - start) - GRIND_PUMP_RAMP_SKIP_SEC >= kMinPostTrimRangeSec) {
                    start += GRIND_PUMP_RAMP_SKIP_SEC;
                }
                firstFlowModeAtPourStartSeen = true;
            }
            // Also "pressure_unconfirmed": usually a real limiter engagement
            // that crossed between BLE samples. Trimming a clean tail is
            // harmless; keeping a limiter-suppressed one biases toward "too fine".
            if (i + 1 < phases.size()
                && (phases[i + 1].transitionReason.compare(
                        QStringLiteral("pressure"), Qt::CaseInsensitive) == 0
                    || phases[i + 1].transitionReason.compare(
                        QStringLiteral("pressure_unconfirmed"), Qt::CaseInsensitive) == 0)) {
                if ((end - start) - GRIND_LIMITER_TAIL_SKIP_SEC >= kMinPostTrimRangeSec) {
                    end -= GRIND_LIMITER_TAIL_SKIP_SEC;
                }
            }
            const int frame = phases[i].frameNumber;
            const double limit = (frame >= 0 && frame < framePressureLimitsBar.size())
                ? framePressureLimitsBar[frame] : 0.0;
            if (end > start) flowModeRanges.append({start, end, limit});
        }
    }
    // Arm 1: flow-vs-goal averaging.
    if (!flowModeRanges.isEmpty() && !flowGoal.isEmpty()) {
        auto rangeAt = [&flowModeRanges](double t) -> const Range* {
            for (const auto& r : flowModeRanges) {
                if (t >= r.start && t <= r.end) return &r;
            }
            return nullptr;
        };

        double actualSum = 0, goalSum = 0;
        qsizetype count = 0;
        qsizetype pinned = 0;
        for (const auto& fp : flow) {
            const double t = fp.x();
            if (t < pourStart || t > pourEnd) continue;
            const Range* range = rangeAt(t);
            if (!range) continue;
            const double goal = findValueAtTime(flowGoal, t);
            if (goal < FLOW_GOAL_MIN_AVG) continue;  // preinfusion sentinel / unset goal
            // Stationarity gate (#1128); see FLOW_GOAL_STATIONARY_REL for why
            // it clamps rather than using lookupOrNaN.
            const double goalPast = findValueAtTime(
                flowGoal, t - FLOW_GOAL_STATIONARY_HALF_SEC);
            const double goalFut = findValueAtTime(
                flowGoal, t + FLOW_GOAL_STATIONARY_HALF_SEC);
            const double denom = std::max(goal, FLOW_GOAL_MIN_AVG);
            if (std::abs(goalPast - goal) / denom > FLOW_GOAL_STATIONARY_REL
                || std::abs(goalFut - goal) / denom > FLOW_GOAL_STATIONARY_REL) {
                continue;
            }
            actualSum += fp.y();
            goalSum += goal;
            ++count;
            if (range->limitBar > 0.0 && !pressure.isEmpty()
                && findValueAtTime(pressure, t) >= range->limitBar - GRIND_LIMITER_PIN_MARGIN_BAR
                && fp.y() < goal * (1.0 - GRIND_LIMITER_PIN_SHORTFALL)) {
                ++pinned;
            }
        }

        result.sampleCount = count;
        if (count >= 5) {
            result.hasData = true;
            result.delta = (actualSum / count) - (goalSum / count);
            result.limiterPinned =
                static_cast<double>(pinned) / static_cast<double>(count) >= GRIND_LIMITER_PIN_FRACTION;
        }
    }

    // Arm 2: choked-puck check on pressure-mode portions of the pour. With no
    // pressure-mode markers (lever profiles marked isFlowMode throughout) the
    // whole pour is a candidate; the per-sample CHOKED_PRESSURE_MIN_BAR gate
    // still restricts it to pressurized samples.
    if (pressure.isEmpty())
        return result;

    QVector<Range> pressureModeRanges;
    for (qsizetype i = 0; i < phases.size(); ++i) {
        if (phases[i].isFlowMode) continue;
        const double start = phases[i].time;
        const double end = (i + 1 < phases.size()) ? phases[i + 1].time : pourEnd;
        if (end > start) pressureModeRanges.append({start, end});
    }
    auto inPressureMode = [&pressureModeRanges](double t) {
        if (pressureModeRanges.isEmpty()) return true;
        for (const auto& r : pressureModeRanges) {
            if (t >= r.start && t <= r.end) return true;
        }
        return false;
    };

    double pressurizedDuration = 0.0;
    double flowSum = 0.0;
    qsizetype flowSamples = 0;
    double prevX = 0.0;
    bool prevValid = false;
    for (const auto& fp : flow) {
        if (fp.x() < pourStart || fp.x() > pourEnd
            || !inPressureMode(fp.x())) {
            prevValid = false;
            continue;
        }
        const double press = findValueAtTime(pressure, fp.x());
        if (press < CHOKED_PRESSURE_MIN_BAR) {
            prevValid = false;
            continue;
        }
        if (prevValid) {
            const double dt = fp.x() - prevX;
            if (dt > 0 && dt < 1.0)  // cap dt to ignore samples after a gap
                pressurizedDuration += dt;
        }
        flowSum += fp.y();
        ++flowSamples;
        prevX = fp.x();
        prevValid = true;
    }

    // Recorded on gate failure too. `gatePassed` is the flow arm's 15s ≥ 4 bar
    // gate, which silenced shot 745 before PR Kulitorum/Decenza#966 split the
    // arms; the yield arm's looser gate is readable from `flowSamples`.
    result.gateRan = true;
    result.gateFlowSamples = flowSamples;
    result.gatePressurizedDurationSec = pressurizedDuration;
    result.gateMeanPressurizedFlowMlPerSec = flowSamples > 0 ? flowSum / flowSamples : 0.0;
    result.gateYieldRatio = (targetWeightG > 0.0 && finalWeightG > 0.0)
        ? finalWeightG / targetWeightG : 0.0;
    result.gatePassed = flowSamples >= 5 && pressurizedDuration >= CHOKED_DURATION_MIN_SEC;

    // Split gates: the flow arm needs sustained pressure (≥ 15s ≥ 4 bar) for a
    // meaningful mean; the yield arm needs only ≥ 5 pressurized samples. A
    // shared gate missed shot 745 (Adaptive v2, 35s pour, 64% yield, ~8.8 s
    // pressurized). See #963 (tighten-grind-yield-shortfall-arm).
    if (flowSamples >= 5) {
        const bool flowArmGatesPassed = result.gatePassed;

        bool flowChoked = false;
        if (flowArmGatesPassed) {
            flowChoked = result.gateMeanPressurizedFlowMlPerSec < CHOKED_FLOW_MAX_MLPS;
        }

        // Yield-ratio arm: same diagnosis (grind too fine), milder severity.
        const bool yieldShortfall = targetWeightG > 0.0
            && finalWeightG > 0.0
            && (finalWeightG / targetWeightG) < CHOKED_YIELD_RATIO_MAX;

        if (flowArmGatesPassed || yieldShortfall) {
            result.hasData = true;
        }

        if (flowChoked || yieldShortfall) {
            result.chokedPuck = true;
            result.sampleCount = flowSamples;
            // Leave delta carrying its flow-vs-goal meaning; consumers
            // short-circuit on chokedPuck before reading delta.
        } else if (flowArmGatesPassed
                   && !result.yieldOvershoot
                   && !result.limiterPinned
                   && std::abs(result.delta) <= FLOW_DEVIATION_THRESHOLD) {
            result.verifiedClean = true;
            // sampleCount stays as Arm 1 set it, before its own ≥ 5 gate, so
            // it can be 0-4 here.
        }
    }

    return result;
}

bool ShotAnalysis::detectGrindIssue(const QVector<QPointF>& flow,
                                     const QVector<QPointF>& flowGoal,
                                     const QList<HistoryPhaseMarker>& phases,
                                     double pourStart, double pourEnd,
                                     const QString& beverageType,
                                     const QStringList& analysisFlags,
                                     const QVector<QPointF>& pressure,
                                     double targetWeightG,
                                     double finalWeightG)
{
    const GrindCheck r = analyzeFlowVsGoal(flow, flowGoal, phases, pourStart, pourEnd,
                                            beverageType, analysisFlags, pressure,
                                            targetWeightG, finalWeightG);
    if (r.skipped || !r.hasData) return false;
    return r.chokedPuck || r.yieldOvershoot || r.limiterPinned
        || std::abs(r.delta) > FLOW_DEVIATION_THRESHOLD;
}

bool ShotAnalysis::detectPourTruncated(const QVector<QPointF>& pressure,
                                        double pourStart, double pourEnd,
                                        const QString& beverageType)
{
    // Non-espresso modes legitimately run below PRESSURE_FLOOR_BAR.
    const QString bev = beverageType.toLower();
    if (bev == QStringLiteral("filter")
        || bev == QStringLiteral("pourover")
        || bev == QStringLiteral("tea")
        || bev == QStringLiteral("steam")
        || bev == QStringLiteral("cleaning"))
        return false;

    if (pressure.size() < 10 || pourEnd <= pourStart) return false;

    // Pour window only: some profiles spike briefly during fill, before the
    // puck is engaged.
    double peakBar = 0.0;
    for (const auto& pt : pressure) {
        if (pt.x() < pourStart) continue;
        if (pt.x() > pourEnd) break;
        if (pt.y() > peakBar) peakBar = pt.y();
    }
    return peakBar < PRESSURE_FLOOR_BAR;
}

bool ShotAnalysis::detectSkipFirstFrame(const QList<HistoryPhaseMarker>& phases,
                                        int expectedFrameCount,
                                        double firstFrameConfiguredSeconds)
{
    if (phases.isEmpty())
        return false;

    if (expectedFrameCount >= 0 && expectedFrameCount < 2)
        return false;

    // Decenza inserts a synthetic "Start" marker at extraction start before any
    // real frame-change markers. Ignore it so we can track "did we ever see
    // frame 0 before a non-zero frame?" against saved history.
    qsizetype firstRealMarker = 0;
    if (phases.first().label == QStringLiteral("Start") && phases.first().frameNumber == 0)
        firstRealMarker = 1;

    bool sawFrameZero = false;
    for (qsizetype i = firstRealMarker; i < phases.size(); ++i) {
        const HistoryPhaseMarker& phase = phases[i];
        if (phase.frameNumber < 0)
            continue;
        if (expectedFrameCount >= 0 && phase.frameNumber >= expectedFrameCount)
            continue;

        if (phase.frameNumber == 0) {
            sawFrameZero = true;
            continue;
        }

        // A first frame that exited on its own CONFIRMED condition ran as
        // designed: preinfusion/fill frames routinely exit long before their
        // max duration. The first non-zero frame's marker records why the
        // PRECEDING frame exited. MainController records "pressure"/"flow"/
        // "weight" when the exit held at the transition sample or by one-sample
        // extrapolation (#1813; FrameExit::inferReason in
        // machine/frameexitreason.h, which gives no tolerance to a flat or
        // receding signal). "*_unconfirmed", "time" and empty (old data) fall
        // through: a genuinely skipped frame lands in the unconfirmed branch,
        // so trusting those would mask this bug. Intentionally exact-match.
        if (phase.transitionReason.compare(QStringLiteral("pressure"), Qt::CaseInsensitive) == 0
                || phase.transitionReason.compare(QStringLiteral("flow"), Qt::CaseInsensitive) == 0
                || phase.transitionReason.compare(QStringLiteral("weight"), Qt::CaseInsensitive) == 0)
            return false;

        // FW-bug branch: parity with the de1app Tcl plugin, which polls during
        // extraction and can only catch it before t=2 s.
        if (!sawFrameZero)
            return phase.time < 2.0;

        // Short-first-step branch: BLE jitter lands the frame-1 marker a few
        // hundred ms early, so a 1.87 s actual on a 2 s configured frame (94 %
        // of plan) must not flag.
        return phase.time < skipFirstFrameCutoffSec(firstFrameConfiguredSeconds);
    }

    return false;
}

ShotAnalysis::AnalysisResult ShotAnalysis::analyzeShot(
    const QVector<QPointF>& pressure,
    const QVector<QPointF>& flow,
    const QVector<QPointF>& weight,
    const QVector<QPointF>& conductanceDerivative,
    const QList<HistoryPhaseMarker>& phases,
    const QString& beverageType,
    double duration,
    const QVector<QPointF>& pressureGoal,
    const QVector<QPointF>& flowGoal,
    const QStringList& analysisFlags,
    double firstFrameConfiguredSeconds,
    double targetWeightG,
    double finalWeightG,
    int expectedFrameCount,
    const std::optional<ExpertBand>& expertBand,
    bool profileKbResolved,
    const QVector<double>& framePressureLimitsBar)
{
    AnalysisResult result;
    QVariantList& lines = result.lines;
    DetectorResults& d = result.detectors;

    if (pressure.size() < 10) {
        QVariantMap line;
        line["text"] = QStringLiteral("Not enough data to analyze.");
        line["type"] = QStringLiteral("observation");
        line["kind"] = QStringLiteral("insufficient_data");
        lines.append(line);
        // Detectors stay at defaults (every `checked` false); the category is
        // set so strict enum matches never see an empty string.
        d.verdictCategory = QStringLiteral("insufficientData");
        return result;
    }

    // --- Find phase boundaries ---
    double preinfEnd = 0, pourStart = 0, pourEnd = duration;
    for (const auto& phase : phases) {
        QString label = phase.label.toLower();
        if (label.contains("infus") || label == "start") preinfEnd = phase.time;
        if (label.contains("pour")) pourStart = phase.time;
        if (label == "end") pourEnd = phase.time;
    }
    if (pourStart == 0 && preinfEnd > 0) pourStart = preinfEnd;
    d.pourStartSec = pourStart;
    d.pourEndSec = pourEnd;

    // --- Pour-truncated detection (runs first; dominates the cascade) ---
    // The channeling / flow-trend / grind blocks would read curves the failed
    // puck did not produce, so they are skipped. detectPourTruncated does not
    // return the peak; it is computed here for the warning text.
    const bool pourTruncated = detectPourTruncated(pressure, pourStart, pourEnd, beverageType);
    d.pourTruncated = pourTruncated;
    double peakPressureBar = 0.0;
    if (pourTruncated) {
        for (const auto& pt : pressure) {
            if (pt.x() < pourStart) continue;
            if (pt.x() > pourEnd) break;
            if (pt.y() > peakPressureBar) peakPressureBar = pt.y();
        }
        d.peakPressureBar = peakPressureBar;
    }

    // --- dC/dt analysis (channeling) ---
    bool skipChanneling = pourTruncated
        || shouldSkipChannelingCheck(beverageType, flow, pourStart, pourEnd)
        || analysisFlags.contains(QStringLiteral("channeling_expected"));

    if (!skipChanneling && !conductanceDerivative.isEmpty()) {
        const QVector<DetectionWindow> windows = buildChannelingWindows(
            pressure, flow, pressureGoal, flowGoal, phases, pourStart, pourEnd);

        double spikeTime = 0.0;
        ChannelingSeverity severity = detectChannelingFromDerivative(
            conductanceDerivative, pourStart, pourEnd, windows, &spikeTime);

        d.channelingChecked = true;
        d.channelingSpikeTimeSec = spikeTime;
        QVariantMap line;
        if (severity == ChannelingSeverity::Sustained) {
            d.channelingSeverity = QStringLiteral("sustained");
            line["text"] = QStringLiteral("Sustained channeling detected in dC/dt \u2014 puck prep issue");
            line["type"] = QStringLiteral("warning");
            line["kind"] = QStringLiteral("channeling_sustained");
        } else if (severity == ChannelingSeverity::Transient) {
            d.channelingSeverity = QStringLiteral("transient");
            line["text"] = QStringLiteral("Transient channel at %1s (self-healed)").arg(spikeTime, 0, 'f', 0);
            line["type"] = QStringLiteral("caution");
            line["kind"] = QStringLiteral("channeling_transient");
        } else {
            d.channelingSeverity = QStringLiteral("none");
            line["text"] = QStringLiteral("Puck stable \u2014 no channeling spikes in dC/dt");
            line["type"] = QStringLiteral("good");
            line["kind"] = QStringLiteral("channeling_none");
        }
        lines.append(line);
    }

    // --- Flow trend during extraction ---
    // Skipped where rising/falling flow is intentional (e.g. Cremina lever), and
    // on a truncated pour, where it is meaningless.
    const bool flowTrendOk = analysisFlags.contains(QStringLiteral("flow_trend_ok"));
    if (!pourTruncated && !flowTrendOk && pourStart > 0 && pourEnd > pourStart && flow.size() > 10) {
        double flowStartSum = 0, flowEndSum = 0;
        int flowStartCount = 0, flowEndCount = 0;
        const double pourSpan = pourEnd - pourStart;
        for (const auto& fp : flow) {
            if (fp.x() < pourStart || fp.x() > pourEnd) continue;
            double progress = (fp.x() - pourStart) / pourSpan;
            if (progress < 0.3) { flowStartSum += fp.y(); ++flowStartCount; }
            if (progress > 0.7) { flowEndSum += fp.y(); ++flowEndCount; }
        }
        if (flowStartCount > 0 && flowEndCount > 0) {
            const double delta = (flowEndSum / flowEndCount) - (flowStartSum / flowStartCount);
            d.flowTrendChecked = true;
            d.flowTrendDeltaMlPerSec = delta;
            if (delta > 0.5) {
                d.flowTrend = QStringLiteral("rising");
                QVariantMap line;
                line["text"] = QStringLiteral("Flow rose %1 mL/s during extraction (puck erosion)").arg(delta, 0, 'f', 1);
                line["type"] = QStringLiteral("caution");
                line["kind"] = QStringLiteral("flow_rising");
                lines.append(line);
            } else if (delta < -0.5) {
                d.flowTrend = QStringLiteral("falling");
                QVariantMap line;
                line["text"] = QStringLiteral("Flow dropped %1 mL/s (fines migration or clogging)").arg(std::abs(delta), 0, 'f', 1);
                line["type"] = QStringLiteral("caution");
                line["kind"] = QStringLiteral("flow_falling");
                lines.append(line);
            } else {
                d.flowTrend = QStringLiteral("stable");
            }
        }
    }

    // --- Preinfusion drip ---
    if (preinfEnd > 0 && !weight.isEmpty()) {
        double preinfWeight = 0;
        for (const auto& wp : weight) {
            if (wp.x() <= preinfEnd) preinfWeight = wp.y();
            else break;
        }
        const double firstPhaseTime = phases.isEmpty() ? 0 : phases.first().time;
        const double preinfDuration = preinfEnd - firstPhaseTime;
        if (preinfWeight > 0.5 && preinfDuration > 1.0) {
            d.preinfusionObserved = true;
            d.preinfusionDripWeightG = preinfWeight;
            d.preinfusionDripDurationSec = preinfDuration;
            QVariantMap line;
            line["text"] = QStringLiteral("Preinfusion: %1g in %2s")
                .arg(preinfWeight, 0, 'f', 1).arg(preinfDuration, 0, 'f', 1);
            line["type"] = QStringLiteral("observation");
            line["kind"] = QStringLiteral("preinfusion_drip");
            lines.append(line);
        }
    }

    // --- Flow vs goal (grind direction) ---
    // Suppressed on a truncated pour: with peak < 2.5 bar delta sits at ~0 and
    // the pressure-mode arms never reach 4 bar, so it would read "no signal"
    // and give a false "Clean shot" verdict.
    const GrindCheck grind = pourTruncated
        ? GrindCheck{}
        : analyzeFlowVsGoal(flow, flowGoal, phases,
                            pourStart, pourEnd,
                            beverageType, analysisFlags,
                            pressure,
                            targetWeightG, finalWeightG,
                            profileKbResolved, framePressureLimitsBar);
    // Like the other `checked` flags: false when suppressed, so `hasData ==
    // false` is not misread as "ran but found nothing".
    d.grindChecked = !pourTruncated && !grind.skipped;
    d.grindHasData = grind.hasData;
    d.grindChokedPuck = grind.chokedPuck;
    d.grindYieldOvershoot = grind.yieldOvershoot;
    d.grindLimiterPinned = grind.limiterPinned;
    d.grindVerifiedClean = grind.verifiedClean;
    d.grindFlowDeltaMlPerSec = grind.delta;
    d.grindSampleCount = grind.sampleCount;
    d.grindGateRan = grind.gateRan;
    d.grindGatePassed = grind.gatePassed;
    d.grindGateFlowSamples = grind.gateFlowSamples;
    d.grindGatePressurizedDurationSec = grind.gatePressurizedDurationSec;
    d.grindGateMeanPressurizedFlowMlPerSec = grind.gateMeanPressurizedFlowMlPerSec;
    d.grindGateYieldRatio = grind.gateYieldRatio;
    // Coverage (see DetectorResults::grindCoverage). pourEnd <= pourStart
    // means a malformed marker stream (legacy time-base bug).
    if (!pourTruncated && pourEnd > pourStart) {
        if (grind.skipped) {
            d.grindCoverage = QStringLiteral("skipped");
        } else if (grind.verifiedClean) {
            d.grindCoverage = QStringLiteral("verified");
        } else if (!grind.hasData) {
            d.grindCoverage = QStringLiteral("notAnalyzable");
        } else {
            // An issue fired; coverage is data availability, not health.
            d.grindCoverage = QStringLiteral("verified");
        }
    }
    if (grind.hasData) {
        if (grind.yieldOvershoot) {
            // Gusher. Ranked above chokedPuck (they co-fire only via its flow
            // sub-arm, which a gusher cannot satisfy in practice) and the
            // directional cautions, matching the verdict cascade.
            d.grindDirection = QStringLiteral("yieldOvershoot");
            const double overG = finalWeightG - targetWeightG;
            QVariantMap line;
            line["text"] = QStringLiteral("Yield ran %1 g over target \u2014 "
                "puck offered too little resistance, grind way too coarse")
                .arg(overG, 0, 'f', 1);
            line["type"] = QStringLiteral("warning");
            line["kind"] = QStringLiteral("grind_yield_overshoot");
            lines.append(line);
        } else if (grind.chokedPuck) {
            d.grindDirection = QStringLiteral("chokedPuck");
            QVariantMap line;
            line["text"] = QStringLiteral("Pour produced near-zero flow while pressure held \u2014 "
                "puck choked, grind way too fine");
            line["type"] = QStringLiteral("warning");
            line["kind"] = QStringLiteral("grind_choked_puck");
            lines.append(line);
        } else if (grind.limiterPinned) {
            d.grindDirection = QStringLiteral("tooFine");
            QVariantMap line;
            line["text"] = QStringLiteral("Flow stayed under target with pressure at the step's limit \u2014 "
                "grind too fine");
            line["type"] = QStringLiteral("caution");
            line["kind"] = QStringLiteral("grind_limiter_pinned");
            lines.append(line);
        } else if (grind.delta < -FLOW_DEVIATION_THRESHOLD) {
            d.grindDirection = QStringLiteral("tooFine");
            QVariantMap line;
            line["text"] = QStringLiteral("Flow averaged %1 ml/s below target \u2014 grind may be too fine")
                .arg(std::abs(grind.delta), 0, 'f', 1);
            line["type"] = QStringLiteral("caution");
            line["kind"] = QStringLiteral("grind_too_fine");
            lines.append(line);
        } else if (grind.delta > FLOW_DEVIATION_THRESHOLD) {
            d.grindDirection = QStringLiteral("tooCoarse");
            QVariantMap line;
            line["text"] = QStringLiteral("Flow averaged %1 ml/s above target \u2014 grind may be too coarse")
                .arg(grind.delta, 0, 'f', 1);
            line["type"] = QStringLiteral("caution");
            line["kind"] = QStringLiteral("grind_too_coarse");
            lines.append(line);
        } else {
            d.grindDirection = QStringLiteral("onTarget");
            if (grind.verifiedClean) {
                // With sampleCount == 0 Arm 1 never ran (e.g. a KB-unresolved
                // profile), so the text must not claim a flow-vs-goal result.
                QVariantMap line;
                if (grind.sampleCount > 0) {
                    line["text"] = QStringLiteral("Grind tracked goal during pour");
                } else {
                    line["text"] = QStringLiteral("Puck sustained healthy pressure during pour");
                }
                line["type"] = QStringLiteral("good");
                line["kind"] = QStringLiteral("grind_clean");
                lines.append(line);
            }
        }
    } else if (d.grindCoverage == QStringLiteral("notAnalyzable")) {
        // Common on two-frame Preinfusion + Pour profiles (A-Flow, La Pavoni,
        // Malabar, Italian Style): Arm 1's flow-mode windows end before
        // pourStart and Arm 2's pressurized-duration gate is not met.
        QVariantMap line;
        line["text"] = QStringLiteral("Could not analyze grind on this profile shape — "
            "check flow trend, channeling, and taste instead");
        line["type"] = QStringLiteral("observation");
        line["kind"] = QStringLiteral("grind_not_analyzable");
        lines.append(line);
    }

    // --- Pour truncated (puck failure) ---
    // The curve cannot tell the causes apart, so the verdict says to fix prep
    // and pull again rather than tune off this shot.
    if (pourTruncated) {
        QVariantMap line;
        line["text"] = QStringLiteral("Pour never pressurized (peak %1 bar) \u2014 "
            "puck offered no resistance. Likely causes: grind way too coarse, "
            "distribution failure, no/loose puck, severe underdose, or profile "
            "without a pressure cap.")
            .arg(peakPressureBar, 0, 'f', 1);
        line["type"] = QStringLiteral("warning");
        line["kind"] = QStringLiteral("pour_truncated");
        lines.append(line);
    }

    // --- Skip-first-frame ---
    const bool skipFirstFrame = detectSkipFirstFrame(
        phases, expectedFrameCount, firstFrameConfiguredSeconds);
    d.skipFirstFrame = skipFirstFrame;
    if (skipFirstFrame) {
        QVariantMap line;
        line["text"] = QStringLiteral("First profile step skipped \u2014 "
            "likely a DE1 firmware bug (power-cycle machine to fix) "
            "or first step too short (check profile settings)");
        line["type"] = QStringLiteral("warning");
        line["kind"] = QStringLiteral("skip_first_frame");
        lines.append(line);
    }

    // --- Expert-recommended operating band (change: flag-off-expert-band-in-shot-summary) ---
    // Soft, taste-deferring observation that peak pressure or extraction flow
    // ran outside the profile's cited band. Gated on the curve-knowable
    // confounders (pour truncated, channeling); bean freshness is left to the
    // advisor prose (D8). Never states a grind direction, since band-vs-actual
    // is confounded (D3/#1155), and touches no badge (D11).
    bool expertBandFired = false;
    if (expertBand && !pourTruncated) {
        const ExpertBand& band = *expertBand;
        const bool channelingFired =
            d.channelingChecked
            && d.channelingSeverity != QStringLiteral("none");
        if (!channelingFired) {
            double observed = std::numeric_limits<double>::quiet_NaN();
            QString axisLabel, unit;
            if (band.axis == ExpertBand::Axis::PressurePeak) {
                // peakPressureBar is only populated when pour-truncated fires.
                double pk = 0.0;
                for (const auto& pt : pressure) {
                    if (pt.x() < pourStart) continue;
                    if (pt.x() > pourEnd) break;
                    if (pt.y() > pk) pk = pt.y();
                }
                observed = pk;
                axisLabel = QStringLiteral("peak pressure");
                unit = QStringLiteral("bar");
            } else if (band.axis == ExpertBand::Axis::ExtractionFlow) {
                // SUSTAINED (median) flow, not peak: a flow-controlled profile
                // touches its setpoint on every shot, so peak ≈ commanded flow
                // even when the limiter has choked real flow far below it (Rao
                // Allongé too fine: mean ~2–3 ml/s, peak ~4.5). An absolute
                // median, not analyzeFlowVsGoal's goal-relative delta.
                // Unfiltered over the pour, which suits Allongé (~constant
                // 4.5 ml/s); a pour mixing flow rates would need a
                // flow-mode-scoped window. Empty window → NaN → no-op.
                std::vector<double> fv;
                for (const auto& fp : flow) {
                    if (fp.x() < pourStart) continue;
                    if (fp.x() > pourEnd) break;
                    fv.push_back(fp.y());
                }
                if (!fv.empty()) {
                    std::sort(fv.begin(), fv.end());
                    const size_t n = fv.size();
                    observed = (n % 2) ? fv[n / 2]
                                       : 0.5 * (fv[n / 2 - 1] + fv[n / 2]);
                }
                axisLabel = QStringLiteral("extraction flow");
                unit = QStringLiteral("ml/s");
            }
            const double margin =
                (band.axis == ExpertBand::Axis::PressurePeak)
                    ? EXPERT_BAND_PRESSURE_MARGIN_BAR
                    : EXPERT_BAND_FLOW_MARGIN_MLPS;
            const bool belowFloor =
                band.lo && observed < *band.lo - margin;
            const bool aboveCeiling =
                band.hi && observed > *band.hi + margin;
            const bool outside =
                !std::isnan(observed) && (belowFloor || aboveCeiling);
            if (outside) {
                expertBandFired = true;
                d.expertBandMissFraction = belowFloor ? (*band.lo - observed) / *band.lo
                                                      : (observed - *band.hi) / *band.hi;
                // A one-sided rail (e.g. Allongé "reach ~X ml/s") names only
                // the bound it has.
                QString bandClause;
                if (band.lo && band.hi)
                    bandClause = QStringLiteral("outside the %1–%2 band")
                        .arg(*band.lo, 0, 'f', 1).arg(*band.hi, 0, 'f', 1);
                else if (band.lo)
                    bandClause = QStringLiteral("below the ~%1 %2")
                        .arg(*band.lo, 0, 'f', 1).arg(unit);
                else
                    bandClause = QStringLiteral("above the ~%1 %2")
                        .arg(*band.hi, 0, 'f', 1).arg(unit);
                QVariantMap line;
                line["text"] = QStringLiteral(
                    "This shot's %1 was %2 %3, %4 experts recommend for "
                    "this profile %5 — judge by taste")
                    .arg(axisLabel)
                    .arg(observed, 0, 'f', 1)
                    .arg(unit)
                    .arg(bandClause)
                    .arg(band.src);
                line["type"] = QStringLiteral("observation");
                line["kind"] = QStringLiteral("expert_band_deviation");
                lines.append(line);
            }
        }
    }

    // --- Verdict ---
    bool hasWarning = false, hasCaution = false;
    for (const auto& lineVar : lines) {
        QString type = lineVar.toMap()["type"].toString();
        if (type == "warning") hasWarning = true;
        if (type == "caution") hasCaution = true;
    }

    QVariantMap verdict;
    if (pourTruncated) {
        // Names the unreliable detectors, or a user seeing no Channeling chip
        // would assume there was no channeling.
        d.verdictCategory = QStringLiteral("puckTruncated");
        verdict["text"] = QStringLiteral("Verdict: Don't tune off this shot \u2014 "
            "peak pressure never built, so the other quality signals "
            "(channeling, grind direction) are unreliable. Check prep "
            "(dose, distribution, basket, grind) and pull another.");
    } else if (skipFirstFrame) {
        // A machine/profile issue: the fix is a power-cycle, not grind.
        d.verdictCategory = QStringLiteral("skipFirstFrame");
        verdict["text"] = QStringLiteral("Verdict: First profile step was skipped \u2014 "
            "power-cycle the machine to fix a firmware bug, "
            "or review the profile's first step settings.");
    } else if (grind.yieldOvershoot) {
        // Above chokedPuck: the more applicable diagnosis if both flag.
        d.verdictCategory = QStringLiteral("yieldOvershoot");
        verdict["text"] = QStringLiteral("Verdict: Pour gushed past target \u2014 grind way too coarse. Grind much finer.");
    } else if (grind.chokedPuck) {
        // Unambiguously too fine, not distribution. Below skipFirstFrame
        // because a frame skip can synthesise a choke (frame 1 holding high
        // pressure at low flow); fix the machine first.
        d.verdictCategory = QStringLiteral("chokedPuck");
        verdict["text"] = QStringLiteral("Verdict: Puck choked \u2014 grind way too fine. Coarsen significantly.");
    } else if (hasWarning) {
        // Channeling does not say which way grind is off (a real collapse
        // gushes), so only a grind signal that fired on its own adds one.
        const bool grindFine = grind.hasData
            && (grind.limiterPinned || grind.delta < -FLOW_DEVIATION_THRESHOLD);
        const bool grindCoarse = grind.hasData && grind.delta > FLOW_DEVIATION_THRESHOLD;
        if (grindFine) {
            d.verdictCategory = QStringLiteral("puckIntegrityGrindFine");
            verdict["text"] = QStringLiteral("Verdict: Puck integrity issue \u2014 improve distribution. Grind is running fine \u2014 try coarser.");
        } else if (grindCoarse) {
            d.verdictCategory = QStringLiteral("puckIntegrityGrindCoarse");
            verdict["text"] = QStringLiteral("Verdict: Puck integrity issue \u2014 improve distribution. Grind is running coarse \u2014 try finer.");
        } else {
            d.verdictCategory = QStringLiteral("puckIntegrity");
            verdict["text"] = QStringLiteral("Verdict: Puck integrity issue \u2014 improve distribution.");
        }
    } else if (hasCaution) {
        const bool grindFine = grind.hasData
            && (grind.limiterPinned || grind.delta < -FLOW_DEVIATION_THRESHOLD);
        const bool grindCoarse = grind.hasData && grind.delta > FLOW_DEVIATION_THRESHOLD;
        if (grindFine) {
            d.verdictCategory = QStringLiteral("minorIssuesGrindFine");
            verdict["text"] = QStringLiteral("Verdict: Grind appears too fine \u2014 try coarser.");
        } else if (grindCoarse) {
            d.verdictCategory = QStringLiteral("minorIssuesGrindCoarse");
            verdict["text"] = QStringLiteral("Verdict: Grind appears too coarse \u2014 try finer.");
        } else {
            d.verdictCategory = QStringLiteral("minorIssues");
            verdict["text"] = QStringLiteral("Verdict: Decent shot with minor issues to watch.");
        }
    } else if (expertBandFired) {
        // D13: the band line is an "observation", so it never reaches
        // hasWarning/hasCaution; this category surfaces the D12 tint. Below
        // every real fault, above clean. Never a grind verdict (D3/#1155).
        d.verdictCategory = QStringLiteral("expertBandDeviation");
        verdict["text"] = QStringLiteral("Verdict: Ran outside this "
            "profile's expert-recommended band — judge by taste.");
    } else if (d.grindCoverage == QStringLiteral("notAnalyzable")) {
        d.verdictCategory = QStringLiteral("cleanGrindNotAnalyzable");
        verdict["text"] = QStringLiteral("Verdict: Clean shot, but grind could not be evaluated for this profile shape.");
    } else {
        d.verdictCategory = QStringLiteral("clean");
        verdict["text"] = QStringLiteral("Verdict: Clean shot. Puck held well.");
    }
    verdict["type"] = QStringLiteral("verdict");
    lines.append(verdict);

    return result;
}

QVariantList ShotAnalysis::generateSummary(const QVector<QPointF>& pressure,
                                             const QVector<QPointF>& flow,
                                             const QVector<QPointF>& weight,
                                             const QVector<QPointF>& conductanceDerivative,
                                             const QList<HistoryPhaseMarker>& phases,
                                             const QString& beverageType,
                                             double duration,
                                             const QVector<QPointF>& pressureGoal,
                                             const QVector<QPointF>& flowGoal,
                                             const QStringList& analysisFlags,
                                             double firstFrameConfiguredSeconds,
                                             double targetWeightG,
                                             double finalWeightG,
                                             int expectedFrameCount,
                                             const std::optional<ExpertBand>& expertBand,
                                             bool profileKbResolved)
{
    return analyzeShot(pressure, flow, weight,
                       conductanceDerivative, phases, beverageType, duration,
                       pressureGoal, flowGoal, analysisFlags,
                       firstFrameConfiguredSeconds, targetWeightG, finalWeightG,
                       expectedFrameCount, expertBand, profileKbResolved)
        .lines;
}
