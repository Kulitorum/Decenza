## Why

Reopening Decenza during a warm-up loses the countdown even when earlier complete warm-ups cover the current group temperature.

## What Changes

- Estimate time to Ready from the first valid group temperature on a connection that starts during group heating.
- Keep partial sessions out of warm-up history. Preserve normal wake timing.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `layout-machine-status-widget`: Show a countdown when connecting partway through heating if a saved curve covers the current temperature.

## Impact

DE1 state reporting, MachineState and WarmupTimer. The app and browser already share the countdown. No protocol, storage format or machine command changes.
