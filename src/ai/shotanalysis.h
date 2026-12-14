#pragma once
// Name-keyed guard alongside #pragma once: clangd can parse this file twice
// when it resolves via two aliased paths (sibling git worktrees), flagging a
// spurious "redefinition of ExpertBand". The compiler was never affected.
#ifndef DECENZA_SHOTANALYSIS_H
#define DECENZA_SHOTANALYSIS_H

#include <algorithm>
#include <optional>
#include <QVector>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVariantList>

struct HistoryPhaseMarker;

// Expert-recommended operating band for the resolved profile (change:
// flag-off-expert-band-in-shot-summary). Owned here, the lower layer, so
// analyzeShot need not depend on ShotSummarizer; the cited table and resolver
// live in ShotSummarizer::expertBandForKbId. Resolved fresh on every
// analyzeShot call; nothing band-related is persisted on the shot.
//
// Absence is the outer std::optional (nullopt → strict no-op), never an
// in-band sentinel. `lo`/`hi` are each optional so a one-sided rail (a floor
// such as Allongé "reach ~4.5 ml/s", or a ceiling) needs no fabricated bound.
//
// Construct via the factories: they Q_ASSERT lo<hi, a positive bound and a
// non-empty src, in debug builds only. Aggregate init is still possible;
// accepted because the only construction sites are the constant kBands table
// and tests. If ExpertBand ever takes untrusted input, give it a private
// constructor or have the factories return std::optional.
//
// File scope because ShotAnalysis and ShotSummarizer (two headers) both use
// it; ShotAnalysis::ExpertBand is an alias.
struct ExpertBand {
    enum class Axis { PressurePeak, ExtractionFlow };
    Axis    axis;
    std::optional<double> lo;
    std::optional<double> hi;
    QString src;                 // verbatim provenance, e.g. "[SRC:profile-notes]"
    QString confidence;          // e.g. "high"

    static ExpertBand pressureBand(double lo, double hi,
                                   QString src, QString confidence) {
        Q_ASSERT(lo < hi && lo > 0.0 && !src.isEmpty());
        return ExpertBand{ Axis::PressurePeak, lo, hi,
                           std::move(src), std::move(confidence) };
    }
    static ExpertBand flowBand(double lo, double hi,
                               QString src, QString confidence) {
        Q_ASSERT(lo < hi && lo >= 0.0 && !src.isEmpty());
        return ExpertBand{ Axis::ExtractionFlow, lo, hi,
                           std::move(src), std::move(confidence) };
    }
    // One-sided floor: fires only when observed is below it.
    static ExpertBand flowFloor(double min,
                                QString src, QString confidence) {
        Q_ASSERT(min > 0.0 && !src.isEmpty());
        return ExpertBand{ Axis::ExtractionFlow, min, std::nullopt,
                           std::move(src), std::move(confidence) };
    }
};

// Shared shot quality analysis, used by ShotSummarizer (AI prompts),
// ShotHistoryStorage (save-time flags) and ShotAnalysisDialog.qml (via
// Q_INVOKABLE). Thresholds live here so tuning happens in one place.
class ShotAnalysis {
public:
    // --- Thresholds ---
    // Channeling detection via conductance derivative (dC/dt): catches puck
    // events invisible to flow or pressure alone, in any frame mode.
    static constexpr double CHANNELING_DC_ELEVATED = 3.0;         // |dC/dt| above this counts as elevated
    static constexpr double CHANNELING_DC_TRANSIENT_PEAK = 5.0;   // single-sample peak flagged as transient
    static constexpr int    CHANNELING_DC_SUSTAINED_COUNT = 10;   // >this many elevated samples = sustained
    static constexpr double CHANNELING_DC_POUR_SKIP_SEC = 2.0;    // skip first N seconds of pour (transition spike)
    static constexpr double CHANNELING_DC_POUR_SKIP_END_SEC = 1.5; // skip last N seconds of pour (natural tail acceleration)
    static constexpr double CHANNELING_MAX_AVG_FLOW = 3.0;        // mL/s — skip turbo/filter shots

