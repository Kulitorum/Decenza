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

**Bag reads go through one join.** `coffee_bags` keeps `kCols` for its own columns; a second descriptor lists the `bean_values` columns, and `loadBagStatic`/`loadInventoryStatic` join through `current_values_id`. Raw SQL readers of moved columns (`coffeebagstorage.cpp:1076,1101,1138,1148,1695,1760`, `recipestorage.cpp:1600,1613`, `shothistorystorage_queries.cpp:367-370,1336`, `unifiedbeansearchmodel.cpp:247`, `visualizershotsync.cpp:361,489`) read a `bags_current` view instead of the table, so each is a table-name change.

**Shot reads go through one join.** `bagjoin.h` (modelled on `equipmentjoin.h`) supplies the shot → `bean_values` → `coffee_bags` fragment and row mapping; the record, list query, uploads, bean repair, carry-forward check (`shotreviewcommit.h:63-75`) and grouping readers use it. One bean-identity predicate replaces the per-site `COALESCE`/`LOWER` copies.

**Visualizer.** No push of the four fields Visualizer rewrites shots from, once a bag has uploaded shots. Such an edit clears the bag's `visualizer_bag_id` and seen state instead; otherwise the existing post-upload PATCH (`coffee_bag_id: <visualizerBagId>`) would re-link the next shot to the old remote bag. The server's parser links the next upload and the existing read-back stores it. Accepted gaps: an edit made on visualizer.coffee rewrites older remote shots, and a roast level filled in later stays as created on the shared remote bag (`roast_level` is set only on create).

**Find-or-create** (typed bean, imports, AI correction, Change Beans history pick, migration): bag by kind + case-insensitive roaster + coffee + roast date normalised through `RoastDate::toIso`; values row by the full shot-visible tuple within that bag.

**Migration** (one transaction, one stamp): create `bean_values`; give each bag a row from its columns; for each shot (a missing bag row counts as none) reuse or insert a row of its bag holding what it recorded, including `bean_notes` (set by `.shot` and Visualizer imports, `shotfileparser.cpp:166,364`, `shothistorystorage.cpp:4482`), or find-or-create a bag; set `bean_values_id`, turning `-1` into none; drop the `shots_fts` triggers and table, then `idx_shots_bean`/`idx_shots_beanbase_id`, then the shot columns and `bag_id`, then the bag's moved columns; recreate `shots_fts` without bean text.

**Device transfer.** `bean_values` rows import with remapped ids; a source bag merges into a destination bag only on kind and current values (today's dedup checks roaster, coffee, roast date only, `coffeebagstorage.cpp:1758-1770`).

**Search.** Free-text and `bag:` history search match the shot's own values through the join. User-felt cost to guard: typing a coffee name in Shot History must stay as quick as today; measured in the task, with an FTS table over `bean_values` as the fallback.

## Risks / Trade-offs

- [Every bag read gains a join] → One join in two loaders plus a view for raw readers; measured with the shot search.
- [Values rows accumulate] → One per edit of a used bag; small rows, never shown in lists. Rows no shot and no bag uses after re-points are left; no cleanup unless measurement says otherwise.
- [Visualizer gaps above] → Only edits made on visualizer.coffee and a late roast level; both rare.
- [A missed reader of a dropped column] → Fails a query loudly in tests.

## Migration Plan

PR 1, behaviour-neutral: `bagjoin.h`, the identity predicate, label helpers; every shot reader moves onto the shot record or the predicate while columns still exist. PR 2: schema, migration, the edit rule, batching, shot load, stamp ordering, find-or-create, re-point-only shot edits, transfer, uploads, Visualizer push rule, docs. PR 2 is one-way like every migration here.
