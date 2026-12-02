# Tasks

## 1. Reader and mapper

- [ ] 1.1 Add the tests below as slots in `tst_coffeebags`, not a new test file. Build the test fixture from a real Beanconqueror export, trimmed to a few records, covering a finished bean, a `Custom` roast, a three-portion frozen group with one thawed, a frozen group whose unfrozen remainder record has no frozen date, a blend with two `bean_information` entries, a future roast date and a split `Beanconqueror_Beans_0.json`. Store it as a ZIP and its unzipped `.json`. Verify it is under ~20 KB and holds no personal data.
- [ ] 1.2 Read a backup ZIP or bare JSON, combining split files in numeric order and refusing a file with no `BEANS`. Verify with tests over both fixture forms and a non-Beanconqueror JSON.
- [ ] 1.3 Map records to bag candidates using design.md Decision 3: local-date conversion, the roast table, origin blob keys, notes lines, and frozen-group collapse. Convert dates in the importing client's time zone, sent with the file. Verify with tests on the UTC+10 date case (host in UTC), a group whose thawed portion is finished, each row of the design's roast table (display value and enum key), the 750 g frozen group, and the 1000 g group with an unfrozen remainder. Break the date conversion and confirm the date test goes red.

## 2. Skip check and commit

- [ ] 2.1 Combine records joined by a frozen group or the same bean and non-blank roast day, then skip each candidate whose ids a stored bag carries or whose bean and roast day `findSameBeanBagStatic` finds (design.md Decision 4); never a second rule. Produce the plan of creates, skips and dropped fields, with each field checked by `writeError`. Verify with tests: a second import creates nothing; a hand-made bag of the same roast is skipped and left unchanged; two records of one roast make one bag with summed weight and both notes; an undated record is never skipped by roast; a future roast date is dropped and reported.
- [ ] 2.2 Commit a plan in one transaction on the bag worker, repeating the skip check for each create. It must not touch `activeBagId`, must not emit `bagCreatedCommitted`, and must emit `bagsChanged` once. A failed skip lookup (`findSameBeanBagStatic` returning -1) aborts and rolls back the whole import. Verify with tests: a forced failure leaves the table unchanged; a bag added after the preview is skipped, not duplicated; active bag and recipe links are unchanged after an import beside a finished same-bean bag with a recipe on it.
- [ ] 2.3 Add `beanconquerorIds` to `BeanBaseBlob::markerKeys()` and set it when the import creates a bag. Verify with a test that an edited imported bag keeps it.

## 3. Service and UI

- [ ] 3.1 Add preview and commit to `BagService` (`.rep`, facade, native source) with request ids and explicit failure results, following `SHARED_UI.md`. Verify that the native build and the web client build pass and the remote-input lists are updated.
- [ ] 3.2 Add the import page (pick file, preview with will-add / already-in-Decenza / dropped lists, confirm, result). Bring the file to the host through the file-transfer component `ProfileImportPage` uses: register a one-file ZIP/JSON transfer kind in the bundle policy, add it to the kinds `ImportServiceSource::commitTransfer` keeps as a completed transfer, and have `BagServiceSource` read that transfer. Verify by importing the fixture ZIP in the app and in the web client, with accessibility roles and names on every control and all text translated.
- [ ] 3.3 Add "Import from Beanconqueror" to the Beans window's entry points. Verify the page opens from there and the inventory refreshes after import without changing the active bag.
- [ ] 3.4 Add a short "Importing from Beanconqueror" section to the wiki manual's Beans page (3-5 sentences: where it is, that it previews first, that it only adds bags and re-running is safe). Verify the page renders in the wiki.

## 4. Integration

- [ ] 4.1 Import a real full Beanconqueror export on the desktop with Visualizer upload off. Check the preview counts against the file, that re-running creates nothing, and that the log shows no Visualizer traffic. Run the full test suite through Qt Creator and verify it passes.

## Workflow follow-up

- Run the `audit-code` gate on the PR, resolve Codex P1/P2 threads, then archive the change with `openspec archive add-beanconqueror-import --yes`.