    // Mode-aware detection window tuning. A sample counts toward channeling
    // detection only inside a window where the active control goal (pressure
    // goal for pressure-mode phases, flow goal for flow-mode phases) is
    // roughly stationary AND the actual value has converged onto it.
    static constexpr double WINDOW_STATIONARY_REL = 0.15;   // goal change ≤ 15% across ±WINDOW_HALF_SEC
    static constexpr double WINDOW_CONVERGED_REL  = 0.15;   // |actual - goal| / goal ≤ 15%
    static constexpr double WINDOW_HALF_SEC       = 0.75;   // stationarity half-width
    static constexpr double WINDOW_MIN_GOAL       = 0.1;    // treat goal below this (or sentinel values) as "no goal"
    static constexpr double WINDOW_GAP_MERGE_SEC  = 0.3;    // merge window fragments separated by ≤ this gap
    // Minimum pressure goal for a pressure-mode phase to enter channeling
    // windows. Excludes low-pressure soaks (e.g. Londinium/Adaptive 3-bar)
    // whose puck-wetting dC/dt mimics channeling; extraction pressure (6–9 bar)
    // is unaffected. Flow-mode phases bypass this gate.
    static constexpr double WINDOW_MIN_EXTRACTION_BAR = 4.5;

    // Puck-failure / truncated-pour detection (detectPourTruncated). Any real
    // espresso extraction exceeds ~3 bar at some point; a peak below this
    // floor means the puck never built resistance (massive channel, missing
    // puck, grind far too coarse). The other detectors cannot see it:
    // conductance saturates at its clamp so dC/dt is flat, and flow tracking
    // the preinfusion goal masks the grind signal.
    static constexpr double PRESSURE_FLOOR_BAR = 2.5;

    // --- Channeling detection ---

    enum class ChannelingSeverity {
        None,        // dC/dt stays below the transient threshold — clean puck
        Transient,   // a single spike > CHANNELING_DC_TRANSIENT_PEAK (self-healed channel)
        Sustained    // >CHANNELING_DC_SUSTAINED_COUNT samples above CHANNELING_DC_ELEVATED
    };

    struct DetectionWindow {
        double start = 0;
        double end = 0;
    };

    // Build inclusion windows for mode-aware channeling detection, walking the
    // active goal curve per phase (`isFlowMode` picks flow or pressure goal).
    // A time is included when:
    //   * The active goal is stationary (|goal(t±WINDOW_HALF_SEC) - goal(t)|
    //     / goal(t) ≤ WINDOW_STATIONARY_REL), AND
    //   * Actual is converged onto goal (|actual - goal| / goal ≤
    //     WINDOW_CONVERGED_REL), AND
    //   * Actual pressure is not rising rapidly in the next WINDOW_HALF_SEC,
    //     in either mode: the lever pressure rise and the rise-and-hold
    //     final leg both drop conductance like a channel. Falling is allowed.
    // Included times collapse into DetectionWindow spans; gaps ≤
    // WINDOW_GAP_MERGE_SEC are merged. With no phases, returns one whole-pour
    // window. Returns empty when nothing qualifies, which callers treat as
    // "cannot evaluate" (see detectChannelingFromDerivative).
    static QVector<DetectionWindow> buildChannelingWindows(
        const QVector<QPointF>& pressure,
        const QVector<QPointF>& flow,
        const QVector<QPointF>& pressureGoal,
        const QVector<QPointF>& flowGoal,
        const QList<HistoryPhaseMarker>& phases,
        double pourStart, double pourEnd);

    // Classify puck integrity from the Gaussian-smoothed dC/dt series produced
    // by ShotDataModel::computeConductanceDerivative() or
    // ShotHistoryStorage::computeDerivedCurves(). The first
    // CHANNELING_DC_POUR_SKIP_SEC of pour is skipped (pressure-ramp transition
    // spike).
    //
    // Only samples inside `windows` (from buildChannelingWindows()) count. An
    // empty vector returns None: an all-ramp shot has nothing reliable to
    // analyze. For unrestricted detection pass one whole-pour window.
    static ChannelingSeverity detectChannelingFromDerivative(
        const QVector<QPointF>& conductanceDerivative,
        double pourStart, double pourEnd,
        const QVector<DetectionWindow>& windows = {},
        double* outMaxSpikeTime = nullptr);

