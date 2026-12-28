## Why

People rotate bags, sometimes of the same coffee. They need to see the shots from a particular bag and decide whether a new bag replaces one already open. A recipe still points at its original bag while that bag remains in inventory.

## What Changes

- Offer to finish one matching open bag after saving a new coffee bag. Keep all by default.
- Open exact-bag History from each bag card and browse the same bag from post-shot review.
- Keep the active recipe's temperature and yield when its bag is finished or its profile is reloaded or edited, and send a changed temperature to the machine.
- Ignore a yield or temperature left in a recipe that no longer names a profile (hot water only).
- Hold a running shot's stop weight and volume through a profile edit, and save the shot with the profile it ran.
- Arm the recipe's, bag's or profile's temperature and yield from one place on every bag, recipe and profile change.
- Make the app, not the Brew Settings dialog, save to the recipe, bag or profile, so the dialog no longer reports its own save as a change made elsewhere.
- Highlight a temperature or yield that differs from the recipe or bag even when it equals the profile's own, and leave both alone through a cleaning run.
- Stop a recipe activation, shot replay or MQTT selection whose profile cannot be loaded, instead of carrying on with another one.
- Make a D-Flow or A-Flow edit change only what the plugin changes, set the brew temperature as it does, and keep a dialed temperature through an edit that changes no step's temperature.
- Never write a profile's file when loading it, and keep a stored brew temperature as it is.
- Report ignored fields, read-only profiles and whether an upload was sent correctly to MCP clients.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `bag-inventory-view` adds the optional finish choice and History action.
- `shot-page` supplies a bag list after brewing.
- `recipe-activation` keeps the active recipe's temperature and yield when its bag or profile changes under it, and a running shot's stop targets and profile through a profile edit.
- `profile-editor-parity` adds the plugins' rules for the brew temperature and for the fields an edit keeps, and keeps a stored brew temperature.
- `recipe-block-retirement` leaves a stored block in the file until the user saves.
- `brew-overrides` sets one temperature range and one reset for loaded, new and tried profiles.
- `mcp-server` lets the AI tools use the same range and rules.
- `auto-flow-calibration` sends a profile's flow calibration with the profile.

## Impact

Shared Qt Quick pages on device and in the browser, bag service creation response, existing History and recipe lifecycle actions. No schema changes.
