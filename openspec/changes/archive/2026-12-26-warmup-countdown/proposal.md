## Why

At a cold start the status says only "Heating", so the user can't tell whether there is time to grind or shower. Several of Decaid's skins count down to Ready, and it was the second recommendation of the `survey-decaid-skins` change. They estimate from the heating rate, which is far off early in a warm-up and depends on the machine's model and mains voltage. Decenza already times each warm-up, so it can count down from what this machine actually took.

## What Changes

- While the machine warms up after waking, the Machine Status widget counts down beside "Heating", for example "Heating 2:10".
- The countdown starts from the median time of this machine's past warm-ups that began at a similar temperature. Every finished warm-up updates it.
- There is no number when there is nothing to base one on: the first warm-up, the first wake from a new temperature range, connecting partway through a warm-up, after an interruption such as a tank refill, or once the countdown runs out before Ready.
- Warm-up timing moves out of the auto-wake settings and `MachineState` into one class. The history starts again, now with starting temperatures, so the average in `/api/power/status` is absent until the first warm-up after the update.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `layout-machine-status-widget`: the widget counts down a warm-up that this machine's past warm-ups can predict.

## Impact

- New `WarmupTimer` (`src/machine/`), which times warm-ups, keeps their history and counts down.
- `DE1Device` signals when the machine leaves a Sleep it had reported.
- `SettingsAutoWake` loses its warm-up functions, and `MachineState` loses its timing and passes phases and readings on instead.
- `MachineStatusItem`, and one new value in the web client's machine snapshot.
