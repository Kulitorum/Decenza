# Ledger

Every removal under this change traces to a row here. Counts come from the scripts in `survey/`, run from the repo root.

## Baseline

`main` at `6d6e62b43`, 2026-12-10.

`python3 openspec/changes/shrink-codebase/survey/weight.py`

| Area | Total lines | Comment-only | Blank | Code |
|---|---|---|---|---|
| `src/` | 259,510 | 49,625 | 24,218 | 185,667 |
| `qml/` | 120,762 | 14,009 | 11,216 | 95,537 |

Comment blocks, vendored and generated files left out: 18,838 blocks, 63,632 lines.

| Block length | Blocks | Lines | Cites a source | Carries history wording |
|---|---|---|---|---|
| 1 | 7,795 | 7,795 | 0.3% | 0.2% |
| 2-3 | 5,892 | 14,328 | 3.2% | 2.3% |
| 4-6 | 3,005 | 14,133 | 7.0% | 5.0% |
| 7-12 | 1,431 | 12,618 | 12.9% | 13.8% |
| 13-25 | 578 | 9,762 | 21.5% | 24.7% |
| 26-50 | 120 | 3,931 | 44.2% | 44.2% |
| 51+ | 17 | 1,065 | 52.9% | 76.5% |

`python3 openspec/changes/shrink-codebase/survey/clones.py . 8 .cpp .h .mm` (and `.qml`; `12 --rename` for the renamed row)

| Repeated windows | Code lines | Inside a repeat | Cross-file |
|---|---|---|---|
| C++, 8 lines, exact | 242,953 | 5,603 (2.3%) | 1,340 |
| C++, 12 lines, identifiers abstracted | 242,953 | 7,358 (3.0%) | 3,381 |
| QML, 8 lines, exact | 82,398 | 2,096 (2.5%) | 1,683 |

The C++ rows include `tests/` and `tools/`.

## Row format

Candidate tables below use: location, lens, lines removable, risk class, evidence, status, pull request. Status is one of `candidate`, `verified`, `approved`, `declined`, `done`.

## Comments (task 1.4)

Estimated lines that fail the CLAUDE.md comment rule, per subsystem. These order the work; they are not targets.

| Subsystem | Comment lines | Blocks of 7+ | Lines in them | Of those blocks, with history wording | One-liners | Est. cut: one-liners | Est. cut: 2-3 line | Est. cut: 7+ line | Est. total |
|---|---|---|---|---|---|---|---|---|---|
| `src/ble` | 9,260 | 367 | 5,028 | 76 | 561 | 129 | 39 | 2,112 | 2,280 |
| `src/core` | 8,319 | 284 | 3,862 | 62 | 1,107 | 277 | 186 | 1,622 | 2,085 |
| `src/ai` | 4,766 | 200 | 2,613 | 17 | 273 | 68 | 63 | 1,097 | 1,228 |
| `src/controllers` | 4,969 | 195 | 2,347 | 44 | 448 | 131 | 74 | 986 | 1,191 |
| `src/history` | 4,946 | 163 | 2,058 | 27 | 420 | 105 | 111 | 864 | 1,080 |
| `src/network` | 5,249 | 150 | 1,986 | 25 | 660 | 179 | 0 | 834 | 1,013 |
| `qml/components` | 5,497 | 132 | 1,467 | 19 | 1,007 | 189 | 134 | 616 | 939 |
| `src/mcp` | 3,477 | 157 | 1,889 | 38 | 268 | 34 | 44 | 793 | 871 |
| `src/profile` | 2,424 | 98 | 1,204 | 20 | 355 | 133 | 32 | 506 | 671 |
| `qml/pages` | 3,985 | 97 | 1,100 | 17 | 749 | 78 | 114 | 462 | 654 |
| `src/(root)` | 1,955 | 85 | 1,102 | 20 | 143 | 39 | 7 | 463 | 509 |
| `src/machine` | 1,735 | 65 | 921 | 9 | 97 | 8 | 42 | 387 | 437 |
| `qml/(root)` | 1,294 | 43 | 547 | 9 | 168 | 56 | 49 | 230 | 335 |
| `qml/components/layout` | 1,727 | 40 | 443 | 6 | 275 | 40 | 67 | 186 | 293 |
| `qml/pages/settings` | 1,452 | 24 | 232 | 5 | 531 | 66 | 58 | 97 | 221 |
| `src/usb` | 777 | 24 | 314 | 5 | 124 | 31 | 10 | 132 | 173 |
| `src/screensaver` | 513 | 6 | 86 | 3 | 266 | 89 | 7 | 36 | 132 |
| `src/simulator` | 346 | 8 | 97 | 2 | 127 | 50 | 15 | 41 | 106 |
| `src/models` | 206 | 3 | 36 | 2 | 71 | 12 | 0 | 15 | 27 |
| `src/remote` | 427 | 1 | 9 | 0 | 57 | 0 | 0 | 4 | 4 |
| **Total** | 63,632 | | 27,341 | 406 | 7,707 | 1,714 | 1,052 | 11,483 | 14,249 |

Six subsystems with under 150 comment lines each (308 lines together) are left out. Blocks of 4-6 lines (14,133 lines) are not in the table: all six read by hand passed, so they are assumed to give about 10%, roughly 1,400 lines.

How the estimates were made:

- **One-liners and 2-3 line blocks.** 1,114 were sampled (`weight.py --sample`, up to 30 one-liners and 20 short blocks per subsystem) and labelled by a Haiku classifier. Against 57 labelled by hand it agreed on 89%: it found all 10 hand-labelled cuts and flagged 6 more. The one-liner column is therefore its count times 10/16.
  - One-liners: 35% labelled as restating the code, 48% as saying something the code does not, 16% as section banners or labels on anonymous QML items, which stay.
  - 2-3 line blocks: 83% pass, 13% could lose about half, 2% restate or narrate history.
- **Blocks of 7 lines or more.** 26 were read by hand: about 30% of the lines in 7-12 line blocks, 45% in 13-25 and 65% in 26+ were drafting history, repetition or material documented elsewhere. Applied to the baseline that is 42% of all lines in such blocks, used flat per subsystem here.
- Per-subsystem figures rest on 30 samples or fewer and are rough. The total is steadier: about 15,000 lines with the 4-6 line blocks.

One cluster stands apart: the 20 logging helper headers (`*logging.h` and `logtags.h`) hold 945 comment lines in 1,541, each repeating the tier and suffix explanation.

### Trim (task 2.1)

Done on branch `shrink-comments-logging`, 2026-12-13. `logtags.h` now explains tiers and suffixes once, and each `*logging.h` keeps its examples, why its marker is separate, and any fact the code cannot state. Comment lines in the 20 headers went from 945 to 277. Cut: drafting history, the per-header copies of the tier table, and the suffix rationale.

Corrected rather than cut:

- Ten headers said `_TAGGED` "reaches the in-app view, `_STDERR` does not". Neither is true: the connections views read the system log by marker (`SubsystemLogView.qml`), and nothing in the app connects to `logMessage`. `de1device.cpp` said the same, and was fixed too.
- Examples that no longer match a format string were replaced or dropped: `[Equipment][Migration]` (migration 35 is below the floor), `(#1309)` on the Bluetooth line, and the Storage export wording.
- `networklogging.h` said the marker covered reachability only; it now covers the servers, relays and tunnel as well. `fontlogging.h` described `[FontProbe]`, which no longer exists. `calibrationlogging.h` listed three check regimes; `MARKER_ONLY_GLOBS` is empty.
- The `logMessage` line citations drifted to `de1device.h:504` and `de1transport.h:191`, also in `LOGGING.md`.

Comment-stripped diff: 19 source files, 0 with code differences. `check_log_markers.py` passes. Qt Creator build clean, 202 of 202 tests.

Task 3.12, not done: the emit inside `DECENZA_SUBSYS_LOG`, the `logMessage` signals on 10 classes and their forwarding connections have no consumer in the app. Four test files spy on `logMessage` (`tst_scaleprotocol`, `tst_difluidr1`, `tst_difluidr2`, `tst_wifiscalediscovery`), so removing it means moving those tests to a message handler first.

### Removal (task 3.12)

Done on branch `shrink-logmessage`, 2026-12-13. Removed: the emit in `DECENZA_SUBSYS_LOG` (the macro itself went, with the 30 emitting definitions in ten `*logging.h` headers), the `logMessage` signal on its 10 classes, and the 18 connections forwarding it. Each family's `_TAGGED` name now writes through `DECENZA_SUBSYS_LOG_STDERR`; the 59 `*_STDERR_TAGGED` call sites were renamed to `*_TAGGED`, and `de1device.cpp`'s `DEVICE_WARN_STDERR` and `MMR_WARN_STDERR` were folded into `DEVICE_WARN` and `MMR_WARN`. About 25 comments that explained which form to use, or that a class had no `logMessage`, were deleted.

Tests: `tst_scaleprotocol`, `tst_difluidr1` and `tst_difluidr2` read the log through the existing `tests/messagecapture.h` instead of a `QSignalSpy`, with the same "at least one" or "none" assertions; `tst_wifiscalediscovery`'s signal list drops `logMessage`. The task's deliberate-break check (each moved assertion red when its log line is removed) was skipped by the maintainer's decision: it costs another build cycle, and `MessageCapture` reads the same text the spies read.

Net: `src/` +92/−340, `tests/` +43/−93. Qt Creator build clean, 202 of 202 tests. `check_log_markers.py` passes.

For 7.2: `openspec/specs/wifi-scale-discovery/spec.md:266` says the HDS firmware version is logged "via `logMessage`". The behaviour (logged once) holds; only the mechanism name is stale, and the spec cannot be edited by hand.

### Trim (tasks 2.2 to 2.11)

Done on branch `shrink-comments-src`, 2026-12-14. Two passes over every C++ file in `src/` except the `*logging.h` headers. The first cut history, review findings and repetition. The second, after the maintainer read the first, cut every comment that says what the code already shows. Kept: why, ordering, platform and Qt facts, contracts, every source and measurement. Whole-line comments in `src/` went from 48,113 to 27,229, and `src/` from 251,272 lines to 230,233 (+13,903/−34,942 across 413 files).

| Area | Files | + / − |
|---|---|---|
| `src/ble` | 71 | 2,878 / 7,473 |
| `src/core` | 100 | 1,969 / 5,116 |
| `src/ai` | 23 | 1,529 / 3,876 |
| `src/controllers` | 20 | 1,428 / 3,328 |
| `src/history` | 35 | 1,244 / 2,843 |
| `src/network` | 51 | 1,246 / 2,819 |
| `src/mcp` | 31 | 997 / 2,806 |
| `src/main.cpp` | 1 | 681 / 1,710 |
| `src/profile`, `src/machine` | 32 | 1,315 / 3,282 |
| the rest (`usb`, `screensaver`, `simulator`, `models`, `remote`, `weather`, `widget`, `rendering`) | 49 | 616 / 1,689 |

Checks: the comment-stripped diff shows code changes only in the fixes below. No issue number, QTBUG or Gerrit link was dropped; the measurements dropped were each a restatement of a constant beside them. OpenSpec change names count as sources: 63 the trim had dropped were put back, and 5 went because no comment on that code survives. The 51 `file:line` citations into these files from docs, tests, QML and other sources were re-pointed and each checked against what its sentence describes. Many already pointed at the wrong line on `main`. Qt Creator build clean, 202 of 202 tests, text checks pass.

More than 100 comments contradicted the code and were corrected or deleted. Typical: a threshold given as 0.85 where the constant is 0.70 (`shotanalysis.h`), counts of settings domains that were two short, a batch translator said to cycle providers when it uses only the selected one, a firmware pin said to clear only on a newer version, `powerOff()` named where Android's `disable()` runs.

The surface-version changelog in `mcpserver.h` (1.4.0 to 1.32.0) was cut: git has it, and its one rule (the fingerprint cannot see response-shape changes) was kept. The "rationale in `maincontroller.h`" note above each `QML_ELEMENT` went, since the rule is in CLAUDE.md and `QML_GOTCHAS.md`.

Code fixed in passing, each found by the trim:

- `usbmanager.cpp`: the desktop probe timeout logged WARN on the premise that the port is DE1 hardware. A Half Decent Scale shares 0x55D3 and never answers `<+M>`, so it now logs DEBUG, as Android already did.
- `binarycodec.cpp`: `encodeU16P8` clamped to 256.0 and `encodeS32P16` to ±65536.0, one past what each type holds, so the cast at the bound was undefined. The bounds are now the types' maxima, and `tst_binarycodec`'s clamping test asserts them (red with the old bounds).
- `shothistorystorage.cpp`: `importDatabaseStatic` set `PRAGMA busy_timeout = 5000`, which Qt's driver already sets on every connection (`qsql_sqlite.cpp:751` and `:828`). Removed; behaviour unchanged.

For 7.2: `openspec/specs/profile-knowledge-base/spec.md:202` and `:211` cite `shotsummarizer.cpp:1290` and `:1302` by line, which no longer point at the prompt text; the spec cannot be edited by hand.

### Trim (task 2.12, `qml/`)

Done on branch `shrink-comments-qml`, 2026-12-14. One strict pass over every QML and JS file in `qml/` except `third_party/` and the generated `SettingsSearchEntries.js`, by the second-pass rule above, keeping labels on anonymous items. Comment-only lines in `qml/` went from 14,009 at the baseline to 7,065, and `qml/` from 120,762 lines to 111,518 (+4,288/−10,943 across 267 files).

