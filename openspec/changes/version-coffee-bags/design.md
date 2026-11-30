# Design

## Context

Shot save copies DYE values (which write through to the active bag) plus `activeBagId` onto the shot (`maincontroller.cpp:2785`, `shothistorystorage.cpp:1310`). Edits to a saved shot all go through `updateShotMetadataInTransaction` (`shothistorystorage.cpp:2925`); its bind loop nulls only `equipment_id` and TDS temperature, so `bagId:-1` is stored as `-1`. File and Visualizer imports write text with no `bag_id` (`:4419`). Device transfer dedups bags on roaster + coffee + roast date (`coffeebagstorage.cpp:1758-1770`). Visualizer and Decent uploads both build from `loadShotRecordStatic` → `convertShotRecord` (`visualizeruploader.cpp:131`, `decentshotuploader.cpp:127-161`); Visualizer bean repair reads shot columns through its own SELECT (`shothistorystorage.cpp:1750`). DYE bean setters each send their own async `requestUpdateBag` (`settings_dye.cpp:1018-1027`); loading a shot calls several in a row (`maincontroller.cpp:1336-1373`). The first-shot opened-date stamp is computed into the shot's metadata, then the bag is updated on another worker after `saveShot` (`:5070-5104`).

Equipment is the model: `superseded_by`, `isEnrichmentOf`, recipes moved in the same transaction (`equipmentstorage.cpp:1773, 1908-2040`), import find-or-create, and a two-pass `superseded_by` remap on transfer (`:2139-2241`).

## Goals / Non-Goals

**Goals:** one source for a shot's bean; a saved shot's bean changes only when that shot is edited (re-pointed); Decenza, Visualizer and Decent show the same bean for a shot; a small number of shared read paths.

**Non-Goals:** a version-history UI for bags; renaming recipes; merging duplicate bags.

## Decisions

**Classification.** The shot is the benchmark, so on a bag with shots every change to a value a shot shows creates a version: identity fields, descriptive details and lifecycle fields, filling a blank included. The photo is excluded: it is a file cache keyed by canonical id (`BEAN_BASE.md:58-60`), so versions could not hold different photos anyway. This is stricter than equipment's enrichment rule on purpose: no bag edit ever changes a saved shot. Fields no shot shows (dose, yield, notes, remaining weight, inventory state, last used, Visualizer sync state, link-check status) edit in place. Bags with no shots are always in place. A write whose values equal the current ones is a no-op, so background paths (AI fill, Revert, link checks, pulls) version only on a real change. No merge: two bags may share an identity by design (`recipe-wizard`, two open bags of one bean).

**One storage entry point.** A `CoffeeBagStorage` identity-edit function takes the whole field map for one action, resolves the id to the newest version (`currentBagIdStatic`, like `EquipmentStorage::currentPackageIdStatic`), classifies, and in one `DbWriteTxn` creates the version (copying inventory state, `visualizer_bag_id`, `visualizer_seen`), sets `superseded_by` and `in_inventory = 0` on the old row, and moves `recipes.bag_id`. It returns the resulting id; `SettingsDye` moves `activeBagId` to it without treating it as a bag change (no recipe deactivation, no brew reset). Every writer goes through it: bag editor, Bag Details form, card Freeze/Thaw, MCP `bag_update`, web, AI fill. The Visualizer pull does not: Visualizer has already rewritten the shots linked to that remote bag, so the pull reaches exactly those local shots. If every shot of the linked version is uploaded, it edits that version in place; otherwise it creates a version holding the change, moves the remote link and the uploaded shots to it, and leaves never-uploaded shots on the old one. Either way the moved shots are marked edited so Decent gets the same values.

**DYE write-through is batched per action.** Shot load and the remote service write all bean fields as one map through the entry point instead of one request per setter, so one action makes at most one version and no later write targets a retired id.

**Opened-date stamp before the shot links.** The save path stamps the bag through the entry point first (which may version it, e.g. the first shot after a thaw), then saves the shot with the returned id, in that order on one worker. The shot therefore links the version that carries its opened date.

