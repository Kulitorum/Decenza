# Automatic flow calibration

[MainController::computeAutoFlowCalibration](../../src/controllers/maincontroller.cpp)
estimates a profile’s multiplier after a qualifying shot. This corrects reported
machine flow. [Stop-at-weight learning](SAW_LEARNING.md) estimates how much
earlier to stop.

## Trace one shot

1. Confirm automatic calibration, a usable profile and real connected scale
   data. A derived flow scale or simulated scale cannot independently measure
   the pump. The transport alone does not determine eligibility.
2. Locate the steady window in the shot’s paired flow and weight data. Check
   sample coverage, disturbances and the flow ratio. Early cup flow can lag
   the pump. A stream striking the cup can distort scale readings.
3. [Classify the window](../../src/controllers/autoflowcalclassifier.cpp) from
   the actual phases it touches. A hybrid profile can contain both pressure
   and flow control. Check flow-target **undershoot** only where appropriate.
   A transition or a pressure-limited pour can invalidate an apparently steady
   window.
4. Use the multiplier latched at shot start. Skip a missing or invalid latch.
   Clamp the estimate to the applicable [machine and firmware limits](MACHINE_MODELS.md).
5. Follow the per-profile batch through the median, smoothing and deadband.
   [SettingsCalibration](../../src/core/settings_calibration.cpp) holds the
   accumulated measurements and effective multiplier. A usable shot need
   not cause an immediate settings change.

## Why reported flow matters

`autoFlowCalIdeal` corrects the poured multiplier by the ratio of scale mass
flow to reported volume flow converted with the density factor. Reported flow
already includes the multiplier. The frame target checks eligibility only.

For an idealized pump error `e` and current multiplier `C`, using the target
alone in a window that meets it produced `e/C`. Blending that estimate equally
with the old value gave `(C + e/C)/2`, which converges to `√e`. Restoring the
poured multiplier removes that feedback. Check the fixed point and invariance
cases in [tst_autoflowcal](../../tests/tst_autoflowcal.cpp).

The fixed point assumes comparable operating conditions. Pressure, window
placement and changing beans or grind can shift the measured ideal. Compare
similar pours before attributing a change to scale noise.

## Investigating a missing update

Filter [logs](LOGGING.md) by `[Calibration]`. INFO records outcomes, DEBUG
shows window selection. In [MCP calibration](../../src/mcp/mcptools_settings.cpp)
use `get_profile_flow` and inspect `shotsWithNoUsableMeasurement` and
`whyNotUsable` when available. Zero pending points may mean repeated rejection.
Check for a missing scale, persistent target undershoot or windows crossing
control modes before collecting more shots.

For manual calibration UI work see [the model](../../src/models/flowcalibrationmodel.cpp)
and [service tests](../../tests/tst_flowcalibrationservice.cpp).
