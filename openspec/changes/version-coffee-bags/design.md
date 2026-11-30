# Design

Rules are in the specs (`bean-values` above all). This records the decisions behind them.

## Context

Shot save copies DYE values plus `activeBagId` onto the shot (`maincontroller.cpp:2785`, `shothistorystorage.cpp:1310`). Shot edits go through `updateShotMetadataInTransaction` (`shothistorystorage.cpp:2925`), which stores `bagId:-1` as `-1`. Imports write text with no bag (`:4419`). Shot load writes the shot's bean back through the DYE setters (`maincontroller.cpp:1336-1373`), each a separate `requestUpdateBag` (`settings_dye.cpp:1018-1027`). Both uploaders build from `loadShotRecordStatic` (`visualizeruploader.cpp:131`, `decentshotuploader.cpp:127-161`); bean repair reads shot columns itself (`shothistorystorage.cpp:1750`). Visualizer's upload parser finds or creates the remote bag by roaster + name + roast date and rewrites linked shots when those or roast level change (visualizer `parsers/base.rb:101-104`, `coffee_bag.rb:23,27`).

## Decisions

**Version the values, not the bag.** The bag is an identity many things share; the values are what a shot records. Splitting them keeps every `bag_id` consumer unchanged. Rejected: versioning the bag row (the earlier draft), which made ~15 consumers version-aware and every future bag query responsible for hiding retired rows.

**One pointer per shot.** Shots store `bean_values_id` only; `bean_values.bag_id` gives the bag. Two pointers could disagree; a row owned by one bag can't be edited through another.

**The edit rule needs no lock beyond the existing one.** "In place unless a shot uses the row" runs inside one `DbWriteTxn` (`BEGIN IMMEDIATE`, `dbutils.h:103`) on the bag worker.

**One action, one edit.** `SettingsDye` setters fill one pending map and post a single queued flush to the bag worker per event-loop turn (event-based, no timer), so an action's fields land together. MCP `settings_set` (`mcptools_write.cpp:978-996`) and the remote service go through the same setters.

**Shot load writes nothing.** It activates the shot's bag and leaves the bag's values alone, like equipment (`maincontroller.cpp:1282`).

**Stamp, then save.** The shot save first applies the opened-date stamp to the bag (which may create a new current row), then saves the shot with the resulting `current_values_id`, in that order on the bag worker's completion.

**Bag markers stay on the bag.** `linkChecked`/`linkDead` and `aiPageSearched` live inside `beanBaseData` today (`beanbase_blob.h:244-259`, `baglinkcontroller.cpp:222`, `coffeebagstorage.cpp:1094-1101`). They move to a bag-side column, so background link checks never create values rows and values comparisons ignore them; the `UPDATE` at `coffeebagstorage.cpp:1101` writes that column.

**Bag reads go through one join.** `coffee_bags` keeps `kCols` for its own columns; a second descriptor lists the `bean_values` columns, and `loadBagStatic`/`loadInventoryStatic` join through `current_values_id`. Raw SQL readers of moved columns (`coffeebagstorage.cpp:1076,1138,1148,1695,1760`, `recipestorage.cpp:1600,1613`, `shothistorystorage_queries.cpp:367-370,1336`, `unifiedbeansearchmodel.cpp:247`, `visualizershotsync.cpp:361,489`) read a `bags_current` view instead of the table, so each is a table-name change.

**Shot reads go through one join.** `bagjoin.h` (modelled on `equipmentjoin.h`) supplies the shot → `bean_values` → `coffee_bags` fragment and row mapping; the record, list query, uploads, bean repair, carry-forward check (`shotreviewcommit.h:63-75`) and grouping readers use it. One bean-identity predicate replaces the per-site `COALESCE`/`LOWER` copies.