    // True for puckless beverages (filter, pourover, tea, steam, cleaning) and
    // turbo shots (avg pour flow > CHANNELING_MAX_AVG_FLOW).
    static bool shouldSkipChannelingCheck(const QString& beverageType,
                                           const QVector<QPointF>& flowData,
                                           double pourStart, double pourEnd);

    // --- Helpers ---

    // First sample at or after `time`, clamped to the last; data sorted by X.
    static double findValueAtTime(const QVector<QPointF>& data, double time);

    // Thresholds for flow-vs-goal grind detection
    static constexpr double FLOW_GOAL_MIN_AVG = 0.3;    // ml/s — ignore goal periods with very low target (preinfusion)
    static constexpr double FLOW_DEVIATION_THRESHOLD = 0.4;  // ml/s avg deviation to flag grind issue

    // Pressure-mode "choked puck" check inside the grind detector, run in
    // addition to flow-vs-goal on pressure-mode portions of the pour. Two arms
    // set chokedPuck:
    //   - Flow arm: mean pressurized flow < CHOKED_FLOW_MAX_MLPS (severe, e.g.
    //     80's Espresso shot 890: 1.1 g yield, ~0.3 ml/s mean). Needs
    //     flowSamples ≥ 5 AND pressurizedDuration ≥ CHOKED_DURATION_MIN_SEC,
    //     since mean flow means nothing unless pressure was sustained.
    //   - Yield arm: yield/target < CHOKED_YIELD_RATIO_MAX (moderate, e.g. shot
    //     745, Adaptive v2: 23 g of 36 g = 0.64, ~8.8 s pressurized). Needs only
    //     flowSamples ≥ 5; it does not read mean flow (#963, openspec change
    //     tighten-grind-yield-shortfall-arm).
    static constexpr double CHOKED_PRESSURE_MIN_BAR = 4.0;
    static constexpr double CHOKED_FLOW_MAX_MLPS = 0.5;
    static constexpr double CHOKED_DURATION_MIN_SEC = 15.0;
    // Adaptive v2 fast-pour profiles deliver 71-76% of target by design; 0.70
    // catches genuinely choked yields without flagging them (500-shot audit).
    static constexpr double CHOKED_YIELD_RATIO_MAX = 0.70;

    // Yield-overshoot ("gusher") arm, the inverse of the choked yield arm:
    // fires when yield/target exceeds this ratio (e.g. 18 g → 40 g target,
    // 56 g actual at grind 11). The other detectors are silent here: flow
    // tracks goal in flow-mode phases, a gusher never reaches
    // CHOKED_DURATION_MIN_SEC, it can briefly exceed detectPourTruncated's
    // 2.5 bar, and a puck with no resistance has nothing to channel through.
    // Hence no pressurized-window gate. Preconditions: targetWeightG > 0,
    // finalWeightG > 0, beverage not in the filter/pourover/tea/steam/cleaning
    // skip list.
    static constexpr double YIELD_OVERSHOOT_RATIO_MIN = 1.20;

    // Trim two boundary windows where flow diverges from goal even on good
    // shots, or the grind detector false-flags every lever-style preinfusion:
    //   - Leading window of the first flow-mode phase: pump ramp-up lag.
    //   - Trailing window of a flow-mode phase exiting via "pressure": once
    //     the pressure ceiling engages the controller limits pressure instead
    //     of tracking flow, so the undershoot is by design.
    static constexpr double GRIND_PUMP_RAMP_SKIP_SEC = 0.5;
    static constexpr double GRIND_LIMITER_TAIL_SKIP_SEC = 1.5;

    // Expert-band firing margin: the observed value must miss the cited band
    // by at least this much before the soft observation fires, biasing to
    // silence on a no-dialogue surface (D8). Units: bar / ml/s.
    static constexpr double EXPERT_BAND_PRESSURE_MARGIN_BAR = 0.3;
    static constexpr double EXPERT_BAND_FLOW_MARGIN_MLPS = 0.3;

