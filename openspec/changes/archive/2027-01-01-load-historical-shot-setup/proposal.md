# Load the shot you chose

## Why

History can load a newer profile with the same name as the one used for a shot. Auto-Favorites always loads the newest shot, even when Decenza has already identified a better one to reproduce.

## What Changes

- History Load uses the selected shot’s saved profile and existing brew settings in one tap. Preserve the installed profile and use it as a fallback when the saved copy is unavailable or unusable.
- Auto-Favorites selects within each existing group using the same rule as Genius Grind and Best Prior Shot. Show **Load best** for a qualifying selection and **Load latest** when none qualifies.
- Show the selected shot’s setup and Info graph. Keep the group’s counts, averages, filters and recency ordering.
- Apply the same behavior in the app and browser. Keep ordinary profile and recipe loading unchanged.

## Capabilities

### New Capabilities

- `auto-favorites` — choose and present a representative shot for each group and load its historical setup.

### Modified Capabilities

- `brew-overrides` — establish the historical profile as the basis for existing shot parameter restoration.

## Impact

ProfileManager, MainController, shot history queries, the shared history service and Auto-Favorites UI. Reuse stored profile JSON and the existing ShotMerit policy. No database migration, new dependency or AI call. Covers the historical profile and Load best ideas in the Decaid skin survey.
