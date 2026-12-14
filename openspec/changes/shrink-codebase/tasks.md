# Tasks

Every pull request below is one lens, and is verified by a Qt Creator build, the full test suite and a read of its `text-invariants` run (design.md, decisions 2 and 8), except a comment-only one (see the delivery plan). Tasks name only the checks beyond those.

## Delivery plan (2026-12-13)

Each pull request pays a fixed cost: a build and the full suite, a gate audit, CI, the Codex wait and a merge. The open tasks are grouped so that cost is paid about 15 times instead of 28. Task numbers stay as they are, since the ledger cites them. In order:

1. 3.12 (done).
2. Send the improbable list for approval now (5.1's unverified reads, 5.5, then 5.2), so the decisions arrive while the pull requests below are in review.
3. Code before comments, so a comment is never trimmed on code that is about to change or go (the reason the ledger put dead code first):
   - 4.7, then 5.4 on its own (both done): 5.4 rewrites the host sources (`*servicesource`), not the service files 4.7 touched, so they do not share a pull request.
   - 4.8 with 4.10: both in `updatechecker.cpp` (done).
   - 5.6: approved, done in the 4.8 pull request (done).
   - 4.1 with 4.2: both QML, opened in one running-app check.
   - 4.3, then 4.4, each taking any 4.6 cluster in the same files.
   - 5.3 removals (done in one pull request); 4.9 is its own pull request.
4. Comments in five pull requests of about 2,500 to 3,500 lines each, by area: `src/ble`, `src/usb` and `src/simulator`; `src/core`, `src/screensaver` and `src/models`; `src/ai` and `src/mcp`; `src/controllers`, `src/history`, `src/network`, `src/remote`, `src/profile`, `src/machine` and `src/main.cpp`; `qml/`. A comment-only pull request is verified by the comment-stripped diff (no code differences) and `text-invariants`, with no Qt Creator build or suite run, since the stripped diff proves the compiled code is unchanged.
5. 3.7 with 4.5: one pull request held for one Android and iOS build.
6. Close-out: 6.1, 7.1 and 7.2 with the archive.

3.9 and 3.10 are recorded when the build they wait for exists, in whichever pull request is open.

Revised after 4.4, to cut the remaining pull requests from about 20 to six (agreed 2026-12-13):

1. 4.6, every C++ cluster.
2. 4.6, every QML cluster.
3. 4.9 with 5.1: both in the BLE and `main.cpp` recovery code.
4. 2.2 to 2.11: every `src/` comment trim.
5. 2.12: the `qml/` comment trim.
6. 3.7 with 4.5, held for one Android and iOS build, with 3.9, 3.10, 6.1, 7.1, 7.2 and the archive. A check still waiting on its build when this is ready is recorded as held, with where it is tracked.

## 1. Baseline and ledger

- [x] 1.1 Save the survey scripts (line counts by area, comment blocks by length, repeated windows) in `survey/` in this change directory, and add the comment-stripping diff script; verify a re-run reproduces the design.md baseline within 1%
- [x] 1.2 Create `ledger.md` with the baseline table and the columns from design.md decision 1; verify each number matches the 1.1 output
- [x] 1.3 Dead-code pass over `src/` and `qml/`: unreferenced functions and classes, QML files never instantiated, unused `Q_INVOKABLE`s and properties, unused settings and translation keys; verify each ledger entry records the QML, string-literal, `.rep`, Java and Swift searches that found no reference
- [x] 1.4 Comment pass: per-subsystem counts of blocks of 7 lines or more and of restating one-liners, including a sample of the 2-3 line blocks the first survey skipped; verify the ledger holds a count per subsystem
- [x] 1.5 Edge-case pass: class each self-declared belt-and-braces site and each mechanism family (BLE retries, stale and generation guards, `QPointer` guards in `src/remote`, the 74 `QTimer::singleShot` calls) as evidenced, unreachable or improbable; verify every entry names its evidence or its absence
- [x] 1.6 Order the remaining groups by the ledger's counts and record the order in the ledger

## 2. Comments

Each task: trim to design.md decision 4; verify the comment-stripped diff is empty and every source and measurement survives.

- [x] 2.1 Logging headers: one explanation of tiers and suffixes in `logtags.h`, each `*logging.h` keeps only why its marker is separate; also verify `scripts/check_log_markers.py` passes
- [ ] 2.2 `src/main.cpp`
- [ ] 2.3 `src/ble`
- [ ] 2.4 `src/controllers`
- [ ] 2.5 `src/mcp`
- [ ] 2.6 `src/profile` and `src/machine`
- [ ] 2.7 `src/core`
- [ ] 2.8 `src/history`
- [ ] 2.9 `src/network`
- [ ] 2.10 `src/ai`
- [ ] 2.11 `src/remote` and the remaining `src/` directories
- [ ] 2.12 `qml/`, keeping labels on anonymous items

## 3. Dead code

- [x] 3.1 Remove the ledger's dead C++ in one pull request with 3.2, with any test that covered only the removed code; verify a search for each removed name returns nothing
- [x] 3.2 Remove the ledger's dead QML files and their `qt_add_qml_module` entries; verify the build prints `QML diagnostics gate passed`
- [x] 3.3 Present the ledger's "Needs approval before removal" settings for a yes or no by name, then remove the approved ones and any orphaned translation keys; verify `tst_settings` passes, `McpSurfaceVersion` is bumped if a setting leaves the MCP surface, and no stored setting a user could hold is dropped without a migration note in the ledger
- [x] 3.4 Rule on each row of the ledger's "Possibly a lost hookup" table: trace what the product does in that situation today and record the verdict as bug or dead code, with the evidence; a bug gets its own issue or fix, dead code is removed with its tests
- [x] 3.5 Remove test-only shipped code per the ledger's classification: only-tested rows with their tests, mixed rows after porting, seams after moving each test to a public path or a `DECENZA_TESTING` friend; verify the full suite passes and a search for each removed name returns nothing
- [x] 3.6 Work through the ledger's two "Left in place" tables from the dead-code removal, the second being the rows its merge audit added: the two listener-less signals whose emits need a restructure, the three write-only members, `currentVideoChanged`, the firmware cache's sidecar-meta code, the `emitLegacyCompletionSignals` flag across the equipment and recipe storage, and the medium-confidence rows (log macros against `check_log_markers.py`, constants, enum values, `Theme.qml` properties against `Theme[name]` lookups), and the `layout.sample.*` translation keys, once thought to have lost their only reader (`LayoutEditorZone.qml` still reads them); remove what a search and a read prove unused, and record the reason for anything kept
- [ ] 3.7 Remove the platform code that lost its only caller, `StorageHelper.copyFile` (Android), `ios/SafariViewHelper`, and the Android `FileProvider` with its `file_paths.xml` (unused since 3.4 removed `FileShare`); hold the merge for an Android and an iOS build, since the macOS build compiles neither
- [x] 3.8 Second dead-code pass over what the first could not search by name: the 2,079 declarations whose name is shared across classes and the 224 with names of five letters or fewer; use Qt Creator's reference search per symbol, and add the verified rows to the ledger
- [ ] 3.9 After pull request 2338 merges, on the next launch of a build from `main`, read the log for QML errors after opening the widget library, the recipe wizard and a shot plan; record the result in the ledger
- [ ] 3.10 On the next release's iOS and Android builds, confirm both compile with `SettingsNetwork::openDiscussUrl` and `ShotHistoryStorage::performDatabaseCopy` gone, and record the result in the ledger
- [x] 3.11 Remove `MainController::m_beanSearch` and the instance half of `UnifiedBeanSearchModel` (model roles, `setQuery`, `rebuild`, its QML registration), keeping the statics the live search uses; name the behaviour change in the pull request (bag changes stop triggering an inventory read and link checks; their answers reached only the MCP `bean_search` tool and the suggested-page check, never the Change Beans list, which builds its own client per search); verify the bean search tests pass and Change Beans search still orders by link state
- [x] 3.12 Remove `logMessage`, which nothing in the app consumes (ledger, task 2.1): the emit in `DECENZA_SUBSYS_LOG`, the signal on its 10 classes and their forwarding connections, then fold each `_TAGGED` family into its `_STDERR` twin. First move the four tests that spy on it (`tst_scaleprotocol`, `tst_difluidr1`, `tst_difluidr2`, `tst_wifiscalediscovery`) to one shared helper that captures the message handler's output; verify each moved assertion goes red when its log line is removed

## 4. Duplication clusters

- [x] 4.1 The seven layout items (`FlushItem`, `HotWaterItem`, `SteamItem`, `EspressoItem`, `BeansItem`, `EquipmentItem`, `RecipesItem`) onto one shared base; verify `tst_customwidgethtml` passes and each widget is opened in the running app
- [x] 4.2 `DFlowEditorPage.qml` and `SimpleProfileEditorPage.qml` shared blocks into a component, with `ProfileEditorPage.qml`'s copy of them (maintainer, 2026-12-13); verify `tst_profileeditorparity` passes and all three editors are opened in the running app
- [x] 4.3 The five providers in `aiprovider.cpp` onto shared request and reply handling; verify `tst_aimanager` passes and the selected provider and model are still the only ones called
- [x] 4.4 `flowcalibrationservice` with `sensorcalibrationservice`, and the backup, update, import and data-migration service headers; verify their service tests pass
- [ ] 4.5 `androidusbhelper.cpp` with `androidusbscalehelper.cpp`; hold the merge for an Android build, since the macOS build does not compile them
- [x] 4.6 Any further cluster the ledger lists above 40 shared lines; verify the re-run clone count for those files drops to zero
- [x] 4.7 `src/remote`: one shared published-node slot in place of the `s_publishedNode` static, setter and getter copied into 30 service files; verify the service tests pass
- [x] 4.8 The repeated generation guards (the ledger's stale-guard inventory): the `capturedGen` blocks in `updatechecker.cpp` into one function, and `steamservice.cpp`'s self, replica and generation checks into one snapshot; verify the tests that drive each guard still pass. A shared token type for the other counters was measured and not done: it removes no lines (ledger)
- [ ] 4.9 The repeated retry shapes in the ledger: the three reconnect ladders in `main.cpp`, the four capped backoffs, the four notify-enable watchdogs (the three scale watchdogs fold into one, per the 5.2 answers), the upload retry copied into `visualizerimporter`, and the three SQLite lock retries; size each first and record the count, then extract the ones that come out clearer than the copies
- [x] 4.10 The two identical stale-APK cleanup blocks at `updatechecker.cpp:1230` and `:1289` into one function

## 5. Improbable edge cases

- [ ] 5.1 Remove the branches classed unreachable, grouped by area as the delivery plan says; verify each pull request lists every caller that was read. Before removing, read every caller for the rows the ledger marks unverified: the scale-latch empty-`kind` fallback (`blemanager.h:253`), and the three mechanisms named as candidates (the DE1 service-discovery retry, the Acaia ident retry, the deferred wake), and record each as unreachable or improbable
- [x] 5.2 Present the improbable list for approval, one named item each with what it guards and what removing it changes: the 35 self-declared defensive sites, the 14 improbable retry mechanisms, the improbable generation guards, the `QPointer<Self>` re-entrancy guards in `src/remote`, and the redundant timed re-sends; done when each item has a recorded yes or no in the ledger
- [x] 5.3 Remove the approved items; any that alters a spec requirement is moved to its own change with a delta instead
- [x] 5.4 `src/remote` host sources: replace the never-null `QPointer<Domain>` members and their null checks with references, keeping `NativeImportServiceSource`'s holders as they are; verify the service tests pass. Done for 95; the members tests pass `nullptr` for, and the other kept pointers, are listed with their reasons in the ledger
- [x] 5.5 For each stack of retries in the ledger (DE1 connect, the DE1 write path, AI provider under user retry, SQLite lock retries on a 5 s `busy_timeout`), read whether the lower layer makes an upper one redundant and record the answer; redundant layers join the 5.2 list
- [x] 5.6 The re-entrancy re-checks in the client services (ledger, "Re-entrancy re-checks, for approval"): record the maintainer's answer, and if approved remove them with their synthetic tests, keeping the guards on queued callbacks, replies and worker posts

## 6. HTTP server spike

- [ ] 6.1 Write the finding from design.md decision 7 into the ledger: platform support, feature gaps and lines removable; no code changes

## 7. Close-out

- [ ] 7.1 Re-run the survey scripts and record the final counts against the baseline in the ledger
- [ ] 7.2 Take the findings that are outside this change to the maintainer for a decision each, and record it in the ledger as its own change, an issue, or declined: the 38 delay-guard timers and 10 debounces that stand against the no-timers-as-guards rule (`survey/findings/timers.md`)

## Workflow follow-up

- Archive the change with `openspec archive shrink-codebase --yes` once the review requirements are met.
