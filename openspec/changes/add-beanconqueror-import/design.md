# Design

## Context

A Beanconqueror backup is a ZIP holding `Beanconqueror.json`, whose top-level keys are `BEANS`, `BREWS`, `MILL`, `PREPARATION`, `SETTINGS` and `VERSION`. A large export also carries split files such as `Beanconqueror_Beans_0.json`, whose arrays continue the main file's. One `BEANS` record is one physical bag: roaster, name, roast date, `roast` (a named roast degree or `Custom` with `roast_custom`), weight, buy/open/best-before dates, `frozenDate`/`unfrozenDate`/`frozenGroupId`, `finished`, notes, `cupping_points`, `url`, and a `bean_information` array (country, region, farm, farmer, variety, processing, elevation, harvest_time). Dates are ISO timestamps in UTC (`2026-06-13T09:00:00.000Z`).

Decenza's `CoffeeBag` is also one row per physical bag, so the shape matches almost directly. dye2 had to group records into beans with batches; Decenza does not. The relevant constraints on the Decenza side:

- `CoffeeBagStorage::writeError` refuses a write with a future date, an out-of-order lifecycle date, or an off-list `storageHint`.
- Creating a bag through the Add flow makes it the active bag, and `bagCreatedCommitted` wakes recipes that sit on a finished bag of the same bean (`RecipeStorage::requestRelinkForRestockedBag`).
- Visualizer Coffee Management creates remote bags only at shot upload, so creating local bags pushes nothing.
- Shared QML reaches the host through domain services (`SHARED_UI.md`). `ProfileImportPage` already sends a user-picked file to the host through a file-transfer component that works in the web client.

## Goals / Non-Goals

**Goals:**
- Parsing and mapping are pure functions, so the mapping can be tested without a database.
- The preview and the commit run the same code, so the commit cannot do something the preview did not show.
- One write transaction for the whole commit: an import either lands whole or not at all.

**Non-Goals:**
- Importing `BREWS` as shots, or using brews to seed grind or recipe data.
- Importing `MILL` or `PREPARATION` (see Decision 6).
- Exporting back to Beanconqueror, or two-way sync.
- Bean Base lookup during import. The user can link a bag afterwards with the existing flow.

## Decisions

### 1. Parse on the host, in C++, from the original file

The picked file goes to the host through the existing file-transfer path. The host opens it as a ZIP if it is one (QuaZip, already linked), reads `Beanconqueror.json` plus any `Beanconqueror_*_N.json` siblings, and appends their arrays in numeric order. A bare `.json` is read directly. The client sends its own time zone with the file, and the host uses that zone for every date conversion and for "today" in the future-date check. A web client and its host can sit in different zones, and the dates are the user's calendar days. *Alternative:* parse in QML/JS as dye2 does. Rejected: the web client would then parse on the browser and the native app on the host, which is two code paths for one operation, and the data then has to cross the wire as a large structure anyway.

### 2. One Beanconqueror record → one bag, except frozen groups and same-roast records

A record maps to one bag. A `frozenGroupId` ties together every record Beanconqueror made from one bag (`bean-popover-freeze.component.ts`, `bean-popover-unfreeze.component.ts`):
- Freezing clones the record once per frozen container and takes that weight off the original. The original keeps the group id and the unfrozen remainder, and has no `frozenDate`. If nothing was left, it is archived (when it has brews) or deleted.
- Freezing again reuses the group id.
- A partial thaw clones the frozen record: the clone has the thawed weight and an `unfrozenDate`, and keeps the `frozenDate`.

So the records in a group sum to the original purchase weight. Decenza models portions inside one frozen bag (`frozenDate` stays set, `defrostDate` marks the current portion), so a group collapses into one bag:

- weight: sum of all the group's records
- `frozenDate`: earliest one present
- `defrostDate`: the latest `unfrozenDate` among the group's **unfinished** records, unset when every unfinished record is still frozen. A thawed portion already used up says nothing about the portion now in use. When every record is finished, the latest `unfrozenDate` of any record.
- finished: only when every record is finished
- Beanconqueror ids: the group id and every record id, so a re-run matches the same bag

