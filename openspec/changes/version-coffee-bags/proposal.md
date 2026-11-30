# Proposal

## Why

Shots keep their own copy of the bean (roaster, coffee, roast date and level, Bean Base link and blob, freeze, defrost, opened and storage) next to a `bag_id` pointer, so the same fact lives in two places. Readers pick one or the other at about 200 sites, with hand-built labels and per-site equality rules. Shots without a bag (imports, no active bag) have only the copy, and single-shot edits let the copy drift from the bag it points at. Equipment already avoids this: shots point at a versioned package, and an edit that would change history creates a new version (`superseded_by`). This change gives bags that model, so a shot's bean is one pointer, and what Decenza, Visualizer and Decent show for a shot is the same bag.

Depends on `recipes-link-bag-only` (recipes already hold only `bag_id`).

## What Changes

- **Bags are versioned.** On a bag with shots, filling in a blank roaster, coffee, roast date, roast level or Bean Base link, and any change to descriptive details, edits in place. Changing one of those identity fields, or any change to freeze, defrost, opened or storage (filling one in included), creates a new version; the old row is retired with `superseded_by`. Recipes, the active bag and the Visualizer link move to the new version; shots stay. Dose, yield, notes, remaining weight and finished/in-stock never version.
- Two bags of one bean are never merged by an edit.
- An edit addressed to a retired version applies to the current one, and one user action creates at most one version.
- **Shots store only `bag_id` for their bean.** `bean_brand`, `bean_type`, `roast_date`, `roast_level`, `bean_notes`, `beanbase_id`, `beanbase_json`, `frozen_date`, `defrost_date`, `storage_hint` and `opened_date` are removed from `shots`. **BREAKING** for the schema and for anything reading those columns.
- **Every shot with a bean has a bag.** Saving with a typed bean and no active bag, and every import (shot files, de1app, Visualizer download), find a bag with the same roaster, coffee and roast date or create a finished one. Device transfer imports versions as their own rows.
- **Correcting one shot's bean re-points it to a bag.** The review page, Change Beans on a shot, MCP `shots_update` and the AI conversation correction stop writing bean text.
- **Uploads read the shot's bag.** Visualizer and Decent are built from the one shot record, with no upload copy; all versions of a bag share one Visualizer bag. An in-place bag edit re-sends that bag's uploaded shots.
- The migration links every existing shot to a bag showing what it recorded (its bag, a retired version of it, or a found or created finished bag).
- One shared bag join and one bean label and identity helper replace the per-site reads.
- Fixes clearing a shot's bag storing `bag_id = -1` instead of NULL.

## Capabilities

### New Capabilities

- `bag-versioning`: when a bag edit changes it in place or creates a version, what follows the version, and how shots, imports and the migration reach a bag.

### Modified Capabilities

- `coffee-bag-model`: removes the shot snapshot requirements and shot bean columns; the active bag follows its versions; the Bean Base unlink edits in place.
- `bag-freeze-lifecycle`: the shot links the bag version that carries its opened date; removes the freeze snapshot requirement.
- `bag-inventory-view`: editing and finishing bags under versioning.
- `change-beans-dialog`: shot contexts re-point the shot to a bag.
- `canonical-bean-search`: the borrowed-id check reads the shot's bag.
- `dialing-context-payload`: bean scoping reads the shot's bag.
- `history-bag-filter`: a bag filter covers all its versions.
- `recipe-activation`: a version becoming the active bag does not deactivate the recipe.
- `mcp-server`: `shots_update` sets a shot's bean only by `bagId`.
- `shot-metadata-capture`: an AI bean correction re-points the shot.
- `shot-uploads`: uploads carry the bean of the shot's bag; in-place bag edits re-send uploaded shots.
- `visualizer-coffee-management`: versions share one Visualizer bag.
- `visualizer-edit-pull`: a pulled change is a bag edit under versioning.

## Impact

- Schema: `coffee_bags.superseded_by`; drop 11 shot columns and `idx_shots_bean`/`idx_shots_beanbase_id`; rebuild `shots_fts` without bean text.
- Storage: `coffeebagstorage.*` (versioning entry point, find-or-create, delete guard, transfer import), `shothistorystorage*.cpp` (save, record read, metadata update, file import, bean repair read, migration, queries), `unifiedbeansearchmodel.cpp`, `shotreviewcommit.h`.
- Writers through DYE: `settings_dye.cpp` write-through, `maincontroller.cpp` shot load (`:1336-1373`) and opened-date stamp (`:5070-5104`), `recipecontextservicesource.cpp`.
- Readers: `src/ai/*`, `visualizeruploader.cpp`, `decentshotrecord.cpp`, `mcptools_shots.cpp`, `mcptools_write.cpp`, `mcpresources.cpp`, `historyservicesource.cpp`, `communitysettingsclient.cpp`, `de1apptclfields.cpp`, `shotserver.cpp`, `visualizerimporter.cpp`, shot QML pages, `ChangeBeansDialog.qml`, `PostShotReviewPage.qml`, `aimanager.cpp`.
- Docs: `BEAN_BASE.md`, `VISUALIZER.md`, `DECENT_UPLOAD.md`, `DATA_MIGRATION.md`, `RECIPES.md`, `PROJECT_STRUCTURE.md`.
- Ships as two PRs (tasks.md): a behaviour-neutral read path, then versioning together with the shot migration.
