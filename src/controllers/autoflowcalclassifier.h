#pragma once

#include <QList>
#include "../profile/profileframe.h"

/**
 * Decoupled from `PhaseMarker` (shotdatamodel.h pulls in Qt Graphs / Quick)
 * so the classifier can be unit-tested without the ShotDataModel stack.
 */
struct FrameTransition {
    double time = 0.0;     // Shot-relative seconds. Must share the timebase
                           // used for windowStart / windowEnd.
    int frameNumber = -1;  // -1 means "before extraction / no frame yet".
};

/**
 * Result of classifying the pump-control mode active during an auto-flow-cal
 * steady window. The caller branches on `mixedMode` / `fallbackToProfileScan`
 * first; only when both are false should `isFlowProfile` and `targetFlow` be
 * used.
 */
struct AutoFlowCalClassification {
    /// Window touches flow- and pressure-controlled frames; skip it.
    bool mixedMode = false;

    /// No usable marker data; fall back to the profile-level scan.
    bool fallbackToProfileScan = false;

    /// True when every frame touched by the window is flow-controlled.
    bool isFlowProfile = false;

    /// mL/s, of the flow frame closest to the mean machine flow.
    double targetFlow = 0.0;

    /// For logging only.
    int firstFrameInWindow = -1;
    int lastFrameInWindow = -1;
};

/// Near-zero flow-target frames are really pressure-controlled.
constexpr double kAutoFlowCalMinFlowTarget = 0.1;

/// Relative undershoot for `autoFlowCalWindowTargetCheck()`.
constexpr double kAutoFlowCalDeviationThreshold = 0.10;

/// EMA weight applied to a completed batch's median when updating the stored
/// multiplier: `C := (1 - alpha) * C + alpha * median`.
///
/// It is not a speed knob. At 0.5 the pre-v6 target-anchored ideal made this
/// update Babylonian square-root iteration, which is why flow-profile machines
/// settled on the square root of their pump-model error; undamped, the same
/// update does not converge at all. See docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md,
/// "Why the pre-v6 formula converged on sqrt(e)".
constexpr double kAutoFlowCalBatchEmaAlpha = 0.5;

/// Density of water at ~93 C (g/mL), the constant that converts the pump model's
/// volumetric estimate into the mass a scale reports.
constexpr double kAutoFlowCalWaterDensity93C = 0.963;

/// Pump control is flow AND the target is above kAutoFlowCalMinFlowTarget.
bool isActiveFlowFrame(const ProfileFrame& frame);

/**
 * Only frames passing `isActiveFlowFrame()` qualify. Ties resolve to the
 * qualifying index that comes FIRST in `indices`, so the caller sets the
 * tie-break by how it orders them. Returns `0.0` if none qualifies.
 */
double pickClosestFlowTarget(
    const QList<ProfileFrame>& steps,
    const QList<int>& indices,
    double meanMachineFlow);

/**
 * A hybrid profile (e.g. ASL9-3) has pressure-controlled decline frames and a
 * flow-controlled tail. A profile-level scan calls it "flow", but the steady
 * window almost always lands in the pressure declines. Classifying by the
 * frames the window touched routes it to the pressure branch.
 *
 * `transitions` must be ordered by `time` ascending; window bounds are
 * shot-relative seconds, `meanMachineFlow` is mL/s.
 */
AutoFlowCalClassification classifyAutoFlowCalWindow(
    const QList<ProfileFrame>& steps,
    const QList<FrameTransition>& transitions,
    double windowStart,
    double windowEnd,
    double meanMachineFlow);

struct AutoFlowCalTargetCheck {
    /// True only when the window UNDERSHOT target by more than the caller's
    /// threshold. Never true for an overshoot, regardless of magnitude.
    bool missedTarget = false;
    /// Relative deviation |measured - target| / target. Always >= 0.
    double deviation = 0.0;
};

/**
 * A flow-controlled frame can carry a pressure ceiling (e.g. D-Flow,
 * D-Flow/Q). When holding the target flow would exceed it, the DE1 caps
 * pressure and flow falls below target (Kulitorum/Decenza#1823). The pump-model
 * error varies with flow RATE, so a caller should SKIP a window where
 * `missedTarget` is true: it measured the pump model at a rate the profile
 * does not pour at, and one per-profile multiplier cannot describe two
 * operating points. Measured on one DE1 at a fixed multiplier, the ratio of
 * scale weight flow to reported machine flow runs 0.76 at 1.9 mL/s and 1.13
 * at 0.72 mL/s — so a capped window and a target-met window on the same
 * profile disagree by up to 48%.
 *
 * The achieved-flow (pressure-branch) formula does not fix a capped window, it
 * flips the disagreement's sign: the #1872 reporter's capped window gave 0.902
 * via the flow branch and 1.351 via the achieved-flow branch, so his multiplier
 * oscillated with how many shots capped. See
 * `openspec/changes/archive/2026-08-28-skip-off-target-flow-cal-windows/`.
 *
 * Deliberately ONE-SIDED: a pressure ceiling can hold flow BELOW its setpoint
 * but never push it above, so an overshoot window is still genuinely
 * flow-controlled at an operating point the profile really reaches.
 *
 * Flows are mL/s. Returns `{false, 0.0}` for a non-positive `targetFlow`.
 */
AutoFlowCalTargetCheck autoFlowCalWindowTargetCheck(
    double meanMachineFlow,
    double targetFlow,
    double thresholdFraction);

/**
 * The auto-flow-cal ideal for one steady window, for BOTH control modes.
 *
 *     ideal = currentFactor * weightFlow / (machineFlow * density)
 *
 * `machineFlow` is the DE1's REPORTED flow, which already carries
 * `currentFactor`. Dividing it back out recovers the model's own estimate, so
 * the result is the model's ERROR: water actually delivered over water the
 * model says was delivered. That is the value the stored multiplier is supposed
 * to equal. Note the DE1 has no flow meter — Decent removed it in favour of an
 * open-loop physics model over pump strokes — so this corrects a model, not a
 * sensor. Two properties follow, and both are asserted in
 * `tests/tst_autoflowcal.cpp`:
 *
 *  - It is a FIXED POINT: feeding it a machine already calibrated correctly
 *    returns the same multiplier, so a converged machine stops moving.
 *  - It is INVARIANT under `currentFactor` on a machine that servos its
 *    calibrated flow (raising the multiplier lowers delivered water, so
 *    `machineFlow` holds and `weightFlow` falls in proportion). Measured
 *    across three unrelated machines the stored multiplier moved 15-38% while
 *    this expression moved 4-15%.
 *
 * Read docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md, "Why the pre-v6 formula
 * converged on sqrt(e)", before changing this: the target-anchored form
 * `weightFlow / (targetFlow * density)` came from a plausible argument that the
 * measurements do not support.
 *
 * No clamping, no guards: callers apply the window ratio guards and
 * `kCalibrationMin`/`kCalibrationMax` bounds themselves. Returns a non-finite
 * value if `machineFlow` or `density` is zero; the caller checks.
 */
double autoFlowCalIdeal(
    double currentFactor,
    double weightFlow,
    double machineFlow,
    double density);