**Coffee Management follows the values, not the bag.** Visualizer's server keeps one coffee bag per roaster + name + roast date (`parsers/base.rb:101-104`, `coffee_bag.rb:23`) and rewrites linked shots when those or roast level change (`coffee_bag.rb:27`), which is a values identity, not a bag identity. So `visualizer_bag_id` and `visualizer_seen` move from `coffee_bags` to `bean_values`: the upload read-back (`reconcileShotBag`, `visualizeruploader.cpp:1645-1656`) stores the parser's link on the uploaded shot's row, so uploading an older shot never repoints the current row. Several rows may name one remote bag (a thaw keeps name and roast date).
- *Pushes* carry only fields no shot shows (notes, archive) to each remote bag the bag's rows name. Shot-visible values are never pushed: a row a shot uses never changes, an unused row has no remote bag, and the read-back enrichment (`enrichRemoteBag`, which already skips identity fields, `:1714-1716`) sends a new link's details once. The roaster-rename push and `resolveRoasterId` (`:1812`, reached only from it, `:1946`) go.
- *Pulls* read the remote bags of bags' current rows. A pulled shot-visible change is a bag edit: a new current row that keeps the remote id. Remote bags named only by older rows are not pulled (accepted gap: an edit made there on visualizer.coffee shows only remotely).
- *Re-pointing* an uploaded shot PATCHes `coffee_bag_id` to its new row's remote bag, or unlinks it and sends its bean fields when the row has none. This is the only `coffee_bag_id` Decenza sends.
- *CM state* comes from the read-back (linked → Active) and from 403s (→ NoCoffeeManagement); the probe PATCH in the main spec and the unused `PremiumNoCm` value are not in the code.
- Accepted gap: after a roast-level-only change Visualizer files new shots under the same remote bag and shows its original roast level.

**Finding a bag for a bean** (spec requirement of that name; typed bean, imports, AI correction, Bean Base re-link, migration): a bag of the same kind for which `sameBean` holds and whose roast date matches (normalised through `RoastDate::toIso`), then the row with the full tuple and bean notes inside it. `sameBean(a, b)` (equal Bean Base id, or case-insensitive roaster + coffee, and same kind) is the one predicate #2283 introduces for roll-on-finish and restock; this change reuses it rather than adding a second resolver. A bag-less shot's kind comes from its profile's beverage type. The Change Beans history pick keeps its details form and places the confirmed bean by this rule.

**Migration** (one transaction, one stamp): create `bean_values`; give each bag a row from its columns; for each shot (a missing bag row counts as none) reuse or insert a row of its bag holding what it recorded, including `bean_notes` (set by `.shot` and Visualizer imports, `shotfileparser.cpp:166,364`, `shothistorystorage.cpp:4482`), or find-or-create a bag; set `bean_values_id`, turning `-1` into none; drop the `shots_fts` triggers and table, then `idx_shots_bean`/`idx_shots_beanbase_id`, then the shot columns and `bag_id`, then the bag's moved columns; recreate `shots_fts` without bean text.

**Deletes and keys.** A bag is deletable while no shot links any of its rows; its rows go with it in the same write. `bean_values.bag_id` references `coffee_bags.id`; `current_values_id` is set after both rows exist and is not a declared foreign key, avoiding a cycle. `shots.bean_values_id` is indexed, which also serves the edit rule's "row in use" check. The readers of `shots.bag_id` (delete pre-check `coffeebagstorage.cpp:1234`, inventory `shot_count` `:1400`, `visualizeruploader.cpp:1569`) move to the join.

**Fresh install and tests.** `CoffeeBagStorage::ensureTableStatic` stays the schema-41 shape the baseline equivalence test holds; the migration creates `bean_values` with `IF NOT EXISTS`, guards each column drop with `columnPresent` (migration 52's pattern, `shothistorystorage.cpp:806-816`), and creates the `bags_current` view after the drops. Tests that build bag tables directly run the bag part of the migration through one shared test helper.

**Device transfer.** `bean_values` rows import with remapped ids; a source bag merges into a destination bag only on kind and current values (today's dedup checks roaster, coffee, roast date only, `coffeebagstorage.cpp:1758-1770`).

**Search.** Free-text and `bag:` history search match the shot's own values through the join. User-felt cost to guard: typing a coffee name in Shot History must stay as quick as today; measured in the task, with an FTS table over `bean_values` as the fallback.

## Risks / Trade-offs

- [Every bag read gains a join] → One join in two loaders plus a view for raw readers; measured with the shot search.
- [Values rows accumulate] → One per edit of a used bag; small rows, never shown in lists. Rows no shot and no bag uses after re-points are left; no cleanup unless measurement says otherwise.
- [Visualizer gaps above] → Only edits made on visualizer.coffee and a late roast level; both rare.
- [A missed reader of a dropped column] → Fails a query loudly in tests.

## Migration Plan

PR 1, behaviour-neutral: `bagjoin.h`, the identity predicate, label helpers; every shot reader moves onto the shot record or the predicate while columns still exist. PR 2: schema, migration, the edit rule, batching, shot load, stamp ordering, find-or-create, re-point-only shot edits, transfer, uploads, Visualizer push rule, docs. PR 2 is one-way like every migration here.
