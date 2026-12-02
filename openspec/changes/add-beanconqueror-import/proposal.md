# Proposal

> **On hold (2026-12-02).** Specified and costed, not scheduled. Two reasons. Decenza's own bean data (Bean Base, bag inventory, Visualizer) already serves new users well. And the workflow is clumsy: Beanconqueror has no account or API, so the user must export a backup on the phone and carry the file to Decenza. Revisit if users ask for it, or if Beanconqueror gains an API.

## Why

Many DE1 owners keep their coffee in Beanconqueror, and moving to Decenza means retyping every bag by hand. Beanconqueror has no server or API, but its backup export is a documented JSON file. Reading that file lets a new user bring their coffee over in one step. dye2, the Decaid logging plugin, shipped the same import in November 2026, which shows the format is stable enough to depend on.

## What Changes

- A **Beanconqueror import** on the Beans window. The user picks the backup ZIP or `Beanconqueror.json`. The app previews what it will add and what it will skip, and writes nothing until the user confirms.
- **Create-only.** The import adds coffees Decenza doesn't have and never changes a bag that already exists. A coffee already in Decenza (same coffee and roast date, or imported before) is skipped and listed as such. Running it again only adds what is new.
- Each Beanconqueror bean record becomes one `coffee_bags` row, since Beanconqueror also keeps one record per physical bag. The portions of a bag Beanconqueror froze, and two purchases of one roast, become one bag, as Decenza keeps one bag per roast. Finished beans arrive as finished bags.
- Origin and cupping details go into the existing manual-bag `beanBaseData` keys. Imported bags stay unlinked from Bean Base.
- An import never changes the active bag, never moves a recipe and never sends anything to Visualizer.
- Out of scope: Beanconqueror brews (no DE1 telemetry, so they would not be shots), mills and preparations (see design.md), Bean Base auto-linking, and updating bags already in Decenza.

## Capabilities

### New Capabilities
- `beanconqueror-import`: reading a Beanconqueror backup, mapping it to coffee bags, the preview, which records are skipped, and what the import must never do.

### Modified Capabilities
- `bag-inventory-view`: the Beans window gains an "Import from Beanconqueror" entry point beside the two Add actions.
- `coffee-bag-model`: an imported bag carries `beanconquerorIds`, a bag marker naming the Beanconqueror records it came from, so a re-run skips them.

## Impact

- **New C++**: a Beanconqueror reader and mapper (pure functions, so it can be unit tested), plus a create-only import operation on the bag storage worker. ZIP reading reuses `src/core/ziparchive` (QuaZip is already linked).
- **Shared UI path**: the Beans window entry point and an import page in shared QML, reached through `BagService` (`.rep`, facade and native source). The file reaches the host through the file-transfer path `ProfileImportPage` uses, as a new transfer kind, so the web client works too.
- **Storage**: no schema change. The id list is a bag marker in the existing `beanbase_markers` column.
- **Tests**: new cases in `tst_coffeebags` over a small committed fixture derived from a real export.
- **Docs**: a short section in the wiki manual (Beans), and translation keys for the new page.
- **Not affected**: existing bags, shots, recipes, equipment, Visualizer sync, MCP surface.
