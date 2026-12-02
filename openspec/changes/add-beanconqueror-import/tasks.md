# Tasks

## 1. Reader and mapper

- [ ] 1.1 Build the test fixture from a real Beanconqueror export, trimmed to a few records, covering a finished bean, a `Custom` roast, a three-portion frozen group with one thawed, a frozen group whose unfrozen remainder record has no frozen date, a blend with two `bean_information` entries, a future roast date and a split `Beanconqueror_Beans_0.json`. Store it as a ZIP and its unzipped `.json`. Verify it is under ~20 KB and holds no personal data.
- [ ] 1.2 Read a backup ZIP or bare JSON, combining split files in numeric order and refusing a file with no `BEANS`. Verify with tests over both fixture forms and a non-Beanconqueror JSON.
- [ ] 1.3 Map records to bag candidates using design.md Decision 3: local-date conversion, the roast table, origin blob keys, notes lines, and frozen-group collapse. Convert dates in the importing client's time zone, sent with the file. Verify with tests on the UTC+10 date case (host in UTC), a group whose thawed portion is finished, each row of the design's roast table (display value and enum key), the 750 g frozen group, and the 1000 g group with an unfrozen remainder. Break the date conversion and confirm the date test goes red.

## 2. Matching and commit

- [ ] 2.1 Combine records joined by a frozen group or the same bean and roast day, then match each combined bag against stored bags: shared `beanconquerorIds` first, then the bag-matching step of bean-values "Finding a bag for a bean" (`findSameBeanBagStatic` with the roast date), not a second rule. Produce the plan of creates, fill-ins, skips and dropped fields, with each field checked by `writeError`. Apply the match rules in design.md Decision 4 (already-held records fill empty fields only; a new record on a bag that holds records adds weight and notes). Verify with tests: a second import creates nothing, a hand-made bag is matched, a bag imported before Beanconqueror froze it matches its later group without a duplicate, two records of one roast in one backup make one bag with summed weight and both notes, a frozen group plus a separate purchase of the same roast make one bag, a later backup's added purchase adds its weight and notes once and only once, an undated record never matches, a future roast date is dropped and reported.
- [ ] 2.2 Commit a plan in one transaction on the bag worker, refusing it as stale when a matched bag changed or a planned create now matches a bag since the preview. It must not touch `activeBagId`, must not emit `bagCreatedCommitted`, and must emit `bagsChanged` once. Verify with tests: a forced failure leaves the table unchanged; a bag edited after the preview makes the commit write nothing and report stale; active bag and recipe links are unchanged after an import beside a finished same-bean bag with a recipe on it.
- [ ] 2.3 Add `beanconquerorIds` to `BeanBaseBlob::markerKeys()` so it is stored on the bag, not in bean values. Write it through the markers column, not as a `beanBaseData` edit. Verify with tests: an edited imported bag keeps the id; stamping it on a bag whose values a shot links creates no bean values row and emits no `bagVisualizerFieldsChanged`.

## 3. Service and UI

- [ ] 3.1 Add preview and commit to `BagService` (`.rep`, facade, native source) with request ids and explicit failure results, following `SHARED_UI.md`. Verify that the native build and the web client build pass and the remote-input lists are updated.
- [ ] 3.2 Add the import page (pick file, preview with created / matched / skipped / dropped lists, confirm, result). Bring the file to the host through the same file-transfer component `ProfileImportPage` uses. Verify by importing the fixture ZIP in the app and in the web client, with accessibility roles and names on every control and all text translated.
- [ ] 3.3 Add "Import from Beanconqueror" to the Beans window's entry points. Verify the page opens from there and the inventory refreshes after import without changing the active bag.
- [ ] 3.4 Add a short "Importing from Beanconqueror" section to the wiki manual's Beans page (3-5 sentences: where it is, that it previews first, that re-running is safe). Verify the page renders in the wiki.

## 4. Integration

- [ ] 4.1 Import a real full Beanconqueror export on the desktop with Visualizer upload off. Check the preview counts against the file, that re-running creates nothing, and that the log shows no Visualizer traffic. Run the full test suite through Qt Creator and verify it passes.

## Workflow follow-up

- Run the `audit-code` gate on the PR, resolve Codex P1/P2 threads, then archive the change with `openspec archive add-beanconqueror-import --yes`.
