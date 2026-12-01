# Tasks

## 1. PR 1 — one read path (behaviour-neutral)

- [x] 1.1 `bagjoin.h` (fragment + row mapping), bean-identity predicate, C++ bean label helper
- [x] 1.2 Shot record, list query, display, MCP (`mcptools_shots.cpp`, `mcpresources.cpp`), export, `shotserver.cpp`, `historyservicesource.cpp`, `communitysettingsclient.cpp`, `de1apptclfields.cpp`, both uploads and bean repair read through it
- [x] 1.3 Grouping and dial-in readers (`shothistorystorage_queries.cpp`, `dialing_blocks.cpp`, `shotsummarizer.cpp`, PORTAL, `loadRecipeGrindDefaultStatic`, `shotreviewcommit.h`, `unifiedbeansearchmodel.cpp`) use the predicate; Change Beans history suggestions (`requestDistinctBeanBrandsForRequest`, `requestDistinctBeanTypesForBrandForRequest`, `shothistorystorage_queries.cpp:1441-1474`, called from `recipecontextservicesource.cpp:1051-1062`) and any `getDistinctBean*` siblings read through the join
- [x] 1.4 QML shot surfaces use `BagName.js`
- [x] 1.5 Build (QML lint gate) and full suite green

  Shipped in Kulitorum/Decenza#2292. The one identity rule is trim + ASCII case (the maintainer's choice), so PORTAL no longer matches non-ASCII case; the label is "Roaster Coffee". `communitysettingsclient.cpp` and `de1apptclfields.cpp` read no shot bean and are unchanged. The Visualizer pull's read of the shot bean columns (`applyVisualizerPullStatic`) moves with 2.10.

## 2. PR 2 — bean values

- [x] 2.1 Migration per design.md, one transaction: markers extracted from bag and shot blobs before rows are compared; FTS triggers and table dropped first, then recreated without bean text and rebuilt
- [x] 2.2 `bean_values` descriptor; bag loaders join; `bags_current` view for raw readers; bag markers (`linkChecked`/`linkDead`/`aiPageSearched`) move to a bag column; `shots.bag_id` readers (`coffeebagstorage.cpp:1234,1400`, `visualizeruploader.cpp:1569`) move to the join; bag delete removes its rows; index `shots.bean_values_id`; shared test helper for bag tables; also `coffeebagstorage.cpp:1624,1683`, `shothistorystorage_queries.cpp:348,571,985`, `shothistorystorage.cpp:2223,2245`, `unifiedbeansearchmodel.cpp:248`, `mcptools_write.cpp:325`; markers read and written at `ChangeBeansDialog.qml:483,625-627`, `baglinkcontroller.cpp:90-92,218-229`, `RecipeSearch.js:64`

  Markers live in `coffee_bags.beanbase_markers`; storage splits them out on write and merges them into `beanBaseData` on read, so the QML and controller readers listed here needed no change.
