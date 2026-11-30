# Tasks

## 1. PR 1 — one read path (behaviour-neutral)

- [ ] 1.1 `bagjoin.h`: SELECT fragment + row mapping (reading shot columns for now); bean-identity SQL predicate; C++ bean label helper
- [ ] 1.2 Move display, MCP (`mcptools_shots.cpp`, `mcpresources.cpp`), export/serialize, `shotserver.cpp`, `historyservicesource.cpp`, `communitysettingsclient.cpp`, `de1apptclfields.cpp`, and both uploads onto `loadShotRecordStatic`/the list query
- [ ] 1.3 Visualizer bean repair reads the shot record instead of its own SELECT (`shothistorystorage.cpp:1750`)
- [ ] 1.4 Grouping and dial-in readers (`shothistorystorage_queries.cpp`, `dialing_blocks.cpp`, `shotsummarizer.cpp`, PORTAL, `loadRecipeGrindDefaultStatic`, `shotreviewcommit.h`, `unifiedbeansearchmodel.cpp` history tiers) use the identity predicate
- [ ] 1.5 QML shot surfaces use `BagName.js` instead of hand-built labels
- [ ] 1.6 Build (QML lint gate) and full suite green with no behaviour change

## 2. PR 2 — versioned bags, shots hold only `bag_id`

- [ ] 2.1 Migration: `coffee_bags.superseded_by`; `CoffeeBag::supersededBy`; `currentBagIdStatic`
- [ ] 2.2 Identity-edit entry point: resolve to newest version, classify (no shots or no shot-visible change → in place; otherwise version), copy inventory state (not the Visualizer link), move recipes, one transaction, return the id
- [ ] 2.3 Route every bag writer through it: bag editor, Bag Details form, card Freeze/Thaw, MCP `bag_update`, web, AI fill, `baglinkcontroller`; the Visualizer pull is handled by 2.10
- [ ] 2.4 Batch DYE write-through inside `SettingsDye`: setters fill one pending map flushed through the entry point per action (covers the bean editor, `recipecontextservicesource.cpp`, MCP `settings_set`); shot load activates `currentBagIdStatic(shot.bag_id)` and writes no bean field (`maincontroller.cpp:1336-1373`); `activeBagId` follows a version without recipe deactivation or brew reset
- [ ] 2.5 Shot save: stamp the opened date through the entry point, then save with the returned id; a typed bean with no active bag find-or-creates a bag
- [ ] 2.6 `superseded_by IS NULL` on inventory, finished list, pickers, idle widget, successor and relink queries; delete guard for a bag in a chain; the card's removal action counts shots across the chain (`coffeebagstorage.cpp:1395-1400`); the archive pull never restores a retired version
- [ ] 2.7 Find-or-create by normalised identity; use it in `importShotRecordStatic`, `visualizerimporter.cpp`, the Change Beans history pick and AI correction
- [ ] 2.8 Device transfer: retired rows import as new rows; two-pass `superseded_by` remap; current rows merge only on a full shot-visible match; older sources go through the migration grouping
- [ ] 2.9 Shot edits: `updateShotMetadataInTransaction` takes only `bagId` for the bean, ≤ 0 → NULL; review page and `ChangeBeansDialog` send `bagId`; MCP `shots_update` refuses bean text and storage dates
- [ ] 2.10 Visualizer: versions start with no `visualizer_bag_id`; find-or-create adopts a remote bag only on a full mapped-field match not linked elsewhere; a re-pointed shot's update PATCHes `coffee_bag_id`, a cleared one unlinks it (verify the API accepts a null `coffee_bag_id`); record per shot which Visualizer coffee bag its link was confirmed to; read a version's remote bag only when the bag list shows it changed (verify the list exposes that); a pull reaches only those shots, splitting a version when others share it
- [ ] 2.11 Migration: treat a missing bag row as NULL; group by (`bag_id`, normalised tuple); link own bag / retired version / found-or-created bag; `-1` → NULL; drop the FTS triggers and `shots_fts`, then the 2 indexes, then the 11 columns, then recreate FTS without bean text; one transaction
- [ ] 2.12 `bagjoin.h` reads from `coffee_bags`; remove `propagateBeanBaseStatic`; Bean Base unlink goes through the entry point and keeps flagging uploaded shots
- [ ] 2.13 Measure the migration and Shot History bean search on a realistic and a 4× database; record median and worst case at the call sites
- [ ] 2.14 Tests: each classification; retired-id edit; no version on shot load; opened-date ordering; delete guard; find-or-create; transfer with versions; migration branches (incl. legacy roast-date format); upload record equals shot page; `tst_mcptools_write`; `tests/data/shots/` fixtures
- [ ] 2.15 Bump `McpSurfaceVersion`
- [ ] 2.16 Shot edit page's Bean Base search re-points the shot (find-or-create a bag with that link) instead of writing `beanbase_json`
- [ ] 2.17 One shot-visible field table (columns and `beanbase_json` keys), read by the classifier, find-or-create, transfer merge and migration
- [ ] 2.18 A shot's and a retired version's photo resolve through the chain's current version
- [ ] 2.19 Carry-forward treats a version created by the shot's own save as the same bag, and any other version as a bag change (`shotreviewbaseline.h:31`)
- [ ] 2.20 Delete `findBagForShotStatic`'s name fallback; the transfer manifest counts only current bags

## 3. Docs and verification

- [ ] 3.1 Update `BEAN_BASE.md`, `VISUALIZER.md`, `DECENT_UPLOAD.md`, `DATA_MIGRATION.md`, `RECIPES.md`, `PROJECT_STRUCTURE.md` and `MCP_SERVER.md` (shot reads' `beanBase`, `shots_update`'s `beanBase` input, `MCP_SERVER.md:1383-1384`) where they describe shot bean snapshots
- [ ] 3.2 Manual: at most one sentence, only if users need telling that past shots keep a bag's old name
- [ ] 3.3 Each PR: Qt Creator build and full test suite
- [ ] 3.4 Manual check on a copy of a real database: rename and thaw a bag with shots; old and new shots, Shot History bag filter and search, and an upload to each destination show matching beans

## Workflow follow-up

- Audit each PR with `audit-code`; archive this change as PR 2's final commit