| Area | Files | + / − |
|---|---|---|
| `qml/components` (outside `layout/`) | 163 | 1,788 / 4,416 |
| `qml/components/layout` | 50 | 438 / 1,243 |
| `qml/pages` (outside `settings/`) | 29 | 1,246 / 3,100 |
| `qml/pages/settings` | 19 | 353 / 971 |
| `main.qml`, `Theme.qml`, `AppShell.qml`, `webclient`, `simulator` | 6 | 463 / 1,213 |

Checks: the comment-stripped diff shows code changes only in the fixes below. Every issue number, QTBUG, Qt `file:line` citation, measurement and OpenSpec change name survives; the dropped number tokens each restated a value beside them. The citations into these files from `src/`, docs, tests and other QML files were re-pointed and checked; eleven Qt citations that were already wrong for 6.12.1 (`qquickflickable.cpp`, `axisrenderer.cpp`, `qquickitem.cpp`, `qwasmaccessibility.cpp`) now cite the 6.12.1 lines and name the release; quoted historical output (two runtime warnings, a v2.0.0 note, a review account in `check_log_markers.py`) keeps its old numbers, and `docs/UI_COMPLIANCE_AUDIT.md` is left as the dated audit it is. Qt Creator build clean with both QML lint gates, 202 of 202 tests, text checks pass.

More than 50 comments contradicted the code and were corrected or deleted. Typical: a ±200 window called 801 rows, right-axis traces said not to be series, `settings_network.cpp` named for the widget table in `layoutcatalog.cpp`, "Android only" on a path iOS also takes, a header naming a page the tab is not loaded by.

Two tests anchored their source scans on comments (`tst_sharedformcontrols`, `tst_customwidgethtml`), which made those comments load-bearing; they now anchor on code. `check_translated_richtext.py` took the first `text:` within 14 lines of a `textFormat:`, so with comments gone it read a neighbouring button's; it now reads the `text:` of the element that sets the format, ignoring children and siblings (positive controls: an unescaped string, and one with a sibling `Text` a line below, are both still caught). A reflowed comment in `Theme.qml` began with the word `qmllint` and was read as a directive by the Wasm lint gate; reworded. It was the same on `main`, unseen because that gate is stamped.

Code fixed in passing, each found by the trim:

- `main.qml` `goToScreensaver`: a refractometer error open when the screensaver started was re-queued without `isRefractometerError`, so after wake it was dropped when the DE1 was connected or shown under the DE1 title. The flag is now carried.
- `CustomEditorPopup.qml`: logged "Auto-saved sanitized content" when nothing is saved until Save. Reworded.
- Removed as dead: `ConversationOverlay.savedShot` (written, never read); the calibration tab's `_lagDep`/`_basketDep`/`_modelDep` trackers and unread `_profile`/`_scale` (every binding already reads the notifying `snapshot`); every `translationVersion` read beside a `translate()` call, 16 in 12 files; `IdlePage.scaleVirtualZero` (the Brew Settings dialog reads its own); an empty `StackView.onActivated` in `AutoFavoriteInfoPage`. The two in `SettingsLanguageTab` stay: they re-run `isRemoteLanguage()`, which is not a translation read.
- `SharedAppNavigation.qml`: the editor-type switch written out three times (opening, new draft, route restore) is one `editorPageFor()`.
- `FlipClockScreensaver.qml`: the "TEST: slowed down" label on `flipDuration: 800` was deleted; 800 ms is what has shipped since the screensaver was added, so the value stays.
- `contextsingletons_qml.h`: the USB call-site note named a settings-page handler that no longer reads the singleton; it now names the two reads that remain.

## Dead code (task 1.3)

Four inventories by Sonnet readers on 2026-12-10, kept whole in `survey/findings/dead-*.md`. Every C++ row was then re-checked here with `git grep -w` for the name (plus `set<Name>`, `<name>Changed` and `on<Name>` where they apply) over `src`, `qml`, `tests`, `tools`, `android`, `ios`, `resources`, `macos` and `scripts`, discounting comments and the declaring class's own files. Line counts are floors: members, includes and attached comments that would also go are mostly not counted.

| Class | Meaning | Rows | Lines | Status |
|---|---|---|---|---|
| Dead C++ reachable from QML (`Q_INVOKABLE`, slot, property, signal) | No use outside the declaring class | 96 | 843 | verified; 141 of 142 rows confirmed |
| Dead C++ internals | No use anywhere | 57 | 522 | verified |
| Dead C++ internals, uncertain | Unused log macros, constants, enum values | 5 | 63 | candidate; see notes |
| Dead QML and JS | No use in `qml`, `src`, `tests`, `tools` | 10 functions, 3 properties | 77 | verified for the six largest; no string dispatch found |
| Dead QML properties, uncertain | Script only | 21 | 22 | candidate |
| Settings and keys that change nothing | Stored or exposed, read by nothing | 9 | about 170 | candidate; needs approval, see below |
| Test-only C++ | Used by tests and nothing shipped | 120 | about 1,310 | classified; see below |
| **Removable without a decision** | | | **about 1,440** (1,534 removed, see below) | |

Largest dead rows:

| Location | What | Lines |
|---|---|---|
| `src/profile/profileanalyzer.cpp:268,281` | `convertToParamsMode`, `forceConvertToParams` | 121 |
| `src/history/shothistorystorage.h:196,221,241` | Three `request*ForBean*` invokables and their `*Ready` signals; the `load*Static` helpers stay | about 110 |
| `src/core/translationmanager.h` | `mergeGroupTranslation`, `isGroupSplit`, `deleteTranslation`, `getGroupedStrings`, `getUntranslatedStrings` | about 110 |
| `src/profile/profileimporter.h:66-67` | `importProfileFromUrl`, `importProfileWithName` | 83 |
| `src/core/grinderaliases.h:326` | `burrGeometry` | 52 |
| `src/history/shothistorystorage.cpp:4026` | `performDatabaseCopy` | 51 |
| `src/history/shothistorystorage.h:501` | `requestCreateBackup` and `backupFinished` | about 38 |
| `src/profile/profileconverter.h:51` | `detectDE1AppProfilesPath` | 33 |
| `src/screensaver/strangeattractorrenderer.h:100` | `hslToRgb` | 26 |
| `qml/components/library/LibraryItemCard.qml:140` | `resolveContent()` | 25 |
| `src/network/lastshotsnapshotlimits.h`, `layoutsnapshotlimits.h` | Headers nothing includes | 20 |
| `qml/components/SharedAppNavigation.qml:273` | `goToPressureEditor`, `goToFlowEditor`, `goToAdvancedEditor` | 15 |
| `qml/components/BrowserRouteHistory.js:495` | `sameStack`, `isStackPrefix` | 16 |

By subsystem, dead C++ lines: `src/core` 446, `src/profile` 283, `src/history` 257, `src/screensaver` 109, `src/controllers` 108, `src/network` 96, `src/ble` 48, others under 30 each.

No whole QML file is dead, no `.cpp` is missing from CMake, and there are no `#if 0` blocks or commented-out code runs of five lines or more.

Corrections made on re-check:

- `DE1Device::usbChargerOn` is used (`batterymanager.cpp:447`). Dropped.
- `compareScalars`, `uncoveredTclKeys`, `keysLostByRewrite` and `frameDiffReport` (154 lines) are called by `tools/profile_sync.cpp`, a built developer tool. Not dead.

Not yet settled (tasks 3.6 and 3.8):

- The 45 unused `*_TAGGED` and `*_STDERR` log macros look like deliberately symmetric families. Check `scripts/check_log_markers.py` before removing any.
- Seven unused `Theme.qml` properties: `Theme[name]` lookups exist (`main.qml:997`, `SettingsThemesTab.qml:276`), so a colour reached by string would not show in a search.
- 2,079 declarations share a name across classes (mostly `src/remote` and `src/webclient` mirrors) and 224 have names of five letters or fewer. Neither group was searched here; task 3.8 did, see "Removal (task 3.8)".
- Platform-guarded code was skipped, per the non-goals.

### Removal (tasks 3.1 and 3.2)

Done on branch `shrink-dead-code`, 2026-12-10: 1,534 lines net out of `src/` and `qml/` (1,449 and 85, across 120 files). Qt Creator build clean with the QML lint gate, 204 of 204 tests, and the build-free per-PR checks pass. A search for every name removed from C++ finds no reference left in QML, tests, tools, resources or platform code.

More went than the survey listed, because removing an uncalled function often left its own helpers, members, signals and includes with no user. The larger knock-ons: the `requestThumbnailCapture` signal with its handler in `main.qml`; `m_backupInProgress` and the `packageCreated` signal in the history storage; the browser-opening path in `DecentAccount`; the `flowRateShort` parameter of `MachineState::updateCachedFlowRates`.

Left in place. Task 3.4 takes the first row, 3.7 the last, and 3.6 the rest. The second table is what the merge audit of pull request 2338 added:

| Code | Why |
|---|---|
| `burrGeometry`, `translationNotice` | On the lost-hookup list; task 3.4 rules first |
| `AIManager::recentShotContextReady`, `MainController::simulatedShotSaved` | No listener, but each emit is the whole body of an `if`; removing them means restructuring |
| `SteamHealthTracker::m_lastSteamFlow`, `ScreensaverVideoManager::m_lastUpdatedUtc`, `WeatherManager::m_lastUpdate` | Write-only. The first is loaded from settings and the other two take the current time, so all three are plain removals the first pass skipped |
| `ScreensaverVideoManager::currentVideoChanged` | No listener now that the four `current*` properties are gone |
| `FirmwareAssetCache` sidecar meta: `m_meta`, `m_metaLoaded`, `loadMetaFromDisk`, `parseMeta` | Reads a file into a member nothing reads; wants its own look |
| `emitLegacyCompletionSignals` across `equipmentstorage` and `recipestorage` | About 60 sites; whether any legacy wrapper is still live was not checked |
| The medium-confidence rows: log macros, constants, enum values, `Theme.qml` properties | As noted above |
| `StorageHelper.copyFile` (Android, Java), `ios/SafariViewHelper` with `SettingsNetwork::dismissDiscussOverlay` and its call at `qml/main.qml:2913` | Their only callers were removed here, and the dismiss path now closes a view nothing can open. Not compiled on macOS, so not touched |

| Found by the audit | Why |
|---|---|
| `MainController::m_beanSearch` (task 3.11) | The only `UnifiedBeanSearchModel` instance. With its property gone nothing can read it, but it still runs: every bag change re-reads the inventory, flushes the shared link-probe queue and probes each bag's link. Removing it changes behaviour, so it has its own task |
| `ShotHistoryStorage::checkpoint()`, `ProfileAnalyzer::canConvertToParams()`, `ShotHistoryStorage::getDistinctGrinders()` and `getDistinctBeanTypes()` | Their only callers were removed here (the last was already uncalled) |
| `VisualizerUploader::uploadFailed` (7 emits) and `m_lastShotUrl` | No listener, same shape as the removed `uploadSuccess`; the member is now a local in all but name |
| The `"deactivate"` operation arm in `recipeservicesource.cpp` and its guard in `recipeservice.cpp` | `requestDeactivateRecipe` was its only sender |
| `PipeElbowGeometry` and `PipeCapGeometry` | Whole `QML_ELEMENT` classes no QML uses |
| `SettingsMcp::mcpApiKeyChanged`, `SettingsDye::m_dyeBasketSummary`, `EquipmentStorage::requestCreatePackageWithCompletion` | A signal with no emitter left, a member with no reader that still takes part in a change test, and a wrapper that only forwards |
| `MainController::m_frameWeightSkipSent`; `ShotTimingController::m_frameWeightSkipSent`, `m_targetWeight`, `setTargetWeight`, `TareState::Pending`; `FlowScale::tare()` and `reset()` | Only ever reset or written, never read; the last two have identical bodies |
| Unused includes and forward declarations: `settings_theme.cpp` (`QStandardPaths`, `QDir`), `translationmanager.cpp` (`<limits>`), `settings_network.cpp` and `profileimporter.h` (`QUrl`), `profileimporter.cpp` (`QStandardPaths`, the iOS `Foundation` import), `updateservicesource.h` (`class QThread`), `layoutservicesource.h` (`QMetaObject`) | Left by the removals |
| Comments that go with the rows above: `firmwareassetcache.h:29`, `shothistorystorage.h` "Internal wrappers", `unifiedbeansearchmodel.h:42` | Each becomes true or goes when its row is done |
| `ScreensaverVideoManager::onDownloadFinished` | A failed download is deleted with no log line. Not dead code: it needs one log line |
| `UnifiedBeanSearchModel::linkStateRank` and `bagIdInvariantHolds` | Public, called only inside `unifiedbeansearchmodel.cpp`; can be file-local. Found by the merge audit of pull request 2340. |
| The `UnifiedBeanSearchModel` class name | Static functions only since task 3.11, so no longer a model; a rename touches four files and `BEAN_BASE.md`. Found by the merge audit of pull request 2340. |
| The "http or https, with a host" URL check | Written four times: `isHttpUrl` (`beanbaseclient.cpp`), `validHttpUrl` (`beanuiservicesource.cpp:24`), `ExternalUrlOpener::isSafeExternalUrl` (`externalurlopener.cpp:63`, which adds no-userinfo and a length limit) and inline at `beansearchservicesource.cpp:231` (no host test). One shared function, with the stricter two composing it. Found by the merge audit of pull request 2343. |
| `BeanBaseClient::bagLinkRecovered` | A signal nothing in the app listens to: `BagLinkController` takes the recovered link from `bagLinkRecoveryFinished`. Two tests spy on it. Found while fixing the Bean Base client audit findings. |
| `BeanBaseClient`: three sites reported by the merge audits of pull request 2343 | The constructor's unused `Settings*` parameter, unverified. The `!m_linkStateByUrl.contains(next) && !m_linkStateInFlight.contains(next)` guard in `finishLinkStateProbe`'s drain loop: the second audit read every caller and found it unreachable, since only `probeLinkState` queues a URL and it returns first for one in flight, queued or known. The `OperationCanceledError && wasActive` branch in the search handler: unreachable by the same audit, since the only `abort()` callers are `readCapped` (handled above it) and the supersede (which detaches first); one leading `if (!wasActive) return;` replaces both conditionals. |
| `BeanBaseClient::setArchiveSnapshotHost`, `setVisualizerBaseUrl`, `setArchiveBaseUrl`, `setImageCacheDir` | Public, and only tests call them. They become private behind the `DECENZA_TESTING` friend. Found by the second merge audit of pull request 2343. |

