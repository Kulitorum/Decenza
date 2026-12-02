# Proposal

> **On hold (2026-12-02).** Specified and costed, not scheduled. Two reasons. Decenza's own bean data (Bean Base, bag inventory, Visualizer) already serves new users well. And the workflow is clumsy: Beanconqueror has no account or API, so the user must export a backup on the phone and carry the file to Decenza. Revisit if users ask for it, or if Beanconqueror gains an API.

## Why

Many DE1 owners keep their coffee in Beanconqueror, and moving to Decenza means retyping every bag by hand. Beanconqueror has no server or API, but its backup export is a documented JSON file. Reading that file lets a new user bring their coffee over in one step. dye2, the Decaid logging plugin, shipped the same import in November 2026, which shows the format is stable enough to depend on.

## What Changes

- A **Beanconqueror import** on the Beans window. The user picks the backup ZIP or `Beanconqueror.json`. The app shows a preview of what would be created, filled in or skipped, and writes nothing until the user confirms.
- Each Beanconqueror bean record becomes one `coffee_bags` row. Beanconqueror models one record per physical bag, as Decenza does, so there is no bean/batch split to build. Two kinds of record merge into one bag: the portions of a bag Beanconqueror froze, and two purchases of one roast, since Decenza keeps one bag per roast. Finished beans arrive as finished bags.
- Origin and cupping details go into the existing manual-bag `beanBaseData` keys. Imported bags stay unlinked from Bean Base.
- **Re-running the import is safe.** Each bag remembers the Beanconqueror records it holds. On a re-run, those records only fill fields that are still empty; a purchase added in Beanconqueror since adds its weight and notes. A bag the user already typed in by hand is matched on the same bean and roast day, so it is not duplicated.
- An import never changes the active bag, never creates anything on Visualizer, and never moves a recipe to an imported bag.
- Out of scope: Beanconqueror brews (they carry no DE1 telemetry and would not be shots), mills and preparations (see design.md for the grinder question), and Bean Base auto-linking.

## Capabilities

### New Capabilities
- `beanconqueror-import`: reading a Beanconqueror backup, mapping it to coffee bags, the preview, conflict and re-run rules, and what the import must never do.

### Modified Capabilities
- `bag-inventory-view`: the Beans window gains an "Import from Beanconqueror" entry point beside the two Add actions.
- `coffee-bag-model`: a bag can carry `beanconquerorIds` as a bag marker (kept on the bag, never in a shot's values), the key that makes a re-run match its earlier import.

## Impact

- **New C++**: a Beanconqueror reader and mapper (pure functions, so it can be unit tested), plus an import operation run on the bag storage worker. ZIP reading reuses `src/core/ziparchive` (QuaZip is already linked).
- **Shared UI path**: the Beans window entry point and an import page in shared QML, reached through `BagService` (`.rep`, facade and native source). The file reaches the host through the same file-transfer path `ProfileImportPage` uses, so the web client works too.
- **Storage**: no schema change. The new key is a bag marker, stored in the existing `beanbase_markers` column.
- **Tests**: one new test file over a small committed fixture derived from a real export.
- **Docs**: a short section in the wiki manual (Beans), and translation keys for the new page.
- **Not affected**: shots, recipes, equipment, MCP surface (no new tool). Visualizer sync is unchanged: a value filled in on a bag already linked there syncs as any edit does.