*Alternative:* one bag per record, as Beanconqueror does. Rejected: Beanconqueror splits records to track grams and cost per container, which Decenza doesn't track. Recipes, the active bag and auto-favourites point at a bag, so one bag per portion would move them on every thaw. A shot's freeze and thaw values are already kept per shot in its bean values row.

### 3. Field mapping

| Beanconqueror | Decenza |
|---|---|
| `roaster`, `name` | `roasterName`, `coffeeName` (blank → "Unknown roaster" / "Unnamed coffee") |
| `roastingDate`, `openDate`, `frozenDate`, `unfrozenDate` | `roastDate`, `openedDate`, `frozenDate`, `defrostDate`, each as the calendar date in the importing client's time zone |
| `roast` / `roast_custom` | `roastLevel` from a fixed table onto Light … Dark; the original name in blob `degree` |
| `weight` | `startWeightG` |
| `finished` | `inInventory = false` |
| `note`, `frozenNote`, `cost`, `buyDate`, `bestDate` | `notes`, one line each for the ones with no Decenza field |
| `bean_information[]` | blob `origin`, `region`, `farm`, `producer`, `variety`, `elevation`, `process`, `harvest` (several entries joined, for blends) |
| `cupping_points`, `aromatics`, `url` | blob `qualityScore`, `tastingNotes`, `link` |
| `decaffeinated` | a "Decaf" line in `notes` (no Decenza field) |

**Roast table.** Beanconqueror's degrees (`src/enums/beans/roasts.ts`, `ROASTS_ENUM`) come in its own light, medium and dark groups. The import keeps those groups and puts the degree at each edge onto Decenza's in-between level:

| Beanconqueror degree (its group) | Decenza `roastLevel` |
|---|---|
| Cinnamon, American, New England, Half City (light) | Light |
| Moderate-Light (light) | Medium-Light |
| City, City+, Full City (medium) | Medium |
| Full City + (dark) | Medium-Dark |
| Vienna, Italian, French (dark) | Dark |
| Custom, Unknown, empty | unset |

A degree is recognised by its display value (`City roast`) or its enum key (`CITY_ROAST`), ignoring case. Real exports carry both forms, and the fixture shows `UNKNOWN` beside display names. The degree's name goes into blob `degree`; for `Custom` that is the `roast_custom` text. A value not in the table leaves the level unset and keeps the text in `degree`.

The UTC-to-local conversion matters. dye2 slices the UTC string, which moves a date back one day for anyone east of UTC who entered a date in the evening.

### 4. Matching, for re-runs and hand-entered bags

`beanconquerorIds` (every Beanconqueror record and group id the bag holds) is a bag marker: it goes into `BeanBaseBlob::markerKeys()`, so `splitMarkers` stores it in `coffee_bags.beanbase_markers` rather than in a bean values row. Stamping it on a matched bag therefore creates no values row, and no shot records it. It is written through the markers column directly, as `requestMarkAiPageSearched` does, not as a `beanBaseData` edit. `beanbase_json` is a Visualizer-synced column (`kCols`), so a blob edit would raise `bagVisualizerFieldsChanged` and PATCH a linked bag for a key Visualizer never sees.

In order:
**Before matching, records are combined.** Records joined by either rule, a shared `frozenGroupId` or the same bean and a **non-blank** roast day, form one combined bag (the joins are transitive). A record with no roast date joins nothing by roast day: bag-inventory-view "A bag without a roast date is always new". Decenza keeps one bag per roast (bag-inventory-view "A bag of an existing roast is reused, not duplicated"). They combine as in Decision 2, so no record's data is lost: start weights summed, each record's notes kept, dates and finished state as there.

In order:
1. A bag whose `beanconquerorIds` share any id with the combined bag's record and group ids is the same bag. Freezing keeps the original record (and its id) inside the new group, so a bag imported before it was frozen matches through the original's id.
2. Otherwise, when the combined bag has a roast date, the bag-matching step of bean-values "Finding a bag for a bean" decides: a bag of the same kind holding the same bean, in that rule's order, with the same roast date (`CoffeeBagStorage::findSameBeanBagStatic` with a roast date).
3. Otherwise the bag is new.