    // Flow-goal stationarity gate for Arm 1 (#1128). A "dynamic bloom" frame
    // (`pump=flow, flow=0`, e.g. Extractamundo Dos!) ramps the flow command to
    // zero; it is isFlowMode, so actual flow decaying from preinfusion sits
    // well above the falling goal and reads as a confident "too coarse".
    //
    // Same values as the channeling window (WINDOW_HALF_SEC=0.75,
    // WINDOW_STATIONARY_REL=0.15) but a subset of its checks: goal
    // stationarity only, no convergence check, and max(goal,
    // FLOW_GOAL_MIN_AVG) as the denominator. It uses findValueAtTime
    // (clamping) rather than lookupOrNaN so short puck-failure gushers whose
    // half-window extends past the series start still count (trim-bypass test
    // in tst_shotanalysis). A flat target (Malabar 1.88 ml/s, lever
    // preinfusion) passes; a bloom decay (7.25 → 0 over a few seconds) fails.
    static constexpr double FLOW_GOAL_STATIONARY_HALF_SEC = 0.75;
    static constexpr double FLOW_GOAL_STATIONARY_REL = 0.15;

    // Limiter-pinned arm (#2321): in a flow step with a pressure limiter, flow
    // held under goal while pressure sits at the limit means the puck, not the
    // pump, set the flow. Fires when at least PIN_FRACTION of Arm 1's samples
    // are within PIN_MARGIN_BAR of the limit and SHORTFALL under goal.
    static constexpr double GRIND_LIMITER_PIN_MARGIN_BAR = 0.5;
    static constexpr double GRIND_LIMITER_PIN_SHORTFALL = 0.10;
    static constexpr double GRIND_LIMITER_PIN_FRACTION = 0.5;

    struct GrindCheck {
        // (avg actual flow) - (avg goal flow) on the flow-vs-goal path; positive
        // = coarse. Stays 0.0 when a yield arm fires without flow-vs-goal
        // data, so read chokedPuck and yieldOvershoot before delta.
        double delta = 0.0;
        // Qualifying samples averaged (flow-vs-goal path) or pressurized
        // samples observed (choked-puck path).
        qsizetype sampleCount = 0;
        bool hasData = false;        // true when any arm produced a result, including the choked-puck gates passing without a choke (the verified-clean path)
        bool skipped = false;        // true when suppressed by a flag or beverage type
        bool chokedPuck = false;     // pressure-mode choke: mean pressurized flow < CHOKED_FLOW_MAX_MLPS (severe) or yield/target < CHOKED_YIELD_RATIO_MAX (moderate)
        bool yieldOvershoot = false; // yield/target > YIELD_OVERSHOOT_RATIO_MIN (gusher). Can co-fire with chokedPuck only via its flow sub-arm, whose 15s × 4 bar gate a gusher cannot meet in practice.
        bool limiterPinned = false;  // flow held under goal at the step's pressure limiter (GRIND_LIMITER_PIN_*): too fine
        bool verifiedClean = false;  // the flow-arm gate passed (≥ 5 samples, ≥ 15s ≥ 4 bar), none of chokedPuck, yieldOvershoot or limiterPinned fired, and |delta| ≤ FLOW_DEVIATION_THRESHOLD. Distinguishes "verified clean" from "no data" for the summary's [good] line.

        // Arm 2 gate inputs, populated whenever Arm 2 walks the pressure-mode
        // samples, even when the gates fail, so consumers can see why the
        // badge did not fire. Gate semantics (split-arm gates, PR Kulitorum/Decenza#966):
        //   - flowSamples  : count of pressurized samples (pressure ≥ CHOKED_PRESSURE_MIN_BAR)
        //   - pressurizedDurationSec : integrated dt across those samples (gap-bounded)
        //   - meanPressurizedFlowMlPerSec : mean flow across those samples; 0 if flowSamples == 0
        //   - yieldRatio   : finalWeightG / targetWeightG; 0 when either is 0 (Arm 2 yield arm
        //                    is disabled in that case)
        //   - gatePassed   : flowSamples ≥ 5 AND pressurizedDurationSec ≥ CHOKED_DURATION_MIN_SEC,
        //                    the flow arm's gate. When false, the flow arm cannot fire and
        //                    verifiedClean stays false; the yield arm needs only flowSamples ≥ 5
        //                    and yield ratio < CHOKED_YIELD_RATIO_MAX. yieldOvershoot is outside
        //                    both gates.
        // gateRan == false means Arm 2 was bypassed (skipped beverage, empty flow or pressure,
        // or a degenerate pour window); gate fields keep their defaults.
        bool gateRan = false;
        bool gatePassed = false;
        qsizetype gateFlowSamples = 0;
        double gatePressurizedDurationSec = 0.0;
        double gateMeanPressurizedFlowMlPerSec = 0.0;
        double gateYieldRatio = 0.0;
    };

