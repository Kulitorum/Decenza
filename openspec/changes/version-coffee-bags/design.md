# Design

Rules are in the specs (`bean-values` above all). This records the decisions behind them.

## Context

Shot save copies DYE values plus `activeBagId` onto the shot (`maincontroller.cpp:2785`, `shothistorystorage.cpp:1310`). Shot edits go through `updateShotMetadataInTransaction` (`shothistorystorage.cpp:2925`), which stores `bagId:-1` as `-1`. Imports write text with no bag (`:4419`). Shot load writes the shot's bean back through the DYE setters (`maincontroller.cpp:1336-1373`), each a separate `requestUpdateBag` (`settings_dye.cpp:1018-1027`). Both uploaders build from `loadShotRecordStatic` (`visualizeruploader.cpp:131`, `decentshotuploader.cpp:127-161`); bean repair reads shot columns itself (`shothistorystorage.cpp:1750`). Visualizer's upload parser finds or creates the remote bag by roaster + name + roast date and rewrites linked shots when those or roast level change (visualizer `parsers/base.rb:101-104`, `coffee_bag.rb:23,27`).

## Decisions

**Version the values, not the bag.** The bag is an identity many things share; the values are what a shot records. Splitting them keeps every `bag_id` consumer unchanged. Rejected: versioning the bag row (the earlier draft), which made ~15 consumers version-aware and every future bag query responsible for hiding retired rows.

**One pointer per shot.** Shots store `bean_values_id` only; `bean_values.bag_id` gives the bag. Two pointers could disagree; a row owned by one bag can't be edited through another.

**The edit rule needs no lock beyond the existing one.** "In place unless a shot uses the row" runs inside one `DbWriteTxn` (`BEGIN IMMEDIATE`, `dbutils.h:103`) on the bag worker.

**One action, one edit.** `SettingsDye` setters fill one pending map and post a single queued flush to the bag worker per event-loop turn (event-based, no timer), so an action's fields land together. MCP `settings_set` (`mcptools_write.cpp:978-996`) and the remote service go through the same setters.

**Shot load writes nothing.** It activates the shot's bag, whose current values replace the DYE bean (today `setActiveBagKeepFields` keeps them, `settings_dye.cpp:794-830`), and leaves the bag's values alone, like equipment (`maincontroller.cpp:1282`); a bean-less shot clears the active bag and bean.

**Stamp, then save.** The shot save applies the opened-date stamp to the bag (which may create a new current row), then inserts the shot reading `current_values_id` inside the INSERT's own write transaction, so no bag edit can land between the read and the save.

**Bag markers stay on the bag.** `linkChecked`/`linkDead` and `aiPageSearched` live inside `beanBaseData` today (`beanbase_blob.h:244-259`, `baglinkcontroller.cpp:222`, `coffeebagstorage.cpp:1094-1101`). They move to a bag-side column, so verdict marks never create values rows and values comparisons ignore them; the `UPDATE` at `coffeebagstorage.cpp:1101` writes that column. A recovered or archived link (`baglinkcontroller.cpp:218-229`) changes `link`, a shot-visible value, so it goes through the edit rule. Readers and writers that move: `ChangeBeansDialog.qml:483,625-627`, `baglinkcontroller.cpp:90-92`, `RecipeSearch.js:64`; the migration extracts the markers from bag and shot blobs before rows are compared.

**Bag reads go through one join.** `coffee_bags` keeps `kCols` for its own columns; a second descriptor lists the `bean_values` columns, and `loadBagStatic`/`loadInventoryStatic` join through `current_values_id`. Raw SQL readers of moved columns (`coffeebagstorage.cpp:1076,1138,1148,1695,1760`, `shothistorystorage_queries.cpp:367-370,1336`, `unifiedbeansearchmodel.cpp:247`, `visualizershotsync.cpp:361,489`) read a `bags_current` view instead of the table, so each is a table-name change.

**Shot reads go through one join.** `bagjoin.h` (modelled on `equipmentjoin.h`) supplies the shot → `bean_values` → `coffee_bags` fragment and row mapping; the record, list query, uploads, bean repair, carry-forward check (`shotreviewcommit.h:63-75`) and grouping readers use it. One bean-identity predicate replaces the per-site `COALESCE`/`LOWER` copies.

