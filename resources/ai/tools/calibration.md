# calibration

The flow calibration multiplier scales the machine's flow reading. Above 1.0 means the machine was
under-reporting flow.

## Which value is in effect

| `autoFlowCalibration` | The profile has a stored value | In effect |
|---|---|---|
| on | yes | the profile's |
| on | no | the global multiplier |
| **off** | yes | **the global multiplier; the stored value is ignored** |
| off | no | the global multiplier |

`get_profile_flow` gives `multiplierInEffect`, and `storedIsInEffect` beside a stored value. Automatic
calibration commits a new value only after `shotsPerUpdate` shots, which is why a stored multiplier can
sit unchanged for a while; `shotsTowardNextUpdate` counts them.

## Freezing a number

`set_profile_flow` writes the value automatic calibration learns, so later shots keep adjusting it. To
freeze a number, use `action=set` to turn `autoFlowCalibration` off and make that number the global
multiplier.

## Profiles that no longer exist

`list_profile_flow` marks a stored value whose profile is gone with `profileExists: false`. Nothing
reads it, and `clear_profile_flow` removes it.