    // Grind direction check shared by the badge (detectGrindIssue) and the
    // summary (analyzeShot). Two paths feed GrindCheck:
    //   1. Arm 1: flow-vs-goal averaging over flow-mode windows; sets delta
    //      and hasData at ≥ 5 qualifying samples.
    //   2. Arm 2: the choked-puck check on pressure-mode portions of the pour
    //      (see CHOKED_*). Runs in addition to Arm 1 because shots like 80's
    //      Espresso have a healthy flow-mode preinfusion that pins delta near
    //      zero while the choke is in the pressure-mode tail. Consumers check
    //      chokedPuck before reading delta.
    //
    // "grind_check_skip" and the filter/pourover/tea/steam/cleaning beverages
    // set skipped=true. Without pressure the choke check cannot run. targetWeightG and
    // finalWeightG drive both yield arms, and 0 in either disables them
    // (imported shots without a target). finalWeightG may come from a BLE
    // scale or FlowScale's dose-compensated flow integration, so the arms work
    // headless; targetWeightG is the effective SAW target
    // (ShotRecord::targetWeight). The yield-overshoot arm fires even with no
    // pressure or flow data.
    //
    // profileKbResolved == false (ShotSummarizer::matchProfileKey found no KB
    // or editor-type context) skips Arm 1. Arm 2 still runs, since it reads
    // physics-level signals that do not depend on profile shape. `skipped`
    // stays false, so with no Arm 2 data either, coverage is "notAnalyzable",
    // not "skipped". See openspec change skip-grind-arm1-when-kb-unresolved.
    static GrindCheck analyzeFlowVsGoal(const QVector<QPointF>& flow,
                                         const QVector<QPointF>& flowGoal,
                                         const QList<HistoryPhaseMarker>& phases,
                                         double pourStart, double pourEnd,
                                         const QString& beverageType = {},
                                         const QStringList& analysisFlags = {},
                                         const QVector<QPointF>& pressure = {},
                                         double targetWeightG = 0.0,
                                         double finalWeightG = 0.0,
                                         bool profileKbResolved = true,
                                         const QVector<double>& framePressureLimitsBar = {});

    // Returns true if the grind direction check flags a meaningful deviation
    // (|delta| > FLOW_DEVIATION_THRESHOLD, or chokedPuck, yieldOvershoot or
    // limiterPinned fired).
    static bool detectGrindIssue(const QVector<QPointF>& flow,
                                  const QVector<QPointF>& flowGoal,
                                  const QList<HistoryPhaseMarker>& phases,
                                  double pourStart, double pourEnd,
                                  const QString& beverageType = {},
                                  const QStringList& analysisFlags = {},
                                  const QVector<QPointF>& pressure = {},
                                  double targetWeightG = 0.0,
                                  double finalWeightG = 0.0);

    // True when peak pressure inside the pour window stayed below
    // PRESSURE_FLOOR_BAR: a puck failure the channeling and grind detectors
    // cannot see (see PRESSURE_FLOOR_BAR). Skipped for filter/pourover/tea/
    // steam/cleaning, where low pressure is expected.
    static bool detectPourTruncated(const QVector<QPointF>& pressure,
                                     double pourStart, double pourEnd,
                                     const QString& beverageType = {});

    // Returns true if the shot appears to have skipped profile frame 0:
    //   - FW bug: frame 0 never observed before a non-zero frame. Always the
    //     de1app Tcl plugin's hard 2 s window; the configured duration is
    //     irrelevant because frame 0 never ran. Needs a power-cycle to fix.
    //   - Short first step: frame 0 ended early, judged by
    //     skipFirstFrameCutoffSec(). Configured-aware so frame[0].seconds == 2
    //     does not false-positive when BLE jitter lands the frame-1 marker
    //     just under 2 s.
    // expectedFrameCount < 2 suppresses detection (no second frame); frame
    // numbers at or above it are treated as malformed. False when phases is empty.
    static bool detectSkipFirstFrame(const QList<HistoryPhaseMarker>& phases,
                                     int expectedFrameCount = -1,
                                     double firstFrameConfiguredSeconds = -1.0);