Two removed functions, `SettingsNetwork::openDiscussUrl` and `ShotHistoryStorage::performDatabaseCopy`, had an iOS or Android branch inside them. A text search finds no caller on any platform, but neither removal has been compiled on iOS or Android.

One comment was wrong because of dead code: `existingShotIds` said the storage's ready flag "is genuinely false in the field" after a failed post-backup reopen. Only `performDatabaseCopy` cleared it, and nothing called that. The comment now says the flag is false until `initialize()` finishes.

### Removal (task 3.11)

Done on branch `remove-orphan-bean-search`, 2026-12-10: `MainController::m_beanSearch` and the instance half of `UnifiedBeanSearchModel` (15 functions, the list-model roles, properties, signals and QML registration). The class is now static functions only. One test went with it, `modelBagIdRoleExposesInventoryBagId`, which drove the removed `data()` roles; `tst_coffeebags.cpp:2852` still asserts the bag id through `mergeLanes`.

Behaviour change: a bag change no longer starts a hidden inventory read, list rebuild and link checks. Traced before building: the Change Beans search builds its own client per search and never read those answers. Only the MCP `bean_search` tool and the suggested-page check could, for a link identical to an inventory bag's. Not timed.

Checked: Qt Creator build clean, 204 of 204 tests. The live search's ordering code is untouched and covered by the four `orderByLinkState` tests in `tst_coffeebags` and by `tst_beansearchservice`. Not opened in the running app.

### Removal (task 3.6)

Done on branch `shrink-left-in-place`, 2026-12-11, from the two "Left in place" tables above. Each row was searched again over `src`, `qml`, `tests`, `tools`, `android`, `ios`, `resources` and `scripts` and read before it went.

Removed:

- The listener-less signals `recentShotContextReady`, `simulatedShotSaved`, `currentVideoChanged`, `bagLinkRecovered`, `uploadFailed` (seven emits) and `mcpApiKeyChanged` (no emitter; the property is now `CONSTANT`). `bagLinkRecovered`'s two tests now read `bagLinkRecoveryFinished`, and the repeat-recovery test asserts the cached answer it gives.
- Write-only state: `m_lastSteamFlow` with its stored `steam/lastTrackedFlow` key, `m_lastUpdatedUtc`, `WeatherManager::m_lastUpdate`, `m_lastShotUrl`, `m_dyeBasketSummary`, both `m_frameWeightSkipSent`, `ShotTimingController::m_targetWeight` with `setTargetWeight`, `TareState::Pending`.
- `FirmwareAssetCache`'s sidecar meta: `MetaJson`, `parseMeta`, `m_meta`, `m_metaLoaded`, `loadMetaFromDisk`, `metaPath`.
- Uncalled functions: `ShotHistoryStorage::checkpoint`, `getDistinctBeanTypes`, `getDistinctGrinders` (and with them `getDistinctValues` and its column allow-list, left serving one constant column), `RecipeStorage::requestArchived` with `archivedReady`, which only it emitted, the conversation-less `AIManager::requestRecentShotContext` wrapper (the overload that takes a conversation now carries the name), `ProfileAnalyzer::canConvertToParams`, `FlowScale::reset` (its one caller now calls the identical `tare`), the `requestCreatePackageImpl` forwarder, `PipeElbowGeometry` and `PipeCapGeometry`.
- The recipe service's `"deactivate"` operation arm and its guard.
- `BeanBaseClient`: the unused `Settings*` constructor parameter (61 call sites), and with it the same parameter on `NativeBeanSearchServiceSource` and its `BeanSearchQuery`, whose only use was passing it on (main.cpp and seven test sites); the drain-loop guard, and the search handler's two `wasActive` conditionals, now one early return.
- `linkStateRank` is file-local and `bagIdInvariantHolds` is inlined into its one assertion.
- Eleven file-local `*_INFO` macros nothing used, fourteen unread QML properties and seven `Theme.qml` properties. The two `Theme[name]` lookups take their names from `ThemeManagementService.activeColors` (`main.qml`) and `SettingsThemesTab.colorDefinitions`; neither holds any of the seven.
- `DECENZA_BLE_MSG_NOTIFY_SCHEDULED` was unused because eight scale drivers typed the message by hand, in four wordings. It went with the start-up delays in item 1 of 7.2, which left nothing to announce.
- `FirmwareAssetCache`: `clearCache` and `ensureCacheDir`, whose `AppDataLocation` default no path reached; the cache root is only ever a test override.
- The unused includes and forward declaration listed above, including the iOS-only `Foundation` import in `profileimporter.cpp`, which nothing in the file used.

Kept, with the reason:

| Code | Why |
|---|---|
| The 19 unused `*_TAGGED` and `*_STDERR` macros in six logging headers | `check_log_markers.py` finds helpers by naming pattern, so it does not need them, but each header's comment explains both suffixes. They go with task 2.1, which rewrites those comments. |
| `emitLegacyCompletionSignals` | Seven of the nine legacy wrappers have shipped callers (`MainController`, also on behalf of `RecipeWiringController`, the MCP recipe tools, and `SettingsDye`). Of the other two, `RecipeStorage::requestArchived` had no caller and is removed above; `EquipmentStorage::requestDeletePackage` is called only by tests: removed by task 3.5. |
| `MachineModel::DE1Plus`, `DE1Cafe` | Values the machine reports. |
| `MicronScale::Provenance::CommunityEstimate` | Part of community relative grind, which task 3.4 rules on. |
| `SettingsFirmwareTab.stateIdle` | One of a set mirroring an enum. |
| The `layout.sample.*` keys | Not orphaned: `LayoutEditorZone.qml` still reads five of them for the editor's sample text. |
| The four test-only `BeanBaseClient` setters | Task 3.5. |
| The hand-typed "Enabling notifications" line inside eight scale drivers' notify timers, each writing its delay three times | A duplication, not dead code: task 4.9, with the notify-enable watchdogs. |
| `ScreensaverVideoManager::onDownloadFinished`, the `UnifiedBeanSearchModel` rename, the four-copy URL check | A missing log line, a rename and a duplication: none is dead code. They stay in the table above. |

### Needs approval before removal

These are stored on users' devices, exposed over MCP, or part of a file format. Removing one changes something outside the source, so each is approved by name or left.

Task 3.3, decided 2026-12-11. The history of each was read first, to rule out a lost hookup: none is one.

| Setting | History | Decision |
|---|---|---|
| `visualizerExtendedMetadata` | Its UI gate went in `19eb3fa4e`, whose message records that the upload never checked it. | Removed. It leaves `settings_get`, `settings_set` and settings export and import; `McpSurfaceVersion` 1.30.0. |
| `colorGroups` | Added with the theme editor (`8ffdbe4c0`); nothing ever created or showed a group. | Removed, with the `groups` key of theme files and the `colorGroups` key of settings exports. |
| `skin` | In the first commit, for skins never built; its only reader, `skinPath`, went in #2338. | Removed. |
| `shotServerHostname` | Added with the web server (`0fb305d69`); nothing ever read it. | Removed. |
| `dyeShotDateTime` | The post-shot page moved to the saved shot's own time in `4f5785448`; the setting stayed, written after each save and never read. | Removed, with that write in `MainController`. |
| `webAuth/credentialId`, `webAuth/credentialPublicKey` | Keys of the passkey sign-in that `e5f8d5762` replaced with authenticator codes. | The clearing of both is removed. |
| `skinPath`, `dyeBasketSummary` | Not stored. | Removed earlier, in #2338 and #2346. |
| `communityRelativeGrind` | The switch of community relative grind, a feature built dark. It is not in settings export; the earlier note here said it was. | Removed in task 3.4 with the feature. |

Migration note: no migration. These stored keys stay on devices that hold them, and nothing reads them: `visualizer/extendedMetadata`, `theme/colorGroups`, `ui/skin`, `shotServer/hostname`, `dye/shotDateTime`, `webAuth/credentialId`, `webAuth/credentialPublicKey`. An older settings export or theme file that carries them imports without them. None had a translation key.

### Test-only code

Decided 2026-12-10: shipped code that only tests reach is removed, not kept. Code is tested through the interface the app uses; where a test needs to see inside a class, the project's pattern is a `friend` declaration under `DECENZA_TESTING` (`docs/CLAUDE_MD/TESTING.md`), which ships nothing.

About 1,310 lines in 120 rows. Each row is one of:

- **Only tested**: the tests assert on the function itself. The function and those tests go together.
- **Seam**: tests call it to stage or observe other, live code. The test moves to a public path or a `friend` and the seam goes. Where neither works, the row is recorded with the reason.

Classified 2026-12-10 by reading the calling tests; each row is in `survey/findings/test-only.md`.

| Class | Rows | Shipped lines | Test lines that go | What happens |
|---|---|---|---|---|
| Only tested | 36 | 781 | about 950 | Function and its tests removed |
| Mixed | 8 | 118 | about 330 to port | Own-result tests ported to the live path, then removed |
| Seam | 75 | 408 | 0 | Test moved to a public path or a `friend`, then removed; each row says whether a path exists |
| Dead after all | 1 | 2 | 0 | `ShotServer::clientConnected`, removed with the dead code |

Added by task 3.11: `CoffeeBagStorage::requestInventory()` and its `inventoryReady` signal lost their only shipped caller with the unreachable bean search model; its `inventoryFailed` signal never had a listener. `tst_coffeebags.cpp:796` and `:3319` still call them; the app reads inventory through `requestInventoryWithCompletion`. Classify and remove under task 3.5.

One whole test target goes: `tst_remotesteamgraphsnapshot`, with its `decenza_steamgraphtestlib` library and the 238-line `RemoteSteamGraphSnapshot` class.

### Removal (task 3.5, only-tested rows)

2026-12-12, in its own pull request. Of the 36 only-tested rows, 8 were already gone with earlier removals (`communityRelativeGrind`, `micronsFromLinear`, `linearFromMicrons`, `neighbourShotIdStatic`, `packageCreated`, `resolveLogDownloadUrl`, `shouldDeactivateOnVesselChange`, `supersedeOrEditGrinderStatic`). The other 28 were re-searched against `src/`, `qml/` and `tools/` and still had no caller; they are removed with the tests that asserted on them.

Removing them left four more with no caller, removed too: `ShotHistoryStorage::getDistinctGrinderSettings` (read only by the settings-for-grinder getter), `GraphPreferences::steamDefaults` (read only by `validateSteam`), `aes128::encryptBlock` (read only by `buildDoWriteFrame`; the DiFluid test now encrypts through `encryptCbc` under a zero IV) and `DE1Device::m_lastShotSettingsWriteMs` (written, never read). `packageUpdateFailed` had emits but no listener outside the test. The audit found two more with no shipped caller, removed in the same pull request: `BinaryCodec::decodeU24P0`, which the survey missed, and `RecipeProfileDisplay::temperatureText`, read only by the removed frozen-profile tests.

Two of the removed tests were also the only check on live code. Each is rewritten against the shipped path: the numeric grind-setting sort through `requestGrindContextForRequest`, and the `nameInUse` reason through `requestUpdatePackageWithCompletion`.

