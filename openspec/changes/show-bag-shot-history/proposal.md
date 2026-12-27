## Why

People rotate bags, sometimes of the same coffee. They need to see the shots from a particular bag and decide whether a new bag replaces one already open. A recipe still points at its original bag while that bag remains in inventory.

## What Changes

- Offer to finish one matching open bag after saving a new coffee bag. Keep all by default.
- Open exact-bag History from each bag card and browse the same bag from post-shot review.
- Keep the active recipe's temperature when finishing its bag moves it to the next one.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `bag-inventory-view` adds the optional finish choice and History action.
- `shot-page` supplies a bag list after brewing.
- `recipe-activation` keeps the active recipe's temperature when its bag or profile is switched under it.

## Impact

Shared Qt Quick pages on device and in the browser, bag service creation response, existing History and recipe lifecycle actions. No schema changes.