    // The short-first-step cutoff. MainController's live "about to be badged"
    // warning must use the same number, or it predicts badges that do not fire.
    static constexpr double skipFirstFrameCutoffSec(double firstFrameConfiguredSeconds)
    {
        return firstFrameConfiguredSeconds > 0.0
            ? std::min(2.0, 0.5 * firstFrameConfiguredSeconds)
            : 2.0;
    }

    // Structured detector outputs behind the Shot Summary dialog, for
    // consumers that should not parse prose (MCP `shots_get_detail`,
    // regression tests). A superset of `lines`: clean signals (`flowTrend =
    // "stable"`, `grindDirection = "onTarget"`) are recorded even when no line
    // is emitted. analyzeShot fills both from the same intermediates, so they
    // cannot disagree.
    //
    // `*Checked == false` means the detector was suppressed (pour-truncated
    // cascade, beverage skip, analysisFlag, or too little data) and its other
    // fields are defaults, which is not the same as "checked, no signal".
    struct DetectorResults {
        // === Pour-truncated (puck failure) — runs first; dominates the cascade ===
        // Gated only by beverage type, so meaningful on every espresso shot.
        // peakPressureBar is set only when it fires (for the warning line).
        bool pourTruncated = false;
        double peakPressureBar = 0.0;

        // === Pour window (seconds) ===
        // The window analyzeShot gated every detector with, so consumers do not
        // re-derive it from phase markers (a re-derivation drifted: PR
        // Kulitorum/Decenza#944). pourStartSec is 0.0 with no
        // "preinfusion"/"pour" marker; pourEndSec is the shot duration with no
        // "end" marker. pourEndSec is 0.0 only on the insufficient-data return
        // (pressure.size() < 10).
        double pourStartSec = 0.0;
        double pourEndSec = 0.0;

        // === Channeling (dC/dt) ===
        bool channelingChecked = false;
        QString channelingSeverity;       // "" if !checked; else "none" | "transient" | "sustained"
        double channelingSpikeTimeSec = 0.0;  // 0 unless transient/sustained

        // === Flow trend during extraction ===
        // delta = (avg flow in last 30% of pour) − (avg in first 30%).
        bool flowTrendChecked = false;
        QString flowTrend;                // "" if !checked; "stable" | "rising" | "falling"
        double flowTrendDeltaMlPerSec = 0.0;

        // === Preinfusion drip ===
        // Observation only — fires when preinfusion weight > 0.5 g and
        // duration > 1 s. Not part of the warning/caution cascade.
        bool preinfusionObserved = false;
        double preinfusionDripWeightG = 0.0;
        double preinfusionDripDurationSec = 0.0;

        // === Grind direction (mirrors GrindCheck plus a derived label) ===
        bool grindChecked = false;
        bool grindHasData = false;
        bool grindChokedPuck = false;
        bool grindYieldOvershoot = false;
        bool grindLimiterPinned = false;
        bool grindVerifiedClean = false;
        double grindFlowDeltaMlPerSec = 0.0;
        qsizetype grindSampleCount = 0;
        // "" if !hasData. Otherwise one of:
        //   "yieldOvershoot" — gusher (precedes chokedPuck/delta in the cascade)
        //   "chokedPuck"     — pressurized but flow ~0
        //   "tooFine"        — flow averaged below goal beyond threshold
        //   "tooCoarse"      — flow averaged above goal beyond threshold
        //   "onTarget"       — within tolerance, OR Arm 2 verified a healthy
        //                      pour with no Arm 1 data (grindSampleCount can
        //                      then be 0).
        QString grindDirection;

        // Mirrors GrindCheck::gate*; see there.
        bool grindGateRan = false;
        bool grindGatePassed = false;
        qsizetype grindGateFlowSamples = 0;
        double grindGatePressurizedDurationSec = 0.0;
        double grindGateMeanPressurizedFlowMlPerSec = 0.0;
        double grindGateYieldRatio = 0.0;