The spec wording that still named `ShotSummarizer::buildHistoryContext` and `AIManager::buildRecentShotContext` was removed by its own change, `drop-history-prose-requirement` (#2399).

That left `ShotSummarizer::RenderMode::HistoryBlock` with no shipped caller: only `buildHistoryContext` had passed it. The enum goes in its own pull request with its two tests, and `renderShotAnalysisProse` folds into `buildShotAnalysisProse`, the one mode it still served. The mixed and seam rows are the next pull requests of this task.

### Removal (task 3.5, mixed rows)

2026-12-12, in its own pull request. `persistYieldSpecToBag` had already gone under task 3.4. The other seven were re-searched against `src/`, `qml/` and `tools/` and still had no shipped caller. Each test that asserted its own result was moved to the path the app uses before the function went:

| Removed | Tests now go through |
|---|---|
| `ShotHistoryStorage::autoFavoritesReady`, and `autoFavoriteGroupDetailsReady`, the same legacy branch for details | The request-correlated `autoFavoritesRequestReady` and `autoFavoriteGroupDetailsRequestReady`; `requestId` is now required |
| `BinaryCodec::decodeU8P4`, `decodeU8P1`, `decodeU10P0` | The encoders' exact bytes; the frame fidelity tests decode inline |
| `ShotHistoryStorage::grindStepForGrinder`, `grindRpmStepForGrinder`, and their log narration (`reportGrindStep`), which only they called | `requestGrindContextForRequest`, which the grind picker uses |
| `SettingsDye::stepGrinderSetting` | `stepGrinderSettingRange` with a one-row window |

The grind-step getters were named by the `grind-step-derivation` spec, which also required a thin history to report `0`; only the getters did. The spec change `grind-step-from-grind-context` rides in the same pull request and states the fallback the picker ships: the pooled history, then `1.0`, and `50` for RPM. `grinderWideRpms` lost its `queryOk` parameter, which nothing read once the getters went.

### Removal (task 3.5, seam rows)

Re-checked 2026-12-12 against `main`. Of the 75 seam rows, two were already gone (`autoFavoriteGroupDetailsReady`, `bagLinkRecovered`), and nine are declared inside `#ifdef DECENZA_TESTING` and do not ship: `estimatedIntervalMsForTesting`, `installForTesting`, `resetTestSessionIndexRebuildCount`, `testSessionIndexRebuildCount`, `setIdleDelayForTesting`, `setStartTimeoutForTesting`, `setSteamPurgeSecondsForTesting`, `setTextDocumentForTesting` and `setWallClock`. The other 64 go in pull requests grouped by area.

**Steam editor and pitcher presets.** The app reaches `SteamPageEditor` only through `SteamServiceSource`, which validates a request and calls `dispatch()`. No QML or C++ called the editor's invokable operations, so all of them go, not only the seven the survey listed. That is `newRequestId`, the eleven operations and `submit`. Its tests validate and dispatch the same way the service does. With them gone nothing in QML reads the editor, so it is no longer registered with QML and `MainController` no longer exposes it as a property. Its `errorMessage` property had no reader at all, and only the test read `busy`; the test now reads `m_busy` as a friend. `SettingsBrew::addSteamPitcherPreset` and `moveSteamPitcherPreset` wrapped `tryAddSteamPitcherPreset` and `tryMoveSteamPitcherPreset`; the tests call those directly.

**Firmware updater and simulator timing.** `FirmwareUpdater`'s six timing setters, `FirmwareFlashSimulator::setAckDelayMs` and `FirmwareAssetCache::setCacheRoot` existed only so `tst_FirmwareUpdater` could shorten waits and use a synthetic image; the test, a friend of all three classes, sets the fields. The chunk pump now passes its interval to `start()`, so a value set after construction still applies. Found in passing: `FirmwareAssetCache::setNetworkManager` stored a manager nothing read, a leftover from when the cache downloaded firmware. It goes, with its members, the destructor that freed it and the call in `MainController`.

**Network clients, history and AI.** The test-only setters on `BeanBaseClient` (archive host, Visualizer and archive base URLs, image cache), `ShotUploads` (batch spacing, retry delay, the public `findMissing` wrapper), `WebDebugLogger::getAllLines`, `McpServer::resourceRegistry`, `McpRateWindow::trackedKeyCount`, `RemoteSessionBackend::setBootstrapIdentity`, `ShotHistoryStorage::requestShotsFiltered` with its `shotsFilteredReady` signal and view-wide serial, `shotWaterResultUpdateFinished`, `AIConversation::shotIdForTurn` and `structuredNextForLastAssistantTurn`, and `AIManager::switchConversation` are gone. The tests, as friends, set or read the fields; the history tests use the correlated `requestShotsFilteredForRequest` the app already uses; the web-client tests export the session identity the backend reads at construction. `MulticastLock::holderCount` and `ProfileShapeIndex::resetForTesting` stay, compiled only under `DECENZA_TESTING`: one is a free function over file-static state, the other drops a process-wide cache.

**Device, machine and settings.** The last group of seam rows. Accessors that only tests read are gone, and the tests, as friends, read the fields: `DE1Device`'s five commanded ShotSettings values and pending-write count, `BlePriorityDetector::backoffTriggered` and `de1FaultCount`, `SteamStopState::purgeRequested`, `RecipeSelectionModel::pendingStart`, `ProfileManager::latchedFlowCalibration`, `ProfileService::cachedProfileByFilename`, `Profile::hasProfileParams`, `TranslationManager::getAiTranslation` and `getAllStrings`. Others had a live path to use instead: `RecipeWaterState::drinking` (`drinkOperation()`), `SettingsApp::getFavoriteProfile` (`favoriteProfiles()`), `Profile::flowProfileHoldTime` and `flowProfileDeclineTime` (the profile JSON), `SettingsCalibration::allPerProfileSawHistory` and `sawPendingBatch`, and `SettingsNetwork::hasItemType` (the layout JSON). Signals nothing connected went too: `MachineState::targetVolumeReached` (tests read `wasVolumeStopped()`), `ShotDataModel::graphDataCorrected`, and `EquipmentService::grindAnchorCleared` (a failed clear still reaches `operationFailed`). `RemoteTranslationManager`'s `catalogReady` and `catalogStatus` properties had no QML reader, and the status string was written and never read, so it goes with its signal. `TranslationManager::setTranslation`, a per-key edit the app has no UI for, moves to a test helper that stages a user override; the app edits by fallback text through `setGroupTranslation`.

**Legacy storage reads.** The last rows of the task: `EquipmentStorage::requestDeletePackage` (row in "Left in place" above) and `CoffeeBagStorage::requestInventory` (added by task 3.11). Reading them turned up the rest of the same family. Every app caller of the bag and equipment storages goes through the `…WithCompletion` methods, so these broadcast wrappers had no shipped caller: `CoffeeBagStorage::requestInventory`, `requestFinishedBags` and `requestFinishedBagCount`, and `EquipmentStorage::requestInventory`, `requestArchived`, `requestRestorePackage`, `requestMarkRemoved` and `requestDeletePackage`. They go, along with the signals that only those wrappers emitted: `inventoryReady`, `inventoryFailed`, `finishedBagsReady`, `finishedBagsFailed` and `finishedBagCountReady` on the bag storage, and `inventoryReady`, `inventoryFailed`, `archivedReady`, `archivedFailed` and `packageDeleted` on the equipment storage. `BagService`, `EquipmentService` and `RecipeService` have signals with the same names, which QML uses; those stay. `EquipmentStorage::packageFailed` had no listener outside the tests and goes too. `requestPackage` stays for `SettingsDye`, which listens only for `packageReady`.

One listener goes with them. `NativeShotReviewActionSource` connected `packageDeleted` to clear a carry-forward that names the deleted package, but only the test-only wrapper emitted that signal. The app deletes through `EquipmentUiOperations`, so the listener never ran. Nothing changes for users.

The tests now read through the completion paths. The open-failure test checks that `packageReady` stays silent when the database fails to open, and it went red when the guard was removed.

Not in this group: the 154 lines that `tools/profile_sync.cpp` calls. A built developer tool is a real caller.

### Removal (task 3.8)

Done on branch `shrink-shared-names`, 2026-12-13. A script parsed every class-scoped declaration in `src/*.h` and kept those whose name is declared in more than one class or has five letters or fewer: 2,815 declarations over 838 names, more than the survey's 2,303 because it also counts signals and slots. An occurrence counted as a use only where the class is visible: its own files, any file that includes its header directly or through other headers, and QML or JS for signals, slots and properties. That left 21 declarations. Each was read, and the ones removed were confirmed with Qt Creator's reference search.

Removed:

- `DecentScale::setLed` and `DecentScaleWifi::setLed`. Nothing sets the scale's LED; the Wi-Fi one's test goes with it.
- `SettingsCalibration::getExpectedDrip`. The live threshold is `WeightProcessor::getExpectedDrip` and learning feedback uses `getExpectedDripFor`; the three comments that named it now name those.
- `StrangeAttractorRenderer::project`. The render tick does its own projection inline.
- `RecipeContextService::finishHistory`, declared and never defined.
- `SteamUiState`, both files, with `tst_steamuistate`. Neither the app nor the web client used it. `hostsessiontestfixture.h` borrowed three of its fields for the session snapshot and now declares those three itself.
- `CommunitySettingsClient::setBaseUrl` and its override member, used only by tests. The tests set `communityApiBaseUrl`, which the client already reads and resets on.

Kept, with the reason:

| Code | Why |
|---|---|
| `publishedNode()` on `AISettingsService`, `FlowCalibrationService`, `GHCSimulatorService`, `SensorCalibrationService` | Uncalled, but task 4.7 replaces every service's slot, setter and getter with one shared slot. |
| `logMessage` on `USBManager`, `UsbScaleManager` and `WifiScaleDiscovery` | `DECENZA_SUBSYS_LOG` (`logtags.h`) emits it, with nothing connected. Dropping it means moving those classes to the stderr-only macros, which is a logging change. |
| `setClockForTesting`, `evaluateForTesting` on `PreparationController` and `SteamAutoFlushController` | Compiled only under `DECENZA_TESTING`. |
| The static `create()` on QML singleton wrappers, `DeferralState::record`, `DE1Simulator::startClean`, the web-client mirror signals | Called by the QML engine, by the arbiter, by `DE1Device`, and by `remotemachineuisource.cpp`'s generic notify emit. |

460 lines deleted and 47 added across 23 files. Qt Creator build clean, 202 of 202 tests.

Not covered: the visibility rule counts any occurrence of a name in a file that can see the class. A dead member whose name is also called on another class in that same file is not found. Closing that would take a reference search for each of the 2,815 declarations, which was not done.

### Possibly a lost hookup, not dead code

Tested or documented as a feature, called by nothing shipped. Task 3.4 rules on each: a bug to fix, or dead code to remove. None of these is in the dead-code pull request.

| Code | Why it looks lost |
|---|---|
| `RecipeWiringController::shouldDeactivateOnVesselChange` | Its pitcher sibling is called at `maincontroller.cpp:1849`; the vessel one is not, so a vessel swap never deactivates a recipe. |
| `SettingsDye::persistYieldSpecToBag` | Comments at `maincontroller.cpp:647` and `settings_dye.cpp:586` say the Update Bag write goes through it. Nothing calls it. |
| `SettingsConnectionsService::resolveLogDownloadUrl` | A validator that rejects off-origin and arbitrary paths, with no caller. |
| `ShotHistoryStorage::neighbourShotIdStatic` | Tested as the web page's Newer and Older ordering; the shipped page uses something else. |
| `EquipmentStorage::supersedeOrEditGrinderStatic` | 330 lines of tests and no shipped caller. |
| `GrinderAliases::burrGeometry` | `docs/CLAUDE_MD/AI_ADVISOR.md:856` says the advisor prompt gets burr geometry from it. Nothing called it. |
| `TranslationManager::translationNotice` | Emitted so a clean stop would not show in error styling. Nothing listened, so it shows as an error. |
| Community relative grind: `communityRelativeGrind`, `micronsFromLinear`, `linearFromMicrons`, `MicronScale` | A feature built dark and never read. |
| `BeanBaseClient::cancelQueuedLinkProbes` | Meant to drop a superseded search's queued link checks so they do not hold up the current one. Its only caller was the unreachable model removed under task 3.11. The live search builds a client per search (`beansearchservicesource.cpp:40`), so it has no shared queue to cancel. Found while doing 3.11. |
| `BeanBaseClient`'s session link cache (`m_linkStateByUrl`) | Comments at `beanbaseclient.cpp:1211`, `mcptools_beansearch.cpp:235`, four in `beanbaseclient.h` ("per session") and `BEAN_BASE.md` ("probed once per session") describe one cache per session that stops a repeated search re-checking links. The cache is per client and the Change Beans search builds a new client per search, so each search checks every linked row again and republishes the list once per answer. Read from the source, not measured. Found while doing 3.11. |
| `MainController::loadShotWithMetadata(shotId, doseOverride)` | Its comment says the dose override makes a loaded shot match the auto-favorite card. Nothing calls it, and `AutoFavoritesPage.qml:458` loads through `HistoryService` with no dose. Found by the audit of pull request 2338. |

#### Rulings (task 3.4, 2026-12-12)

Each row traced to what the app does today. Nine are dead code, removed in one pull request with their tests; one is a bug, fixed in its own; one stays for that fix.

| Code | Verdict | What the app does instead |
|---|---|---|
| `shouldDeactivateOnVesselChange` | Dead | A different vessel deactivates the recipe through `RecipeWaterController::selectVessel` (`maincontroller.cpp:241`), since `24e63c8f7` (2026-11-03). The row's "never deactivates" was wrong. |
| `persistYieldSpecToBag` | Dead | Update Bag writes through `BagService.requestUpdateBag` since #2075 (2026-10-23), which clamps at `bagservicesource.cpp:473`. The clamp cases moved to `tst_bagservice`; two tests that used it to stage a bag spec now use a `DECENZA_TESTING` friend. |
| `resolveLogDownloadUrl` | Dead, with the whole `requestSystemLogDownload` operation | Share Log saves a file since #2079 (2026-10-24). The native share branch, `BLEManager::shareSystemLog` and `FileShare` (201 lines, no other caller) went too. The Android `FileProvider` is now unused; it goes under 3.7, which has the Android build. |
| `neighbourShotIdStatic` | Dead | Its caller left with the legacy web page in #2194 (2026-11-09). |
| `supersedeOrEditGrinderStatic` | Dead wrapper | Its test calls moved to `supersedeOrEditStatic` through a test helper, keeping their coverage of the live engine. Two that only checked the wrapper went. |
| `burrGeometry` | Dead | Removed from the prompt on purpose in #1030 (2026-05-01). The advisor gets the burrs as written. `GrinderEntry::burrSizeMm`, read only by it, went too. |
| `translationNotice` | Dead | The row's premise was wrong: a clean stop is not shown as an error, because `languageservice.cpp:286` skips the `cancelled` reason. |
| Community relative grind | Dead | Built off in #2066 (2026-10-23) with no micron data and never read. The `visualizer/communityRelativeGrind` key stays orphaned; it was never exported. |
| `loadShotWithMetadata(shotId, doseOverride)` | Dead | The live load is `loadShotWithMetadataForRequest`; the dose override was always 0. |
| `cancelQueuedLinkProbes` | Kept | Dead today, but the link-cache fix puts probes back on the shared client, whose queue it cancels. |
| Session link cache | Bug | A regression against `change-beans-dialog` ("cached per URL for the session") since #2075: each search re-checks every linked row. Fixed in pull request 2351. |

Found by the merge audit of pull request 2350: `/api/debug/file/zip` had no caller left in this repo, DecenzaPocket or decaid; its last was the removed `requestSystemLogDownload` branch, and Save log ZIP goes through the system log service. Removal approved 2026-12-12 and done in its own pull request, with ShotServer's memory-monitor hookup, which only that route read.

## Edge cases (task 1.5)

Four inventories, made by Sonnet readers on 2026-12-10 and kept whole in `survey/findings/`. Line counts are their estimates, about ±15%. A row is `candidate` until its evidence has been re-read; the ones re-read so far say so.

Classes are from design.md decision 5, plus **specified**: an `openspec/specs/` requirement demands the behaviour, so it is out of scope here.

| Family | Inventory | Code lines | Result |
|---|---|---|---|
| Self-declared defensive sites | 108 comment hits: 58 not guards, 7 evidenced, 35 improbable guards, 2 unreachable | 180 improbable, 8 unreachable | Small. Goes to approval as one list. |
| Retry and recovery | 43 mechanisms: 22 specified, 7 evidenced, 14 improbable, 0 unreachable | 2,245 specified, 510 evidenced, 797 improbable | Over half is required by specs. The removable part is repeated shapes. |
| Stale and generation guards | 26 mechanisms in about 24 classes | 240 evidenced by tests, 245 improbable | One hand-written counter shape; a shared token would roughly halve 485 lines. |
| `QPointer` in `src/remote` | 545 lines, four repeated idioms | about 1,200 across idioms A, B and D | The largest edge-case finding. See below. |
| One-shot timers | 199: 46 timeouts, 19 periodic, 18 deferrals, 16 auto-dismiss, 52 other, 38 delay guards, 10 debounces | about 300 in delay guards and debounces | A rule-conformance list. Replacing a timer with an event rarely removes lines, so only the redundant sends below are candidates here (5.2); the rest goes to the maintainer under 7.2. |

### `QPointer` idioms in `src/remote`

| Idiom | Sites | Can the target die first? | Class | Status |
|---|---|---|---|---|
| A. Host source holds `QPointer<Domain>` and null-checks it at the top of each handler | 159 members in 41 files, about 680 check lines | No. The sources are locals in `main()` at `main.cpp:2222-2411`, declared after `Settings` (1150), `DE1Device` (1251), `MachineState` (1269), `MainController` (1279) and `AIManager` (1854), so they are destroyed first. The checks are exercised only by tests that pass `nullptr` (44 sites). | Unreachable in production | Declaration order re-read. Removal means references in place of pointers and reworking those tests. |
| A, exception | 6 members holding `NativeImportServiceSource` | Yes. It is declared at `main.cpp:2383`, after its holders. | Evidenced | Keep |
| B. `QPointer<Self> guard(this)` re-checked after each emit | 163-193 declarations, about 290 use lines | Only if a connected slot deletes the service or rebinds it during the emit. Tests that drive this are synthetic re-entrancy tests. | Improbable | Candidate. Several sites re-check with nothing between that could re-enter. |
| C. Replica snapshot compared after a call that can re-enter | 33 sites | Yes. Replicas are swapped on reconnect. | Evidenced | Keep; shares a shape with B |
| D. File-static `s_publishedNode` with its setter and getter, copied per service | 30 files, about 250 lines | Not a lifetime question | Duplication | File count re-read. One shared slot replaces 30 copies. |

### Retry and recovery: what is not specified

Repeated shapes, each a duplication candidate that keeps behaviour:

| Shape | Copies | Where |
|---|---|---|
| Reconnect ladder with a 5/30/60 s ramp and an attempt counter | 3 | `main.cpp`: DE1, scale, refractometer. Scale and refractometer share `reconnectDelays` (`main.cpp:2650`); the DE1 has its own. |
| Exponential backoff with a capped shift | 4 | `mqttclient.h:244`, `relayclient.cpp:180`, `profilemanager.cpp:224`, `aiprovider.cpp:136` |
| Watchdog that re-issues the notify enable N times, then disconnects | 4 | Decent Scale (cites #1519), Eclair, Varia Aku, Acaia ident |
| 429 retry with a fixed delay | 3 | `translationmanager.cpp` near 1074, 1370, 1864 |
| Transient upload retry | 2 | `ShotUploads` helper; `visualizerimporter` hand-copies it |
| SQLite lock retry | 3 shapes | `DbWriteTxn::begin`, the shot-save loop, reopen-once |

Improbable mechanisms, largest first. None cites a field log, issue or reproduction.

| Mechanism | Code lines |
|---|---|
| Translation API 429 retries | 131 |
| Relay WebSocket reconnect backoff | 93 |
| SQLite lock retries | 88 |
| Post-shot-review metadata full-state resave | 67 |
| Acaia ident and config init retry | 54 |
| Atomheart Eclair weight watchdog | 50 |
| Varia Aku weight watchdog | 50 |
| AI provider HTTP retry | 46 |
| Visualizer: 404 relink (42), history-import download retry (33) | 75 |
| Update download Content-Length retry | 41 |
| DE1 service-discovery retry | 40 |
| Remote access listener reaper and rebind | 39 |
| Deferred wake owed to connect | 23 |

Three were named as worth a caller-by-caller read to test for unreachable: the DE1 service-discovery retry, the Acaia ident retry and the deferred wake (task 5.1).

Stacked retries, recorded because a lower layer may make an upper one redundant (task 5.5):

- Five mechanisms act on "DE1 will not connect": service-discovery retry, the 35 s connect watchdog, the zombie-link check, the reconnect ladder, and wedge or binder-death recovery.
- The GATT write retry sits under the MMR read retry, the profile-upload retry, the ShotSettings drift resend and the charger resend.
- The AI provider's automatic retry sits under the user's retry, which restarts it.
- Each SQLite lock retry can itself wait the full 5 s `busy_timeout`.

### Self-declared defensive sites

Unreachable (both small, both read):

| Location | What it guards | Evidence | Code lines |
|---|---|---|---|
| `src/ble/de1device.cpp:526` | `setSimulationMode(true)` on a build with no simulator | The only caller is `main.cpp:1263`, fed by a getter that is hard-false without `DECENZA_SIMULATOR`. Machine-facing. | 7 |
| `src/ble/blemanager.h:253` | Empty `kind` in the scale latch | The reader found every production caller passing a non-empty literal. Callers not yet re-read. | 1 |

Improbable, four code lines or more. The full list of 35, with what each would take to occur, is in `survey/findings/defensive-sites.md`.

| Location | What it guards | Evidence cited | Machine-facing | Code lines |
|---|---|---|---|---|
| `qtscalebletransport.{h,cpp}` `isLinkReady()` | Write, read or notify into a torn-down controller | iOS crashes #1400 and #1405 in a sibling transport; "no Android/desktop crash report yet" | No | 35 |
| `updatechecker.cpp:1230` and `:1289` | Stale APK left when a later check finds no update | None. The two blocks are identical, re-read. | No | 24 |
| `visualizershotlist.h` page ceiling | More than 5,000 shots in one window | None; the header calls it belt-and-braces | No | 20 |
| `translationmanager.cpp:3150` | Cancel called re-entrantly from a progress signal | The comment says it was never a fixed defect | No | 10 |
| `profilesavehelper.cpp:373` | Null controller | None | No | 9 |
| `machinestate.cpp:900` | Machine skipped preheating | None | Scale only | 8 |
| `firmwareupdater.cpp:362` | Leaving the flash state by an unknown route | None | Yes | 8 |
| `databasebackupmanager.cpp:546` | Worker finished without a result | None | No | 7 |
| `shotserver.cpp:578` | Socket closed while state reads Connected | #1295 looked and did not observe it | No | 7 |
| `main.qml:220` | Reboot dialog left open | None | No | 6 |
| `maincontroller.cpp:3011` | Disconnect between a check and a resend | The comment says it cannot change | Yes | 5 |
| `decentscale.cpp:476` | Firmware version changes mid-connect | None | No | 5 |
| `shotserver.cpp:441`, `mcptools_scale.cpp:36`, `usbscalemanager.h:166` | Leftover map entries; null scale; missed hotplug broadcast | None | No | 4 each |

### Redundant sends from the timer inventory

Each sends a command again on a timer in case the first was dropped. None cites a log.

| Location | What |
|---|---|
| `bookooscale.cpp:124` | Second notify enable at 500 ms |
| `decentscale.cpp:250` | LCD wake again at 500 ms |
| `acaiascale.cpp:557` and `:562` | Tare sent three times |

### Caller reads (task 5.1, 2026-12-13)

| Row | Read | Result |
|---|---|---|
| Empty `kind` in `ScaleSkipHighLatch::set` (`blemanager.h:255`) | All three callers pass non-empty literals: `"seed:sdk<N>"` (`blemanager.cpp:696`), `"de1-fault-cluster"` and `"scale-feed-stall"` (`qtscalebletransport.cpp:580`, `:619`). `rehydrate()` keeps its own fallback, which guards persisted input. | Unreachable |
| DE1 service-discovery retry (`bletransport.cpp:111-136`, `:714-736`) | Reachable: an Android GATT cache can return a service list without the DE1 service. The reconnect ladder above it retries the same failure 5 s later (task 5.5). | Improbable, and redundant with the ladder |
| Acaia ident retry (`acaiascale.cpp:230-284`) | This loop is the handshake itself: ident is resent until the scale answers, as de1app does. | Keep. Not a defensive retry |
| Deferred wake (`de1device.cpp:1806-1829`) | Reached whenever a wake arrives while the DE1 is disconnected: auto-wake, MQTT, REST and a screensaver tap. | Keep. A live path |

### Stacked retries (task 5.5, 2026-12-13)

- DE1 connect: the service-discovery retry is redundant with the reconnect ladder, so it joins the 5.2 list. The connect watchdog, zombie check, wedge recovery and binder-death recovery are each specified.
- DE1 write path: no layer is redundant. The GATT retry covers a dropped write. The MMR read retry, upload retry, drift resend and charger resend each cover a write that landed with no effect, which the GATT layer cannot see.
- AI provider: the user's retry does not make the automatic one redundant. Rate-limit and overloaded replies are routine, and without the automatic retry each one becomes an error the user has to tap through.
- SQLite: `busy_timeout` absorbs ordinary contention, so the extra attempts in `DbWriteTxn::begin`, the shot-save commit and the reopen only matter for a writer held past 5 s. Kept anyway: the shot-save path's failure loses a shot.

### Improbable list for approval (task 5.2, 2026-12-13)

Recommended for removal, about 340 lines:

| # | Item | Lines | What removing it changes |
|---|---|---|---|
| 1 | `de1device.cpp:526` simulator guard on a non-simulator build | 7 | Nothing reachable; three callers above it already refuse |
| 2 | `blemanager.h:255` empty-kind fallback in `set()` | 1 | Nothing reachable |
| 3 | DE1 service-discovery retry | 40 | A missing DE1 service ends the attempt and the ladder retries 5 s later, instead of an inner retry 2 s later |
| 4 | Translation 429 retries, three copies | 131 | A rate-limited translation request fails at once and the user retries |
| 5 | Update download Content-Length refetch | 41 | When the CDN omits the header, the download runs with an indeterminate progress bar instead of refetching up to 10 times |
| 6 | Visualizer 5,000-shot page ceiling | 20 | A larger window keeps paging instead of failing with a message |
| 7 | `translationmanager.cpp:3150` re-entrant cancel branch | 10 | A cancel from inside a progress handler would report the wrong outcome |
| 8 | `profilesavehelper.cpp:373` null controller | 9 | Nothing reachable; both callers pass a live controller |
| 9 | `databasebackupmanager.cpp:546` worker finished without a result | 7 | A worker that threw would leave the backup flag set until restart |
| 10 | `shotserver.cpp:578` socket closed while Connected | 7 | A Qt read warning if it ever happens; #1295 looked and did not see it |
| 11 | `main.qml:220` reboot dialog close on state change | 6 | Nothing: every writer of the flag already emits its change |
| 12 | `maincontroller.cpp:3011` connected check before resend | 5 | A resend to a disconnected DE1 is dropped by the transport instead |
| 13 | `decentscale.cpp:476` firmware changes mid-connect | 5 | One warning line that cannot occur on a live scale |
| 14 | `shotserver.cpp:441` leftover map clears | 4 | Stale entries only if a socket skipped retirement |
| 15 | Bookoo notify re-enable at 500 ms | 6 | One enable at connect, as de1app and Decaid do |
| 16 | `QPointer<Self>` re-checks with nothing between that could re-enter (guards.md, part 3) | ~30 | Nothing; each repeats a check the line above made |
| 17 | `firmwareflashsimulator.h` generation counter | 8 | Simulator only |

Recommended to keep:

| Item | Lines | Why |
|---|---|---|
| Relay WebSocket reconnect | 93 | A dropped connection is routine; without it remote access is dead until restart |
| Remote access listener rebind | 39 | Same: tablets change networks |
| AI provider HTTP retry | 46 | Rate-limit and overloaded replies are routine |
| Visualizer 404 relink | 42 | Users delete shots on Visualizer |
| Post-shot-review metadata resave | 67 | Protects the user's edits after a failed save |
| SQLite lock retries | 88 | A failure loses a shot |
| Acaia ident retry, Acaia triple tare | 54, 10 | The handshake; the triple tare fixed a reported Lunar tare (`e0b338e8a`) |
| Decent Scale LCD resend | 6 | de1app sends it twice |
| Eclair and Varia Aku watchdogs | 100 | The Decent Scale's identical watchdog fixed a field report (#1519); fold the three into one in 4.9 |
| Visualizer import download retry | 33 | Fold into the shared upload retry in 4.9 |
| `qtscalebletransport` `isLinkReady()` | 35 | The crash class it guards was seen on iOS |
| `machinestate.cpp:900`, `firmwareupdater.cpp:362` | 16 | Machine-facing |
| `updatechecker.cpp` stale-APK blocks | 24 | Without them a pulled release could still be offered for install; deduplicated in 4.10 |
| `mcptools_scale.cpp:36` null scale, `usbscalemanager.h:166` fallback poll | 8 | A crash on null; OEM Android drops hotplug broadcasts |
| Improbable generation guards | 245 | 4.8 replaces the hand-written counters with one token, keeping behaviour |

Declined as not worth a change: the 20 sites of 1 to 3 lines in `survey/findings/defensive-sites.md`. Together they are about 20 lines; each still needs its own reading and review.

Answers (maintainer, 2026-12-13): approved as recommended. All 17 removals, every keep and the decline.

### Removal (task 5.3, 2026-12-13)

Done in one pull request: the approved items fit one review, so 4.9 stays a pull request of its own.

- Removed as listed: items 1 to 5, 7, 8, 10 to 15. Item 4 also took `retryStatus` and the language page's "retrying" popup, which only that retry wrote.
- Item 6 was smaller than surveyed: `processPage()`'s ceiling also bounds the uploader's upload-history walk, and the shot sync keeps its own page cap. Only the importer's use was removed, about 8 lines.
- Item 9 was already gone: the backup result callback owns its flag. The restore counterpart (`databasebackupmanager.cpp:1016`) was not on the list and stays.
- Item 16 held only where nothing between the checks can run user code: `equipmentservicesource.cpp`'s null `m_operations`, and the inner `!guard` in the `comparisonservice`, `calibrationservice` and `maintenanceservice` lambdas, whose context object already drops the call (`qobject.cpp:213`, `qmetaobject.cpp:1727` in Qt's source). The `steamservice` and `beansearchservice` re-checks follow setters that emit to QML, so they stay. `decentscalewifi.cpp:391` is a cross-thread post and stays.
- Item 17 did not hold: the generation stops an acknowledgement still pending after a cancel from landing, so the simulated flash would otherwise append and complete a chunk the updater dropped. Kept.
- Tests: removed the two that asserted removed behaviour (`emptyKindIsSalvagedToUnknownNotBlank`, `decentFirmwareVersionChangeWarns`).
- Net: `src` and `qml` +38/−467, `tests` +2/−35. Build clean; full suite 202/202.

### Shared published node (task 4.7, 2026-12-13)

- The survey counted 30 copies. There were 42: twelve more services held the same slot under their own names (`s_node`, `s_historyNode`, `s_comparisonNode` and so on). Every one was set to the same `sharedServiceHost` in `main.cpp`.
- `RemoteService` now holds the one slot, with static `setPublishedNode()` and `publishedNode()`. `main.cpp` sets it once, in place of 42 calls; the QML foreign wrappers and the tests call the base.
- No test relied on two services holding different published nodes at once. The one that set two services set both to the same host.
- Net: `src` +81/−436, `tests` +150/−151 (the test calls renamed, two duplicate calls dropped). Build clean; full suite 202/202.

### Host-source references (task 5.4, 2026-12-13)

- 95 domain members became references across 32 host sources, with their null checks, their `destroyed` handlers and the "unavailable" replies only those reached. Each source's constructor takes a reference for them, so `main.cpp` and the tests pass objects.
- The survey's premise held for these: `main()` declares every pointee before the sources (Settings at 1150, DE1Device at 1251, the rest before 2210), and `MainController` creates each member its getters return unconditionally in its constructor.
- The same reasoning removed, in the files this touched, the guards on objects that always exist: `Settings` sub-objects, the `MainController` getters other than the setter-filled `aiManager()`, and `main.cpp`'s eight `shotServer()` and five `mqttClient()` checks.
- Kept as pointers, each for a stated reason:
  - Tests pass `nullptr` (17 members), e.g. `ShotHistoryStorage` in the history, recipe-context and equipment tests, `MachineState` and `ProfileManager` in the live-graph test, `m_calibration` by its defaulted parameter. Making them references would link heavy dependencies into those test targets for a few checks each.
  - A test destroys the dependency while the source lives: the screensaver manager (`tst_screensavermediatickets`), the translation manager (`tst_languageservicesource`) and the logger (`tst_webdebuglogger`).
  - Null in production: the simulator (`nullptr` in `main.cpp`) and, on iOS, the two USB managers.
  - Filled by a setter after construction (15), including the `NativeImportServiceSource` holders the task named.
  - Derived in the constructor from another dependency (3): the theme, the bag-link controller and the equipment operations. Out of scope for this pass.
  - Transient objects: network replies, per-search clients, the per-conversation entries, the worker thread.
- The survey estimated about 680 check lines. The net is −646 in `src` (66 files); the tests change line for line (call sites, and one source-text expectation in `tst_steamheaterpolicy`). Build clean; full suite 202/202 under the Debug sanitizers.

### Update checker cleanup (tasks 4.8 and 4.10, 2026-12-13)

- The survey's 13 `capturedGen` blocks were 9 by now. They are one function, `removeDownloadFileLater()`, which keeps the generation check. It now logs a failed remove at every site, where only the dismiss path did.
- 4.10: the two stale-APK blocks are `discardStaleApk()`. Two more copies in the same file went with them: dropping the cached APK path, written four times (three without removing the file), is `forgetDownloadedApk()` and `discardDownloadedApk()`. The download's four failure exits, which repeated the same seven-line teardown, are `abandonDownload()`.
- The rest of 4.8, measured: the other counters sit in about 35 files, 450 lines of bump, capture and compare. A shared token type changes each of those lines and removes none: `++m_generation`, `gen != m_generation` and the `quint64` member each become a method call or a type of the same length. Not done (maintainer, 2026-12-13).
- The survey's halving assumed one snapshot of self, replica and generation together. That triple is written out in full only in `steamservice.cpp`, about 20 checks; it is now its `Binding`, with `current()`. `liveshotgraphservice`'s three sites each check a different subset with extra terms, and everywhere else the guard is the self pointer alone, so a shared type would not shorten them.
- Net: `src` +114/−220. Build clean; full suite 202/202.

#### Re-entrancy re-checks, for approval

What is left of the generation and `QPointer<Self>` guards in the client services is one mechanism: after an `emit` or a setter that emits, re-check that the service still exists, is bound to the same replica and has not been reset, and return if not. It is about 390 lines (`const QPointer<X> guard(this);`, the `if (!guard) return;` after each emit, and the generation and replica terms beside them), in about 40 files under `src/remote` plus `steamdatamodel.cpp`, `fullbackuprestore.cpp` and `datamigrationclient.cpp`. The most are in `steamservice` 24, `languageservice` 24, `beansearchservice` 21, `steamdatamodel` 20.

- What it guards: a QML handler connected to the signal that deletes the service synchronously, or makes the connection rebind it, before the emit returns. The services are deleted with `deleteLater`, which cannot run inside the emit, and no handler found rebinds the connection. No issue, log or crash report is cited at any of them (`git log` and the guard sites searched).
- What drives it: only synthetic tests, which delete or rebind from inside a handler: `tst_steamservice` (`liveDetachRejectsAReentrantSteamRequest`, `reentrantBindingKeepsTheNewHostsGraphAndConnections`), `tst_beansearchservice` (`liveDetachCancelsOldSearchBeforeReentrantRefresh`), `tst_conversationsession` (`disconnectCompletesAllRetiredRequestsAfterReentrantRebind`), `tst_equipmentservice` (`commonOperationTrackerRejectsLateRepliesAndReentrantDisconnect`, the re-entrant half), `tst_liveshotgraphservice` (`reentrantSnapshotRequestSupersedesPreNotificationAdmission`), `tst_remotesessionbackend` (`reentrantDisconnectCannotRestoreFreshState`), `tst_settingspreferencesservice` (`reentrantBindingChangesWinWithoutRetainingReplicas`).
- What removing it changes: if a handler ever did delete or rebind a service inside an emit, the rest of the method would run on a deleted object or a stale replica.
- Not part of it, and kept: checks in queued callbacks, network and remote-call replies, and worker-thread posts. Those are late replies after a rebind or cancel, which ordinary use produces, and tests drive them through the public API.
- 5.2 kept the generation guards on the premise that 4.8 would rewrite them as one token; that premise no longer holds.

Answer (maintainer, 2026-12-13): approved, and done in the same pull request as 4.8 and 4.10, since it deletes most of the steam snapshot 4.8 had just added.

Result: `src` +188/−830 across 47 files. Removed: every post-emit re-check in the client services, the `m_snapshotGeneration` (live shot graph), `m_nodeGeneration` (system log) and `m_generation` (remote machine UI) members that only fed them, the guards inside `ServiceRequests::failAll` callbacks, which run synchronously, and `QPointer` captures left unchecked once their checks went. Kept: the opening checks of queued callbacks, replies and worker posts, and the generations those read (`m_epoch`, `comparisonservice`, `languageservice`, `remotesessionbackend`); and the two re-checks inside the shared `RemoteServiceReplica::replace()` (`remoteservice.h:41,47`), which are of the same kind but outside this sweep and still driven by `tst_screensavermediatickets::nativeImportCancellationCanRebindFacade`.

Tests +52/−990 across 19 files. Removed: 24 test functions (with their `_data` tables) in 16 files that delete, detach or rebind the service from inside its own signal handler, plus the re-entrant halves of `tst_equipmentservice::commonOperationTrackerRejectsLateReplies` and of `tst_backupoperationpolicy::fullBackupRestoreStagesProfileMediaAndSettingsAfterValidation`. `tst_beansearchservice::liveDetachCancelsOldSearchBeforeReentrantRefresh`, listed above, is kept: it exercises `startSearch`'s opening `connected()` check, which stays. Ordinary paths only those tests reached are covered again without a handler: `tst_shotserversettingspolicy::detachFailsPendingAndRebindReachesOnlyTheNewSource`, a request made while detached in `tst_steamservice::conflictAndDisconnectNeverReplay`, and two requests outstanding in `tst_conversationsession::disconnectTerminatesOutstandingRequest`. Timing faults fixed: three `tst_remotesessionserver` tests acted before the client socket was connected, and `tst_dbmigration::visualizerUploadMovedDuringPost` read the bag link while the uploader was between its worker and main-thread hops.

### Preset widgets and profile editors (tasks 4.1 and 4.2, 2026-12-13)

- 4.1: the seven bar widgets are `PresetWidgetItem` (icon and label, tap and gesture handling, the preset popup and its panel clearance) plus each widget's own pills and toggle. The idle page's six copies of pill paging, and the widgets' own, are `PillPager`. Removed with them: the unused `goToFlush`, `goToHotWater` and `goToSteam` helpers.
- 4.1 behaviour: the popup now keeps the panel clearance up to date as it resizes or moves for all seven widgets, where only Steam did.
- 4.2 took in the advanced editor too (maintainer, 2026-12-13): its copy of the same flow had drifted the same way. The three editors' load, save, try, save-as, overwrite, error and leave handling, with their dialogs, is `ProfileEditorSession`. Each page keeps its own fields, sets the editor type and default save-as title, and refreshes what it derives on `loaded()`.
- 4.2 behaviour: the Simple editor's save dialogs take the look and wording of the other two (placed near the top, the standard buttons, the `profileEditor.*` strings). The Simple editor now reopens the leave prompt after a failed save, and reports a saved profile it cannot reload, as the other two did. The advanced editor's save-as field gains the name placeholder, and its overwrite question no longer shows a literal `\n`. The advanced editor announces a new draft to screen readers, as it already did an opened profile.
- Net: `qml` and the two module lists +1,157/−3,182 (4.1 −1,257, 4.2 −769), tests +34/−26. Build clean; QML gates clean (native 382/382, Wasm 385/385); full suite 202/202.
- Live check (web client, 2026-12-13): Flush, Equipment and Profiles (the Espresso widget) open, page and close their popups from the bar, with the page clearing the popup as it grows and shrinks; Recipes, Beans, Steam and Hot Water open and page their rows in the centre. The D-Flow, pressure and advanced editors each load a profile, show the leave prompt after an edit, open Save As (D-Flow with its prefix), ask before overwriting an existing name, and leave on Discard; no profile file was written. No QML errors in the app log or the browser console.
- Found in that check, and fixed: the overwrite question had no background in all three old copies, so it drew over the Save As dialog. All three session dialogs now share one card background.
- Fixed from the gate audit: signals declared above properties in `PresetWidgetItem.qml` (the AOT check); the save-error dialog now announces itself and takes focus; the notes field commits its pre-edit text before a save reads it; the advanced editor's profile announcement is translated; the widgets' toggle branch for the non-bar mode, which cannot render, is removed.
- Left for task 4.6, all in files this PR touched, none blocking: the bag, equipment and recipe "keep order while open" inventory block, written in each of those three widgets and again in `IdlePage.qml`; the favourite-pill list with its modified marker and `equipmentLabel()`, each in a widget and in `IdlePage.qml`; the pill-list announcement, shared by the widgets but hand-built in `IdlePage.qml` with "presets" where the widgets say "bags", "recipes" or "equipment packages"; and the pill font, spacing, arrow gutter and selection ring, which `PillPager.qml` and its callers repeat from `PresetPillRow.qml`.

### AI providers (task 4.3, 2026-12-13)

- The five providers' request and reply handling is on `AIProvider`. `beginAnalysis()` opens every `analyze*()`; `postAnalysis()` posts, retries, and reports transport and API errors, so each provider's handler only parses a good reply; `sendConnectionTest()` replaces the four copies of the connection-test reply. The four key-based providers share `CloudAIProvider` (key, base URL, catalog model, and `endpoint()`), which replaces four copies of those members and setters. Request bodies repeated within a provider are one function each (Anthropic's `requestBody()`, Gemini's `oneShotBody()`, OpenAI's and OpenRouter's `sendChat()`).
- Removed: `OllamaProvider::onTestReply`, which nothing connected (Ollama's test goes through `refreshModels()`); the base `analyzeConversation()` flatten fallback, which every provider overrides; and the `API_URL` constants.
- Selected provider and model only: each provider posts only to its own host, with its own `m_model`, and nothing selects another provider. A retry now resends the request it retries, with the key, endpoint and model it was first sent with, where it used to rebuild it from current settings.
- Behaviour:
  - A retried Anthropic URL fetch keeps its `anthropic-beta` header. The rebuilt retry dropped it, so the API rejected the retry.
  - Ollama shows its own error text ("Ollama error: model … not found") on an HTTP error, where it showed Qt's "Request failed". A cloud provider that sends a plain-string `error` gets the same: its text, where the user saw "Request failed" on an HTTP error and "<Provider> error: " with nothing after it on a 200.
  - An `error` value with no message is parsed as an ordinary reply, rather than failing as "<Provider> error: " with nothing after it.
  - OpenRouter's "API key not configured" test message uses the shared `ai.test.keyNotConfigured` key; the English is unchanged.
- Test added: `tst_aiproviders::apiErrorsReachTheUser`, for the shared error path and the connection-test verdict, which no test sent an error reply to. It goes red when the plain-string error branch is broken.
- Clone survey: `aiprovider.cpp` had 420 of 1,266 code lines in a repeated window and `aiprovider.h` 52 of 246. Neither is listed now.
- Net: `src` +436/−1,132; tests +36. Build clean; `tst_aimanager` and `tst_aiproviders` pass; full suite 202/202.
- Fixed from the gate audit: the fake server records request headers, and `anthropicRequestsDisableThinkingAndUseTheRaisedCap` now checks the beta header on a retried URL fetch (red when the retry rebuilds its request) and its absence elsewhere; `apiErrorsReachTheUser` also checks a root-level error on a 200 and that the error text stays out of the log; the shared request-failed log line names its provider again; the connection test moved to `CloudAIProvider`, since Ollama does not use it; four stale comments.
- Left for task 4.6: `AIManager::createProviders()` and `onSettingsChanged()` apply each provider's key, model and base URL twice, now one helper over `CloudAIProvider` (pre-existing); the bulk translator in `translationmanager.cpp` builds each provider's URL and headers a third time, which needs those builders somewhere `decenza_testlib` can compile (pre-existing). Kept apart on purpose: OpenAI's and OpenRouter's chat reply parsers, which differ in the choice-level error, the finish reasons, the logged fields and every message key.

### Request facades (task 4.4, 2026-12-13)

- The flow calibration, sensor calibration, backup, update, import and data-migration facades share `RequestService` (`requestservice.h`): the `busy` property, `busyChanged`, `operationCompleted`, `newRequestId()`, failing pending requests on disconnect, reporting a reply, and admitting and dispatching a request to the replica that admitted it. Their six copies of each are gone; flow and sensor calibration also share the caller-supplied-id admission (`request()`).
- Behaviour:
  - A disconnect now reports each pending request on a later turn for all six, as flow and sensor calibration already did and as every refused request already was. The four transfer facades reported it inside `setNode()`. `tst_datamigrationcommandpolicy::transportDetachFailsPendingConnectWithoutReplayingHostWork` now waits for it.
  - The four transfer facades now ignore a reply queued from a replica that has since been replaced, which flow and sensor calibration already did, as `SHARED_UI.md` requires.
  - Flow calibration sets its snapshot from its own `operationCompleted`, connected before any QML handler, so `busyChanged` now comes before `flowSnapshotChanged`. `FlowCalibrationPage` reads the snapshot in its completion handler and depends on no other order.
- Negative control: dropping the replica check from the shared reply handler turns `queuedReplyFromRetiredReplicaCannotCompleteAReusedId` red in both calibration tests.
- Clone survey: `backupservice.h` shared 8 windows with `updateservice.h` and 7 with each of the other transfer headers, and the two calibration sources shared 7. None of these files is listed now. The remaining 14 shared windows between `tst_flowcalibrationservice` and `tst_sensorcalibration` are each suite's own source-host fixture.
- Kept per facade: the typed node, replica and connection members, `connected()`, `create()` and the destructor, which differ by replica type; each facade's admission order and refusal reasons.
- Left: the MQTT, GHC simulator and system log facades also use `ServiceRequests`, but their `operationCompleted` signals carry different arguments, so `RequestService` does not fit them as is.
- Left for task 4.6: about twenty other `RemoteService` facades each define their own `Q_INVOKABLE newRequestId()` around `ServiceOperation::newId()` (`profileservice` and `calibrationservice` call `QUuid` directly, to the same effect). One definition on `RemoteService` would replace them (pre-existing; found by the PR 2432 audit).
- Net: `src` and `cmake` +199/−355; tests +6/−3. Build clean; the QML diagnostics gate passes 382/382 with the inherited members; the six facades' suites pass; full suite 202/202.

### C++ clusters (task 4.6, 2026-12-13)

- `newRequestId()` is defined once, on `RemoteService`, in place of 23 copies (22 facades and `RequestService`) `beansearchservice.cpp`'s file-local helper, and the ids the GHC simulator and debug conversion facades built by hand. `ServiceOperation::newId()` is inline in its header, so test targets without `serviceoperation.cpp` still link.
- The coffee bag, equipment and recipe storages declare their columns through `storagecolumns.h`: one column type, a factory per binding rule (empty or zero binds NULL, signed values kept, booleans as 0/1, positive epochs, read-only ids), and the column list, key lookup, row read, map conversion and INSERT built from that table. `nullIfEmpty` joins `nullIfZero` in `dbutils.h` and replaces six inline copies in `shothistorystorage.cpp`. The coffee bag keeps its own `kind` binding and INSERT, which skips value columns and adds the Bean Base markers. Negative control: giving `temp_offset_c` the zero-to-NULL rule turns `tst_recipestorage` red.
- `AIManager` applies each provider's key, model and endpoint in one function, at creation and on every settings change, where it wrote them in two.
- The translator builds its OpenAI, Anthropic and Gemini requests with the providers' own builders, now in `airequestshape.h`. One check of whether the selected provider is set up serves both `canAutoTranslate()` and `getConfiguredProviders()`.
- Behaviour:
  - The translator sends OpenAI and Anthropic requests to the user's custom endpoint when one is set, as the advisor does. It sent them, with the key, to the providers' own hosts.
  - A translation batch run with Ollama selected now needs a model as well as an endpoint, as a single-language run and the provider already did. Its refusal no longer tells the user to add an API key.
- Tests: the D-Flow and advanced profile loaders, copied in `tst_mcptools_profiles`, `tst_mcptools_write` and `tst_profilemanager`, are one pair in `McpTestFixture.h`; the MCP tests pass the three-frame option explicitly. `tst_sensorcalibration`'s two request-admission tests are removed, with the facade build they needed: the shared `RequestService` path they tested is covered by the copies in `tst_flowcalibrationservice`, which keep the negative control recorded under 4.4. The sensor facade's own `setNode()` wiring is now untested, as the backup, update, import and data-migration facades' already was.
- Not clones, by reading: `recipecontextservicesource` and `settingspreferencesservicesource` (52 shared lines of `connect()` and `insert()` over different settings); `mcptools_profiles` and `mcptools_write` (47, the schemas of different tools). At or below 40 and left: the Atom Heart Eclair and Varia Aku scales (40), `tst_profile` and `tst_profileframe` (37), the settings domains (36 or fewer).
- Clone survey: of the pairs above 40, only the two read as not clones remain listed.
- Net: `src` and CMake +440/−759; tests +153/−474. Build clean; QML gate 382/382; full suite 202/202.
- Left for the QML pull request: the two editor pages, the battery items, and the preset widget leftovers listed under 4.1.

### QML clusters (task 4.6, 2026-12-14)

- The D-Flow/A-Flow and flow/pressure editors are `ParamsProfileEditorPage` (session, header, graph and notes, section scrolling, bottom bar); each page keeps its own sections, titles and frame-to-section mapping. All three editors share `ProfileEditorBottomBar`.
- The tablet and scale battery widgets are `BatteryWidgetItem`.
- The preset leftovers listed under 4.1: the MRU "keep order while open" block is `PresetInventory` (three widgets and `IdlePage.qml`); the favourite pills with their modified marker, the pill-list announcement and the steam row's announcement are in `HomePresetActions`; the package label (name, else grinder) is `EquipmentSummaryFormat.packageTitle()`, in place of the widgets' copy and those in `SharedEquipmentDialog` and `EquipmentInfoDialogView`; the pill font, spacing, arrow gutter and selection ring are one set of constants in `PillFit.js`; `PillPager.onPage()` replaces the page-relative selection arithmetic written eleven times.
- Behaviour: both battery icons are tinted to the text colour in every mode and theme. The tablet's full-mode icon was white on a light theme; the scale's stayed white on a dark theme with a custom text colour. The flow and pressure editors' bar shows a volume target as the other two do, and all three share one set of bar strings and the advanced editor's colours (the stop target in the weight or volume colour, "Modified" in the modified-indicator colour, where the others used neutral and warning). While a profile loads, the bar shows no frame count and the D-Flow page's status title is its editor's name rather than "Profile Editor". `IdlePage` announces beans, equipment and recipes rows with the widgets' nouns ("bags", "equipment packages", "recipes") rather than "presets", and now announces the steam row, whose case built a selection and never spoke it. The profiles widget announces its list on open, as the other widgets did.
- Clone survey: no QML pair above 40 shared lines remains. At or below 40 and left: `ConversationOverlay`/`SettingsAITab` 36, `AccessibleMouseArea`/`AccessibleTapHandler` 31, `DescalingPage`/`TransportPage` 30, `FlushPage`/`HotWaterPage` 27.
- Net: `qml` +1,209/−1,833. Build clean; QML gates clean (native 386/386, Wasm 389/389); full suite 202/202.

### Retry shapes and unreachable branches (tasks 4.9 and 5.1, 2026-12-14)

Retry shapes, sized against the tree as it stands after 5.3:

| Shape | Copies found | Result |
|---|---|---|
| Capped exponential backoff | 4 (MQTT, relay, profile upload, AI provider) | Kept. Each copy is one line, so a shared helper added 12 lines, and none of the four can overflow at the attempt counts it reaches. Extracted and then reverted in review. |
| Weight-feed watchdog | 2 identical (Varia Aku, Eclair) | Extracted: `WeightFeedWatchdog` in `ble/scales/weightfeedwatchdog.h`, the two drivers lose 196 lines and gain 22, against 93 in the helper. The two drivers now log the same words, and a feed that resumes logs at INFO. |
| Weight-feed watchdog, Decent Scale | 1 | Kept separate, which narrows the 5.2 answer "fold the three into one". Its timer is armed when the enable reaches the radio, a stall counts as a retry, it retries every 2 s once streaming, and it disconnects the transport at the end. A class covering both would need a setting for each, and the Decent's timings are the ones that fixed #1519. |
| Reconnect ladder delay | DE1: one rule written twice; scale and refractometer: one hold-on-tail step written twice | Each written once (`de1RetryDelayMs`, `reconnectDelayMs` in `main.cpp`). The three ladders stay separate: they share no guard, suppression or logging. |
| Upload retry in `visualizerimporter` | 1 | Kept. Its download treats a 404 as final (the shot was deleted), while the upload classifier retries a 404 (wrong endpoint), so they only share the attempt count. |
| SQLite lock retry | 2 shapes (the reopen-once shape is gone) | Kept. `DbWriteTxn::begin` retries the begin. The shot save retries COMMIT on the staged transaction and then the whole insert, which `DbWriteTxn::commit()` deliberately does not do. |
| Translation 429 retry | 0 | Removed in 5.3. |

Unreachable branches (5.1): both rows classed unreachable, the simulator guard at `de1device.cpp:526` and the empty-`kind` fallback in `ScaleSkipHighLatch::set`, were removed in 5.3 with their callers read (see Caller reads above). The three candidate mechanisms were read there too and are not unreachable. Nothing is left for 5.1.

Net: `src` +150/−237. Build clean; full suite 202/202.

## Totals and order (task 1.6)

What the survey found, against 380,272 lines in `src/` and `qml/`:

| Lens | Lines | Needs |
|---|---|---|
| Comments that fail the rule | about 14,250 | Nothing; verified by the comment-stripped diff |
| Dead code | about 1,440 | Nothing |
| `src/remote` host null checks (idiom A) | about 680 | Rework of the tests that pass `nullptr` |
| Duplication: measured clone clusters | up to 3,000 cross-file | A clearer extraction per cluster (design.md decision 6) |
| Duplication: `s_publishedNode` (250), generation token (about 240), retry shapes (not sized) | about 500 | The same |
| Improbable mechanisms | about 1,500: retries 797, re-entrancy guards 290, generation guards 245, defensive sites 180 | Approval by name |
| Settings that change nothing | about 170 | Approval by name |
| Test-only code | about 1,310 | Its tests removed or moved to a public path |

The survey supports removing about 16,000 lines without a decision and up to about 22,000 with every approval, which is 4% to 6% of the tree. Nine tenths of that is comments. The code itself is mostly live and mostly not duplicated.

Order, and the reason for each place. Superseded for the remaining work by the delivery plan in `tasks.md` (2026-12-13), which groups tasks into fewer pull requests and puts code before comments.

1. **Dead code (group 3), all of it first.** It is small, and trimming comments on code about to be deleted is wasted work. One pull request for all dead C++ and QML (decided 2026-12-10). The two unstored settings (`skinPath`, `dyeBasketSummary`) go with it; the rest of 3.3 waits for approval. The lost-hookup rulings (3.4) and the test-only removals (3.5) follow as their own pull requests.
2. **Comments (group 2), by removable lines.** Logging headers (2.1), then `src/ble` 2,280, `src/core` 2,085, `src/ai` 1,228, `src/controllers` 1,191, `src/history` 1,080, `src/network` 1,013, `qml/` about 1,600, `src/mcp` 871, `src/profile` and `src/machine` 1,108, `src/main.cpp` and the rest. This moves 2.2 and 2.5 down and 2.7, 2.10 up from the order tasks.md lists them in.
3. **`src/remote` idioms (4.7, then 5.4).** The shared published-node slot first (a pure extraction across 30 files), then the host null checks with their tests. These are larger than any cluster the proposal named.
4. **Named clusters (4.1 to 4.4)** in the order listed, then the generation token (4.8), the retry shapes (4.9) and the stale-APK blocks (4.10). 4.5 stays held for an Android build.
5. **The improbable list (5.2)** goes to the maintainer once, as one list: the tables in this file, plus `survey/findings/defensive-sites.md` for the short ones. Nothing in it is removed before that. The unreachable reads (5.1) and the stacked-retry reads (5.5) come first, since they move rows on or off that list.
6. **The HTTP spike (6.1)** is independent and can run at any point.

## HTTP server spike (task 6.1, 2026-12-14)

Could `QHttpServer` (Qt 6.12.1) replace ShotServer's own transport? **Not now.** It would net about 650 lines of about 5,100, users would gain nothing, and Qt's documentation disclaims the internet-facing setup Remote Web Access ships (`qthttpserver/src/httpserver/doc/index.qdoc:53-59`). Reopen it if a new feature would otherwise mean hand-writing HTTP/2 or chunked bodies.

- **Platforms.** The module has no OS conditions and builds on all five (`qthttpserver/CMakeLists.txt:24-27`). It is installed in none of the local kits, and `.github/qt-modules.txt` does not list it.
- **Covered:** TLS through `bind(QSslServer*)`, WebSocket upgrade, streamed and chunked responses, async handlers (a movable responder or `QFuture`).
- **Needs an adapter (about 250 new lines):**
  - TLS and plain HTTP on one port: Qt's accept loop drops a non-TLS socket (`qabstracthttpserver.cpp:78-85`);
  - Range requests: none in Qt;
  - adopting the socket RemoteAccess hands over: there is no API for it, and buffered bytes are not read (`http1protocolhandler.cpp:277-281`);
  - MCP SSE disconnect detection: by polling only.
- **Behaviour that would change:**
  - checks would run after the body instead of at headers-complete;
  - one connection cap answering 429, where today LAN and remote have separate caps and get an explanatory 503;
  - keep-alive 15 s, checked only between requests;
  - no settable WebSocket handshake timeout.
- **Lines.** About 1,224 lines of transport plumbing go (in `shotserver.cpp`, `shotserver.h`, `remotesessionserver.cpp`, `remoteaccess.cpp`, `mcpserver.cpp` and three smaller files). About 300 of those live on inside handlers, and the adapters add about 250, for a net of about 650. On top of that come 164 response call sites and 5,513 lines across four transport test files to rework.

Found in passing:

- **`ShotServer::sendFile` blocks the main thread.** `waitForBytesWritten(5000)` is a blocking wait, not an event loop (`qabstractsocket.cpp:2255`, Qt 6.12.1). A backup or media download over a slow link can stall the main thread for up to 5 s per chunk, during a shot too. That broke the main-thread rule; #2443 streams it from `bytesWritten` instead.
- **Uploads over 1 MiB stream to a temp file** (`shotserver.cpp:557-646`), though no current route takes a body that large. They are not removable as they stand, because it is the only size bound there is: without it a large body would sit in memory. Replacing it means choosing a cap.

## Timer decisions (task 7.2, 2026-12-14)

Each timer in `survey/findings/timers.md` was compared with decaid (at `4b68a365`) and de1app. The maintainer decided by group, then asked for every change to be made now rather than filed. They landed together in #2441.

**Done:**

1. **BLE scale start-up delays.** decaid waits for the previous GATT operation, never a fixed time, and `BleGattQueue` already gives Decenza that order (`src/ble/transport/qtscalebletransport.cpp:715-726`). Atomheart Eclair, Bookoo, DiFluid scale, DiFluid R1 and R2, Eureka Precisa, Felicita, Hiroia, SmartChef and Varia Aku enable notifications at `characteristicsDiscoveryFinished`; Decent Scale sends heartbeat, LCD, enable and a second LCD-on in queue order, the second as de1app does. Kept as device timing, since both apps wait: Acaia's post-subscribe and ident-to-config gaps and its triple tare, and Skale's 1 s steps. Timemore was done in #2438.
2. **Hot-water weight capture.** The 1.5 s wait ends when the scale reads steady, using the auto-tare settle window; the simulated scale finishes at once, since its feed stops with the pour.
3. **Hot-water tare.** Sent once at flow start instead of 200 ms later. The re-send was dropped in review: a late one could land mid-pour and make the stop late.
4. **Firmware verify.** Starts once every chunk is acknowledged instead of 1.5 s later, as decaid and de1app do.
5. **QML coalescers.** `PresetPillRow` uses `Qt.callLater`; `ShotHistoryPage`'s load-more timer is gone; `ScaleWeightItem` uses `AccessibleMouseArea`, so its first tap in accessibility mode announces like other widgets.

The #2441 audit also found two older bugs, fixed in #2444: the Eclair and Varia Aku weight watchdogs started before their enable was sent, and `AccessibleMouseArea` and `AccessibleTapHandler` acted on a press that slid off.

Device checks ride the next beta: the scale start-up (Felicita in particular, and Bookoo on iOS), the settle window on a 10 Hz scale, and a real firmware flash.

**Declined until a user reports a problem:** polling the firmware map characteristic as the erase-complete fallback, as decaid does every 250 ms. The 10 s fallback stays.

**Declined, kept as they are:**

- the 4 s pause before the next drink step (a deliberate drip pause);
- the 500 ms settle after a profile upload (decaid uses the same 500 ms);
- the 6 s no-AC filter (#1893; there is no event to wait on);
- the 10 Hz weight and flow-rate trailing emits (rate limits);
- Bean Base's 350 ms search debounce (decaid debounces search too);
- the double-tap windows in `AccessibleMouseArea`, `AccessibleTapHandler` and `SharedAccessibleTapArea`;
- the 300 ms heater-tweak write debounce (no gain a user would notice).

The rest of the findings file's OTHER rows (reconnect ladders, retry backoff, rate limits, idle expiry, schedules) are periodic or time-based by nature and were not in question.

## Final counts (task 7.1, 2026-12-14)

The baseline scripts re-run on the branch carrying the last code removals (3.7, 4.5), against `main` at `6d6e62b43` (2026-12-10).

| Area | Baseline | Now | Change |
|---|---|---|---|
| `src/` and `qml/`, all lines | 380,272 | 341,610 | −38,662 (−10.2%) |
| Comment-only lines | 63,634 | 33,808 | −29,826 (−46.9%) |
| Code lines | 281,204 | 273,545 | −7,659 (−2.7%) |
| Blank lines | 35,434 | 34,257 | −1,177 |

| Repeated windows | Baseline | Now |
|---|---|---|
| C++, 8 lines, exact | 5,603 (2.3%), 1,340 cross-file | 4,421 (1.9%), 962 cross-file |
| C++, 12 lines, identifiers abstracted | 7,358 (3.0%), 3,381 cross-file | 6,273 (2.6%), 2,710 cross-file |
| QML, 8 lines, exact | 2,096 (2.5%), 1,683 cross-file | 1,200 (1.5%), 824 cross-file |

The survey estimated about 16,000 lines without a decision and up to 22,000 with every approval. The result is larger because the second comment pass cut what restates the code, which the first estimate counted as passing.

### Removal (tasks 3.7 and 4.5)

- 3.7: `StorageHelper.copyFile` (no caller); the Android `FileProvider` and `file_paths.xml`; `ios/SafariViewHelper` with `SettingsNetwork::dismissDiscussOverlay`, its screensaver call and the `SafariServices` link. Nothing opens the in-app Safari view since 3.4, so there was nothing to dismiss. Qt's `openUrl` uses an app FileProvider for a `file://` URL (`qandroidplatformservices.cpp`, Qt 6.12.1); every open in the app is http(s) or a settings URL, so only a `file://` link typed into the screensaver link or a custom discuss URL is affected, and the provider covered only the cache and `Documents/Decenza` before.
- 4.5: `AndroidUsbHelper` and `AndroidUsbScaleHelper` are one `AndroidUsbBridge` holding the Java class name, with `androidUsbSerial` and `androidUsbScale` instances. The scale's extra exception check after `hasDevice` was unreachable: `QJniObject` clears a pending exception before returning (`qjniobject.h:146-149`), so its warning never printed. Its "context invalid" warning goes with it. The two Java classes differ in 310 of about 440 lines and stay separate.
- Both: 22 files, +131/−479. The macOS build compiles the stub half and every caller; the JNI half and the iOS removals compile only on Android and iOS.


## Launch check (task 3.9, 2026-12-14)

Build 3709 on macOS: `main` at `24b21e003` plus this change's last commit. Opened through the web client: the home screen's shot plan, the recipe wizard (drink and bean steps, nothing saved) and the Settings Layout tab's widget library. Neither the app's log (session from 15:50 MT) nor the browser console has a QML warning or error.

## Device builds (tasks 3.7, 3.10 and 4.5, 2026-12-14)

`release.yml` run 49414181300 on `5a61f2876`, `platforms=android,ios`: both builds succeeded. That compiles 3.7's removals and 4.5's JNI half, and, with no reference to `SettingsNetwork::openDiscussUrl` or `ShotHistoryStorage::performDatabaseCopy` left, is the iOS and Android compile 3.10 waited for.

On the DE1 tablet (that build, log session 16) a Half Decent Scale plugged into USB exercised both bridge instances: `androidUsbSerial` probed it, got no DE1 answer and closed it; `androidUsbScale` confirmed it and connected, firmware 3.1.2.

The same session found three older Android USB bugs, fixed in this pull request:

- Switching from the USB scale to another scale and back did not reconnect until a replug: `disconnectScale()` closes the bridge and `connectToScale()` assumed the probe's connection was still open. It now reopens it, after the DE1 probe lets go if one holds the device.
- Turning off "Scan for USB devices" closed the bridge under a connected scale or DE1. `stopPolling()` now ends only a running probe.
- Both probes opened the shared `0x1A86:0x55D3` device at once on every HDS plug-in, and the DE1 probe logged "too many consecutive errors". A manager now waits while the other holds the device.

Held: these three fixes have not run on a tablet. Jeff checks the USB → Bluetooth → USB switch and a clean plug-in on the next beta.