**What a match writes.** The bag gains every id it did not hold. Records it already held, and every record when the bag holds none (a hand-made bag: the same purchase typed in twice), fill only empty fields. On a bag that already holds records, a record new to it is a purchase added in Beanconqueror since the last import: its weight is added to `startWeightG` and its notes appended, and its other fields fill only empty ones. Because the ids are kept, running the same import again adds nothing.

**Preview and commit.** The plan records each matched bag's row as the preview read it. The commit, inside its transaction, re-reads those rows and repeats the match for the bags it would create. If any row differs, or a create would now match a bag, it writes nothing and returns "stale". The page then asks for a new preview. This is the same expected-state pattern as `requestUpdateBagWithCompletion`'s `expectedEditable`.

Step 2 reuses the existing rule rather than writing a second one, so an imported bag and an imported shot (Visualizer download, de1app history) find the same bag for the same bean. Only its bag-matching step applies. Its other two parts, creating a finished bag and picking a values row, are for placing a shot. The import creates bags as Decision 3 maps them, and links no shot.

These writes are a normal bag edit. If the bag is linked to Visualizer, a filled-in Visualizer field syncs as any edit of it does; the import creates nothing there. Under bean-values, a shot that links the bag's current values row keeps it, and the edit makes a new row. The user's own edits always win. That includes the inventory state: a bag the user finished stays finished even if the export says otherwise, and the other way round.

*Alternative:* match on roaster + name alone, as dye2 does. Rejected: Decenza rows are bags, so that would merge two purchases of the same coffee.

### 5. Invalid values are dropped and reported, not fatal

Each candidate write goes through `writeError` before the commit. A field it refuses (a future roast date, a thaw before the freeze) is dropped from that bag and listed in the preview with the reason. The bag is still imported. Beanconqueror never validated these fields, so a real export will contain some.

### 6. Grinders are not imported

A Beanconqueror mill is a name and a note. Decenza's grinder identity is brand, model and burrs inside an equipment package, and a new package affects copy-on-write and the auto-favourite keys. Guessing brand and model from free text with `grinderaliases` would create packages no shot uses. A user already sets up their grinder once in Decenza's own flow. *Revisit* only if users ask for it.

### 7. The import is not an "add bag" action

The commit writes through a dedicated import operation on the bag storage worker:
- it does not change `activeBagId`
- it does not emit `bagCreatedCommitted`, so no recipe moves onto an imported bag
- it emits `bagsChanged` once at the end, so the inventory refreshes once

*Alternative:* call `requestCreateBag` per record. Rejected: up to hundreds of active-bag switches and recipe relinks, which is exactly the surprise the specs forbid.

## Risks / Trade-offs

- **[Format drift]** Beanconqueror changes its export over time (the fixture shows `UPDATE_1`…`UPDATE_12` data versions). → Read only the keys in the mapping table, treat every one as optional, and refuse the file only when `BEANS` is missing. The test fixture is a real export trimmed to a few records, so drift shows up as a test to update rather than a silent mis-map.
- **[Roast table]** Beanconqueror has about fifteen named degrees and Decenza five levels. → A fixed table, with the original name kept in `degree` so nothing is lost.
- **[Large exports]** A long-time user may have several hundred bags. → Parsing and the commit run off the main thread. One transaction of a few hundred inserts costs milliseconds and the user waits for it on purpose.
- **[Matched bag looks wrong]** Rule 2 could match a hand-made bag that is in fact a different bag with the same roast day. → The preview lists every match by name, so the user sees it before confirming.

## Cost estimate

| Part | Size |
|---|---|
| Reader + mapper (pure, C++) | ~400 lines |
| Import operation on the bag worker (match, validate, one transaction) | ~200 lines |
| `BagService` `.rep` + facade + source | ~150 lines |
| Import page (QML: pick, preview, confirm, result) + Beans entry point | ~350 lines |
| Tests: one new test file, fixture ~20 KB | ~350 lines |
| Translations, manual section | small |

Roughly 1,400 lines and one new test file (~1.4 s of build). No schema change, no MCP change, no new dependency. The ongoing cost is following Beanconqueror's export format, which the fixture test makes visible.
