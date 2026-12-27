## Why

People rotate bags, sometimes of the same coffee. They need to see the shots from a particular bag and decide whether a new bag replaces one already open. A recipe still points at its original bag while that bag remains in inventory.

## What Changes

- Offer to finish one matching open bag after saving a new coffee bag. Keep all by default.
- Open exact-bag History from each bag card and browse the same bag from post-shot review.
- Keep the active recipe's temperature and yield when its bag is finished or its profile is reloaded or edited, and send a changed temperature to the machine.
- Ignore a yield or temperature left in a recipe that no longer names a profile (hot water only).
- Hold a running shot's stop weight and volume through a profile edit.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `bag-inventory-view` adds the optional finish choice and History action.
- `shot-page` supplies a bag list after brewing.
- `recipe-activation` keeps the active recipe's temperature and yield when its bag or profile changes under it, and a running shot's stop targets through a profile edit.

## Impact

Shared Qt Quick pages on device and in the browser, bag service creation response, existing History and recipe lifecycle actions. No schema changes.