**Visualizer: one bag, older shots inherit its fixes.** A bag keeps its one Visualizer bag (`coffee_bags.visualizer_bag_id`, seen state, roaster id), and every bag edit is pushed and pulled as today from the bag's current values row. Visualizer rewrites linked shots when a bag's name, roaster, roast date or roast level change (`coffee_bag.rb:27`); that is intended: a bag is one bag, and its latest values are usually corrections older shots should inherit on visualizer.coffee, while Decenza's saved shots keep what they recorded. Every uploaded shot is linked to the bag's one Visualizer bag: when the read-back (`reconcileShotBag`, `visualizeruploader.cpp:1645-1656`) finds the parser filed an older-valued shot under a different Visualizer bag, the shot is re-linked to the bag's own Visualizer bag and the bag's link is not moved (today `persistBagSyncIds` would move it, `:1652-1653`). Enrichment (`:1654`, `:1659-1663`) targets the bag's own Visualizer bag, never a mismatched one an upload landed in. A shot's link change is sent whole whatever Coffee Management is: `coffee_bag_id` with the bean fields and canonical id, so an account without CM, which drops `coffee_bag_id` (`shot.rb:56`, `shots/editing.rb:5-6`), still shows the new bean, and one with CM never keeps the old bag beside it (`shot.rb:39`). A bag's first link is to a Visualizer bag matching its current roaster, name and roast date: the upload's when it matches, else one found or created (`POST /api/coffee_bags` exists for premium accounts, `api/coffee_bags_controller.rb:21`; Visualizer allows one per roaster, name and roast date, `coffee_bag.rb:23`), with the shot re-linked there. A mismatched Visualizer bag is never renamed, since other shots, from other devices or de1app, may really use it. A shot pointed at another bag is linked to that bag's Visualizer bag, or unlinked with its own bean fields and canonical id (sent or null; Visualizer refills a bag-less shot's name from the canonical record, `shot.rb:105-107`) when there is none to follow. A pulled change goes through the edit rule.

**Finding a bag for a bean** (spec requirement of that name; typed bean, imports, AI correction, Bean Base re-link, migration): a bag of the same kind for which `sameBean` holds and whose roast date matches (normalised through `RoastDate::toIso`), then the row with the full tuple and bean notes inside it. `sameBean` is the one predicate #2283 introduces (same kind; same Bean Base id when both have one, else same roaster and coffee ignoring case, at least one non-blank; different Bean Base ids never match by name; ordered same Bean Base id first, then open before finished, then most recently used) for roll-on-finish and restock; this change reuses it rather than adding a second resolver. A bag-less shot's kind comes from its profile's beverage type. The Change Beans history pick keeps its details form and places the confirmed bean by this rule.

**Migration** (one transaction, one stamp): create `bean_values`; give each bag a row from its columns; for each shot (a missing bag row counts as none) reuse or insert a row of its bag holding what it recorded, including `bean_notes` (set by `.shot` and Visualizer imports, `shotfileparser.cpp:166,364`, `shothistorystorage.cpp:4482`), or find-or-create a bag; set `bean_values_id`, turning `-1` into none; drop the `shots_fts` triggers and table, then `idx_shots_bean`/`idx_shots_beanbase_id`, then the shot columns and `bag_id`, then the bag's moved columns; recreate `shots_fts` without bean text.

**Deletes and keys.** A bag is deletable while no shot links any of its rows; its rows go with it in the same write. `bean_values.bag_id` references `coffee_bags.id`; `current_values_id` is set after both rows exist and is not a declared foreign key, avoiding a cycle. `shots.bean_values_id` is indexed, which also serves the edit rule's "row in use" check. The readers of `shots.bag_id` (delete pre-check `coffeebagstorage.cpp:1234`, inventory `shot_count` `:1400`, `visualizeruploader.cpp:1569`) move to the join.

**Fresh install and tests.** `CoffeeBagStorage::ensureTableStatic` stays the schema-41 shape the baseline equivalence test holds; the migration creates `bean_values` with `IF NOT EXISTS`, guards each column drop with `columnPresent` (migration 52's pattern, `shothistorystorage.cpp:806-816`), and creates the `bags_current` view after the drops. Tests that build bag tables directly run the bag part of the migration through one shared test helper.

**Device transfer.** `bean_values` rows import with remapped ids; a source bag merges into a destination bag of the same kind with `sameBean` and the same roast date (today's key is roaster + coffee + roast date, `coffeebagstorage.cpp:1758-1770`); the source's differing values import as rows of the merged bag, so a backup restored after a thaw duplicates nothing.

**Search.** Free-text and `bag:` history search match the shot's own values through the join. User-felt cost to guard: typing a coffee name in Shot History must stay as quick as today; measured in the task, with an FTS table over `bean_values` as the fallback.

## Risks / Trade-offs

- [Every bag read gains a join] → One join in two loaders plus a view for raw readers; measured with the shot search.
- [Values rows accumulate] → One per edit of a used bag; small rows, never shown in lists. Rows no shot and no bag uses after re-points are left; no cleanup unless measurement says otherwise.
- [Older shots on visualizer.coffee follow their bag's latest values] → Intended: one bag, its latest values treated as fixes.
- [Empty old-name bags on visualizer.coffee] → When Visualizer files an older shot under an old-name bag it creates and Decenza re-links the shot away, that bag stays, empty, in the user's Visualizer bag list. Decenza does not delete it, since it cannot tell whether other shots use it.
- [A missed reader of a dropped column] → Fails a query loudly in tests.

## Migration Plan

PR 1, behaviour-neutral: `bagjoin.h`, the identity predicate, label helpers; every shot reader moves onto the shot record or the predicate while columns still exist. PR 2: schema, migration, the edit rule, batching, shot load, stamp ordering, find-or-create, re-point-only shot edits, transfer, uploads, Visualizer read-back re-link, first-link and unlink rules, docs. PR 2 is one-way like every migration here.
