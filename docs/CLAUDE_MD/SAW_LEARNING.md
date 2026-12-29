# Stop-at-weight learning

## Trace a stop

1. [Brew setup](RECIPES.md) resolves the target to grams. The [machine state](../../src/machine/machinestate.cpp)
   chooses whether the app or a machine with its own active scale owns the stop.
   Check `syncStopWeight` and `appStopWeight` together to avoid two controllers
   racing to stop one shot.
2. For an app stop, [WeightProcessor](../../src/machine/weightprocessor.cpp)
   uses the [prediction](../../src/machine/sawprediction.h) and the scale’s
   mass flow. Machine volume flow has different units. Check [frame exits](PROFILE_EDITORS.md#exit-conditions)
   separately if a step advanced unexpectedly.
3. [ShotTimingController](../../src/controllers/shottimingcontroller.cpp)
   handles stopping and settling. `recordMachineStop` infers a possible weight
   stop from target proximity and whether the app requested the stop. The
   machine does not report the reason.
4. Compare the weight at stop, clean settling measurements and final saved
   weight. Machine-timed stops and virtual scale readings never train the
   predictor, even when the shot settles normally.

## What the model learns

[SettingsCalibration](../../src/core/settings_calibration.cpp) owns both lookup
and updates. `sawLearnedLagFor` prefers eligible history for the profile,
scale and basket, then falls back through scale bootstrap and legacy/default
estimates. `sawModelSource` identifies the active tier.

- Use the profile, scale and basket associated with the extraction. A later
  equipment edit must not train another combination. Use `sawBasketKey` for
  normalization. Different transports for the same scale can have different
  latency.
- `addSawLearningPoint` validates the observed drip and flow. Negative drip
  carries rejection information. Clamping it to zero changes the training data.
- Batching smooths shot-to-shot variation. A median resists one outlier.
  Dispersion checks reject inconsistent groups that a median alone can hide.
  A new combination can use experience from the same scale before it graduates.
- Keep old two-part keys distinct from active basket-aware histories. Check
  reset, bootstrap and import behavior in [settings tests](../../tests/tst_saw_settings.cpp).

## Settling and final weight

Use [the settling helpers](../../src/controllers/settlingconstants.h) for
thresholds and fallback selection. Distinguish instantaneous stillness from
a clean rolling average. A flow surge can signal disturbance for any drink.
The added-amount check is specific to the espresso group.

Cup removal or disturbance can end settling early. Prefer the last clean average.
Without one, `abandonedSettleWeight` accounts for a falling reading versus
a disturbance. Skip learning on these abandoned settles. A manual hot-water
start must end settling before its tare can affect espresso weight. Sequenced
water waits for settling.

## Diagnosis

Inspect `[SAW]` in [logs](LOGGING.md) and the shot’s saved debug data. Compare
model source, lag, bucket, stop origin and settle reason. A later diagnostic
weight rise alone does not change the recorded shot.

Use [prediction tests](../../tests/tst_sawprediction.cpp), [stop tests](../../tests/tst_saw.cpp)
and [settling tests](../../tests/tst_settling.cpp). [Offline replay](TESTING.md#shot-replay)
has different sampling from the live worker.
