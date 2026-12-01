# Proposal

## Why

Shots keep their own copy of the bean (roaster, coffee, roast date and level, Bean Base link and blob, freeze, defrost, opened and storage) next to a `bag_id` pointer, so one fact lives in two places, read from one or the other at about 200 sites. Shots without a bag have only the copy, and single-shot edits let the copy drift from its bag. The goal: a saved shot shows exactly what it was pulled with, nothing is copied, and every upload of a shot, to Visualizer and to Decent, carries the bean that shot shows (on visualizer.coffee a shot linked to a coffee bag then shows that bag's latest values, as Visualizer does).

An earlier draft versioned the bag row itself, like equipment packages. Recipes, the active bag, inventory, the history filter, carry-forward, AI flags, photos, the Visualizer link and transfer all point at a bag row, so each needed to learn about versions; two independent reviews found that cost outweighed the benefit. This change versions the values instead and leaves the bag stable.

Depends on `recipes-link-bag-only` (recipes hold only `bag_id`).

## What Changes

- **New `bean_values` rows hold a bag's shot-visible values.** Each row belongs to one bag; the bag names its current row. A row a shot uses is never edited: editing a bag edits its current row in place when no shot uses it, otherwise writes a new current row. The bag keeps its id and everything else (dose, yield, notes, weights, inventory, kind, photo, Visualizer sync).
- **Shots store only `bean_values_id`.** Their bag is the row's bag. `shots.bag_id` and the 11 shot bean columns are removed. **BREAKING** for the schema.
- Every shot with a bean belongs to a bag: a typed bean on save, imports and the migration find a bag of the same kind and identity or create a finished one.
- Correcting one shot's bean points it at a bag's current values; no bean text is edited on a shot.
- Loading a shot's settings writes nothing back to the bag. One action's bean edits land together.
- Uploads to Visualizer and Decent build from the one shot record; a bag edit re-sends no shot.
- **Visualizer: one bag per bag, updated as today.** Older shots on visualizer.coffee inherit the bag's latest values. Every uploaded shot is linked to the bag's one Visualizer bag, including a shot the upload filed elsewhere, and a shot moved to another bag follows it.
- One shared shot/bag read path replaces the per-site reads; fixes `bag_id = -1` being stored for a cleared bag.

## Capabilities

### New Capabilities

- `bean-values`: where shot-visible bean values live, the one edit rule, and how shots, imports, transfer and the migration reach them.

### Modified Capabilities

- `coffee-bag-model`: shot snapshot requirements and shot bean columns removed; unlink and active-bag wording.
- `bag-freeze-lifecycle`: the opened-date stamp lands before the shot records values; freeze snapshot removed.
- `bag-inventory-view`, `change-beans-dialog`, `canonical-bean-search`, `bean-base-search`, `bag-detail-editing`, `shot-review-carry-forward`, `shot-save-filter`, `dialing-context-payload`, `shot-metadata-capture`: snapshot wording becomes bean values; shot corrections re-point.
- `history-bag-filter`: filters through the shot's bean values; the no-schema-change requirement is removed.
- `mcp-server`: `shots_update` sets a shot's bean only by `bagId`.
- `shot-uploads`: uploads carry the shot's bean; bag edits send no shot.
- `visualizer-coffee-management`: one Visualizer bag per bag; uploaded and re-pointed shots are linked to it.
- `visualizer-edit-pull`: a pulled change is a bag edit.

Several main-spec Purposes still say "snapshot" (`bag-inventory-view`, `coffee-bag-model`, `change-beans-dialog`). A delta cannot change a Purpose and `openspec/specs` is never edited by hand, so they stay as they are; their effect (a saved shot never changes) still holds.

## Impact

- Schema: `bean_values` table; `coffee_bags.current_values_id`; `shots.bean_values_id`; drop `shots.bag_id`, 11 shot bean columns, `idx_shots_bean`, `idx_shots_beanbase_id`; move the bag's shot-visible columns into `bean_values`; rebuild `shots_fts` without bean text.
- `src/history/coffeebagstorage.*`, `shothistorystorage*.cpp`, `src/core/settings_dye.cpp`, `src/controllers/maincontroller.cpp` (shot load, save stamp), `src/network/visualizeruploader.cpp`, `visualizershotsync.cpp`, `src/ai/*`, `src/mcp/*`, `src/remote/*`, shot and bag QML.
- Docs: `BEAN_BASE.md`, `VISUALIZER.md`, `DECENT_UPLOAD.md`, `DATA_MIGRATION.md`, `MCP_SERVER.md`, `RECIPES.md`, `PROJECT_STRUCTURE.md`.
- Two PRs: a behaviour-neutral shared read path, then the schema and writers.