**Retired vs finished.** Both have `in_inventory = 0`; retired rows also have `superseded_by`. Every list, picker, successor and relink query adds `superseded_by IS NULL`. A version is not a restock and triggers no wake-on-restock. A bag that some retired row is superseded by cannot be deleted (equipment's guard, `equipmentstorage.cpp:857-872`).

**Shot reads go through one join.** `bagjoin.h` (modelled on `equipmentjoin.h`) provides the SELECT fragment and row mapping. `loadShotRecordStatic` and the list query use it; display, MCP, export, both uploads and the bean-repair pass consume the record. One bean-identity SQL predicate (canonical id, else case-folded roaster + coffee) replaces the per-site `COALESCE`/`LOWER` copies; one C++ label helper plus `BagName.js` replace hand-built labels.

**Uploads.** No upload keeps a copy; both destinations take the shot record. With Coffee Management on, Visualizer rewrites a linked shot's bean from its coffee bag (`VISUALIZER.md:77-79`), so each version gets its own remote bag: a version starts with no `visualizer_bag_id`, and find-or-create skips remote bags another local bag already links. Re-pointing a shot is a shot edit; its update PATCHes `coffee_bag_id` to the new version's remote bag. A bag edit sends no shot; bags without shots still push their edits as today. The Bean Base unlink versions like any edit and keeps flagging uploaded shots for repair, so their uploads match the shots.

**Search.** `shots_fts` is rebuilt without bean text; free-text history search adds an `EXISTS` on `coffee_bags` roaster/coffee, like the existing `bag:` and grinder filters. User-felt cost to guard: typing a coffee name in Shot History search must stay as quick as today; measured in the task, and if it regresses the fallback is an FTS table over `coffee_bags` joined by id, not bean text on shots.

**Find-or-create key** for saves with a typed bean, imports, the AI correction and the migration: every value a shot shows (roaster and coffee case-insensitive, roast date normalised through `RoastDate::toIso`, roast level, Bean Base link and descriptive blob, freeze, defrost, opened, storage), searching current and finished bags (not retired). A bag is reused only on a full match, so a shot never shows another shot's values; two shots that differ in any of them get two bags. A created bag is finished. Imported `bean_notes` go into a created bag's notes; on a found bag they are dropped (the column has no UI reader today).

**Device transfer.** Retired source rows always import as new rows; `superseded_by` is remapped in a second pass after all bag ids are known. A current source row merges into a destination bag only when every shot-visible value matches (today's dedup checks only roaster, coffee and roast date, `coffeebagstorage.cpp:1758-1770`); otherwise it imports as its own row. A source from before this change (shot columns present) goes through the same migration grouping on the destination.

**Migration.** Group shots by (`bag_id`, recorded tuple with roast date normalised). Per group: the shot's bag when the tuple matches it; else a retired version of that bag (`superseded_by` = the bag) holding the tuple; else find-or-create. Set `shots.bag_id`; turn `-1` into NULL; drop the eleven columns and two indexes; rebuild `shots_fts`. One transaction, one version stamp.

## Risks / Trade-offs

- [Frozen bags accumulate versions, one per thaw] → Expected: each portion's shots show their own thaw date. Versions are hidden from every list.
- [Bags created for imported history] → One per coffee and roast date, finished, visible only in history and the finished list.
- [More bags, local and on visualizer.coffee] → Versions are hidden locally; remote bags appear only for versions whose shots are uploaded with Coffee Management on.
- [Decent replace is answered `duplicate` server-side (`DECENT_UPLOAD.md`)] → Pre-existing; a re-pointed shot stays replace-pending for Decent as any edited shot does.
- [A missed reader of a dropped column] → It fails a query loudly in tests rather than showing stale data.
- [Migration length on large histories] → Runs once before `m_ready`; measured on a large copy.

## Migration Plan

PR 1, behaviour-neutral: `bagjoin.h`, identity predicate, label helpers; every shot reader (including bean repair, carry-forward, Change Beans history source) moves onto the shot record or the predicate while the columns still exist and the join reads them. PR 2: `superseded_by`, the identity-edit entry point and its writers, batched DYE write-through, opened-date ordering, delete guard, find-or-create, re-point-only shot edits, transfer import, uploads re-send, the migration and column drops. Shipping versioning before PR 2's shot change would version bags while shots still read their own copies, which breaks the history bag filter and Visualizer pushes for no user gain. Rollback: PR 1 is additive; PR 2 is one-way like every migration here.
