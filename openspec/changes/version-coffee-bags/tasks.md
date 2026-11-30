# Tasks

## 1. PR 1 — one read path (behaviour-neutral)

- [ ] 1.1 `bagjoin.h` (fragment + row mapping), bean-identity predicate, C++ bean label helper
- [ ] 1.2 Shot record, list query, display, MCP (`mcptools_shots.cpp`, `mcpresources.cpp`), export, `shotserver.cpp`, `historyservicesource.cpp`, `communitysettingsclient.cpp`, `de1apptclfields.cpp`, both uploads and bean repair read through it
- [ ] 1.3 Grouping and dial-in readers (`shothistorystorage_queries.cpp`, `dialing_blocks.cpp`, `shotsummarizer.cpp`, PORTAL, `loadRecipeGrindDefaultStatic`, `shotreviewcommit.h`, `unifiedbeansearchmodel.cpp`) use the predicate
- [ ] 1.4 QML shot surfaces use `BagName.js`
- [ ] 1.5 Build (QML lint gate) and full suite green

## 2. PR 2 — bean values

- [ ] 2.1 Migration per design.md, one transaction
- [ ] 2.2 `bean_values` descriptor; bag loaders join; `bags_current` view for raw readers; bag markers (`linkChecked`/`linkDead`/`aiPageSearched`) move to a bag column; `shots.bag_id` readers (`coffeebagstorage.cpp:1234,1400`, `visualizeruploader.cpp:1569`) move to the join; bag delete removes its rows; index `shots.bean_values_id`; shared test helper for bag tables
- [ ] 2.3 Edit rule in `CoffeeBagStorage` (in place unless a shot uses the row); every bag writer goes through it
- [ ] 2.4 `SettingsDye` pending map with one queued flush per event-loop turn
- [ ] 2.5 Shot load activates the bag and writes no bean value
- [ ] 2.6 Shot save: stamp, then save with the resulting `current_values_id`; typed bean with no bag find-or-creates
- [ ] 2.7 "Finding a bag for a bean" via #2283's `sameBean` + roast date, then the full tuple; used by imports, `visualizerimporter.cpp`, AI correction, Bean Base re-link and the Change Beans history pick (after its details form); kind from the profile for bag-less shots
- [ ] 2.8 Shot edits take only `bagId` for the bean (≤ 0 → none); review page and `ChangeBeansDialog` send it; MCP `shots_update` refuses bean fields, `beanBase` and storage dates; `bean_search` stops pointing at `beanBase` (`mcptools_beansearch.cpp:75,209`)
- [ ] 2.9 Device transfer: import `bean_values`; a pre-bean-values source builds its rows from its legacy columns with the migration's grouping; merge bags only on kind and current values
- [ ] 2.10 Coffee Management: move `visualizer_bag_id`/`visualizer_seen` to `bean_values`; read-back stores on the uploaded shot's row and resets seen when the id changes; pushes carry only notes/archive to each remote bag the bag's rows name; remove the roaster-rename push and `resolveRoasterId`; pulls read current rows' remote bags and go through the edit rule; re-point PATCHes `coffee_bag_id` or unlinks (verify the API accepts null); archive sync per current row; remove `propagateBeanBaseStatic` (unlink keeps flagging uploaded shots)
- [ ] 2.11 History bag filter and `bag:` search through the join
- [ ] 2.12 Compare per-column `DROP COLUMN` against one `shots` rebuild; measure the migration and Shot History bean search on a realistic and a 4× database; record median and worst case at the call sites
- [ ] 2.13 Tests: imported bean notes survive the migration; edit rule (used/unused row), one action one row, shot load writes nothing, stamp order, find-or-create, migration branches (incl. legacy roast-date format, missing bag), transfer, upload record equals shot page, MCP refusals
- [ ] 2.14 MCP: the `bag` tool's create and update accept `beanBase` and storage dates; `bean_search` points at it; bump `McpSurfaceVersion`

## 3. Docs and verification

- [ ] 3.1 `BEAN_BASE.md`, `VISUALIZER.md`, `DECENT_UPLOAD.md`, `DATA_MIGRATION.md`, `MCP_SERVER.md` (`:1383-1384`), `RECIPES.md`, `PROJECT_STRUCTURE.md`
- [ ] 3.2 Manual: at most one sentence, only if users need telling that past shots keep a bag's old name
- [ ] 3.3 Each PR: Qt Creator build and full test suite
- [ ] 3.4 Manual check on a copy of a real database: rename and thaw a bag with shots; old and new shots, history filter, search and both uploads show matching beans

## Workflow follow-up

- Audit each PR with `audit-code`; archive this change as PR 2's final commit
