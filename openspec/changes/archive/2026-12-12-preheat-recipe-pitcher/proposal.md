## Why

Waiting until extraction starts leaves little time for the steam heater to warm before the first milk drink.

## What Changes

- Let the selected pitcher control heat immediately in recipe mode, including between drinks.
- Offer a per-recipe first-shot delay for users who leave a milk recipe selected.
- Select Heater off for a recipe without a usable pitcher in that mode.
- Preserve manual steam and the independent idle setting outside recipe mode.

## Capabilities

### Modified Capabilities

- `steam-heater-policy` follows the selected pitcher.
- `recipe-activation` selects the pitcher before extraction.

## Impact

Controller, heater policy, settings captions, recipe wizard, manual and tests. No storage migration.