- [x] 2.3 Edit rule in `CoffeeBagStorage` (in place unless a shot uses the row); every bag writer goes through it
- [x] 2.4 `SettingsDye` pending map with one queued flush per event-loop turn
- [x] 2.5 Shot load activates the bag (its current values become the DYE bean) and writes no bean value; a bean-less shot clears the active bag and bean
- [x] 2.6 Shot save: stamp, then insert the shot reading `current_values_id` inside the INSERT's write transaction; typed bean with no bag find-or-creates
- [x] 2.7 "Finding a bag for a bean" via #2283's `sameBean` + roast date, then the full tuple; shot's own bag first, #2283's order; used by imports, `visualizerimporter.cpp`, AI correction, Bean Base re-link and the Change Beans history pick (after its details form); kind from the profile for bag-less shots
- [x] 2.8 Shot edits take only `bagId` for the bean (≤ 0 → none); review page and `ChangeBeansDialog` send it; MCP `shots_update` refuses bean fields, `beanBase` and storage dates; `bean_search` stops pointing at `beanBase` (`mcptools_beansearch.cpp:75,209`)
- [x] 2.9 Device transfer: import `bean_values`; merge bags on kind + `sameBean` + roast date, importing differing values as rows of the merged bag; a pre-bean-values source builds its rows from its legacy columns with the migration's grouping
- [x] 2.10 Visualizer: push and pull unchanged except that bag values come from the current row and pulls go through the edit rule; read-back re-links a shot the parser filed under a different Visualizer bag to the bag's own one and keeps the bag's link (a bag with none, or whose Visualizer bag returns 404, links only to a Visualizer bag matching its current roaster, name and roast date: the upload's when it matches, else one found via `GET /api/coffee_bags?roaster_id=` (after linking, the bag's current values are pushed to a found bag that differs in roast level or details) or created via `POST /api/coffee_bags`, with the shot re-linked there and the other Visualizer bag untouched: no enrichment of it either, enrichment targets the bag's own Visualizer bag; the match ignores case and spacing as Visualizer's does, the find pages through the paginated list, and create resolves the roaster first through the existing roaster lookup; this is new client code, nothing creates a Visualizer bag today); a re-pointed shot PATCHes `coffee_bag_id` to its new bag's Visualizer bag, or, when there is none, its bean is cleared or the link returns the "Coffee bag must belong to the shot's owner" 422, `coffee_bag_id: null`, whatever the CM state (an account without CM drops the key, `shot.rb:56`), with its bean fields and `canonical_coffee_bag_id` always present (the row's id when it names this coffee, else null); remove `propagateBeanBaseStatic` (unlink keeps flagging uploaded shots)
- [x] 2.11 History bag filter, `bag:` keyword and ordinary free-text search (including the `bag: ethiopia` fallback) match bean text through the join, since `shots_fts` no longer holds it
- [x] 2.12 Compare per-column `DROP COLUMN` against one `shots` rebuild; measure the migration and Shot History bean search on a realistic and a 4× database; record median and worst case at the call sites

  Real databases (copies): 6,111 shots 53→56 in 1.18 s median, 1,339 shots 55→56 in 0.35 s, a 4× copy in 3.43 s; no shot's bean changed, was lost or moved bag. Per-column `DROP COLUMN` kept over a rebuild: 0.5–2 s once at upgrade, and the rebuild cascades `shot_samples` unless `foreign_keys` is off. Bean search stays a per-word join: 39 ms worst at 24k shots, off the main thread. Numbers are at the call sites.
- [x] 2.13 Tests: imported bean notes survive the migration; edit rule (used/unused row), one action one row, shot load writes nothing, stamp order, find-or-create, migration branches (incl. legacy roast-date format, missing bag), transfer, upload record equals shot page, MCP refusals

  "Upload record equals shot page" holds by construction (both uploaders build from `loadShotRecordStatic`, the shot page's loader); there is no dedicated test.
- [x] 2.14 MCP: the `bag` tool's create and update accept `beanBase` and storage dates (create today forces `inInventory` true and refuses `defrostDate`/`openedDate`, `mcptools_write.cpp:2108-2113,2122`), create accepts `inInventory: false`; `bean_search` points at it; bump `McpSurfaceVersion`

## 3. Docs and verification

- [x] 3.1 `BEAN_BASE.md`, `VISUALIZER.md`, `DECENT_UPLOAD.md`, `DATA_MIGRATION.md`, `MCP_SERVER.md` (`:1383-1384`), `RECIPES.md`, `PROJECT_STRUCTURE.md`
- [x] 3.2 Manual: at most one sentence, only if users need telling that past shots keep a bag's old name

  None added: a past shot showing its bag's old name explains itself, and the manual covers only features users must be told exist.
- [x] 3.3 Each PR: Qt Creator build and full test suite
- [ ] 3.4 Manual check on a copy of a real database: rename and thaw a bag with shots; old and new shots, history filter, search and both uploads show matching beans

  Done 2026-12-01 in the live app, on the 1,339-shot database and on a migrated copy of the 6,111-shot one: rename, freeze and thaw a bag with shots (new row, then in place), old shots keep their bean, a new shot records the bag's, history search and `bag:` filter match, a frozen-before-roast edit is refused. Carry-forward after a bag switch was blocked; fixed in 78b3ba6fe and rechecked. **Held:** both uploads, which are tested only on the production tablet; they ride the next beta.

## Workflow follow-up

- Audit each PR with `audit-code`; archive this change as PR 2's final commit
