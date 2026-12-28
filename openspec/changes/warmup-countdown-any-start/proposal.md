## Why

The warm-up countdown shows nothing when no recorded warm-up started within 10 °C of the current one. On the maintainer's DE1 the first half-warm wake after the update (54 °C) said only "Heating", although a cold start from 22 °C had been timed that morning.

## What Changes

- With no similar warm-up, the countdown uses the coldest recorded one: the time it still needed when it passed the current temperature. Each warm-up saves a reading every 10 °C for this, so one cold start is enough to count down any warmer one.
- A start more than 10 °C colder than every recorded one still shows no time. So does a wake with only warm-ups recorded before this change to go by, since those have no readings.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `layout-machine-status-widget`: a warm-up warmer than any recorded one also gets a countdown.

## Impact

- `WarmupTimer` (`src/machine/warmuptimer.cpp`), and the warm-up history it stores.
