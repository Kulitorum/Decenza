## Why

The flash instructions contradict the packet tests and hardware observations.
Following the obsolete address format can activate the pumps.

## What Changes

- Align the transfer, recovery and simulated flash scenarios with the updater.
- Retire the earlier design and direct maintainers to the tested packet builder.

## Capabilities

### Modified Capabilities

- `firmware-update` covers the DE1 transfer and its completion criteria.

## Impact

Documentation and comments only. Firmware images, channel selection and
device behavior stay unchanged.