        // Grind detector coverage:
        //   "verified"      — grindHasData: enough data for a result, healthy
        //                     or not. Coverage is data availability; read
        //                     grindVerifiedClean / grindDirection / verdict
        //                     for the diagnosis.
        //   "notAnalyzable" — neither arm produced data (e.g. pure flow-mode
        //                     two-frame profile, or pressurized < 15s)
        //   "skipped"       — non-espresso beverage or grind_check_skip flag
        //   ""              — pourTruncated cascade, OR degenerate pour window
        //                     (pourEnd <= pourStart)
        QString grindCoverage;

        // === Skip-first-frame ===
        bool skipFirstFrame = false;

        // === Verdict category (no prose) ===
        // Stable category for downstream agents; the dialog's verdict prose is
        // built from it and is not exposed. Possible values:
        //   "clean"                       — no warnings or cautions; grind verified or skipped
        //   "cleanGrindNotAnalyzable"     — no warnings or cautions, but the grind detector
        //                                   could not analyze this profile shape
        //   "insufficientData"            — pressure series < 10 samples; analyzeShot
        //                                   bailed without running detectors (every
        //                                   `checked` flag stays false)
        //   "puckTruncated"               — pour never pressurized
        //   "skipFirstFrame"              — frame 0 not executed
        //   "yieldOvershoot"              — gusher
        //   "chokedPuck"                  — puck choked off
        //   "puckIntegrityGrindFine"      — channeling/warning + grind too fine
        //   "puckIntegrityGrindCoarse"    — channeling/warning + grind too coarse
        //   "puckIntegrity"               — warning, no clear grind direction
        //   "minorIssuesGrindFine"        — caution-only + grind too fine
        //   "minorIssuesGrindCoarse"      — caution-only + grind too coarse
        //   "minorIssues"                 — caution-only, no clear grind direction
        //   "expertBandDeviation"         — only the expert-band observation fired
        QString verdictCategory;
        // How far outside the expert band the shot ran, as a fraction of the rail
        // it crossed, so bar and ml/s bands compare; 0 when the band line did not
        // fire. Read by the grind calibration's ranking (decenza::criticismRank),
        // never stored.
        double expertBandMissFraction = 0.0;
    };

    using ExpertBand = ::ExpertBand;

    struct AnalysisResult {
        QVariantList lines;
        DetectorResults detectors;
    };

    // profileKbResolved: whether ShotSummarizer::matchProfileKey produced an id
    // (exact alias, #1198 longest-boundary-prefix, or editor-type default);
    // false skips grind Arm 1 (see analyzeFlowVsGoal). Production callers pass
    // `!profileKbId.isEmpty()` from the shot's carrier struct (ShotRecord /
    // ShotSaveData / ShotSummary).
    static AnalysisResult analyzeShot(const QVector<QPointF>& pressure,
                                       const QVector<QPointF>& flow,
                                       const QVector<QPointF>& weight,
                                       const QVector<QPointF>& conductanceDerivative,
                                       const QList<HistoryPhaseMarker>& phases,
                                       const QString& beverageType,
                                       double duration,
                                       const QVector<QPointF>& pressureGoal = {},
                                       const QVector<QPointF>& flowGoal = {},
                                       const QStringList& analysisFlags = {},
                                       double firstFrameConfiguredSeconds = -1.0,
                                       double targetWeightG = 0.0,
                                       double finalWeightG = 0.0,
                                       int expectedFrameCount = -1,
                                       const std::optional<ExpertBand>& expertBand = std::nullopt,
                                       bool profileKbResolved = true,
                                       const QVector<double>& framePressureLimitsBar = {});

    // Equivalent to analyzeShot(...).lines.
    static QVariantList generateSummary(const QVector<QPointF>& pressure,
                                         const QVector<QPointF>& flow,
                                         const QVector<QPointF>& weight,
                                         const QVector<QPointF>& conductanceDerivative,
                                         const QList<HistoryPhaseMarker>& phases,
                                         const QString& beverageType,
                                         double duration,
                                         const QVector<QPointF>& pressureGoal = {},
                                         const QVector<QPointF>& flowGoal = {},
                                         const QStringList& analysisFlags = {},
                                         double firstFrameConfiguredSeconds = -1.0,
                                         double targetWeightG = 0.0,
                                         double finalWeightG = 0.0,
                                         int expectedFrameCount = -1,
                                         const std::optional<ExpertBand>& expertBand = std::nullopt,
                                         bool profileKbResolved = true);
};

#endif // DECENZA_SHOTANALYSIS_H
