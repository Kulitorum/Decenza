# Hedged-guard survey (108 grep hits, 2026-12-10). Code-line counts are estimates from the regions read.

Table columns: location | class | guards | fires how | without it | code | comment | machine-facing | spec | callers read / what would have to happen

## UNREACHABLE
| location | class | guards | fires how | without it | code | cmt | machine | spec | callers read |
|---|---|---|---|---|---|---|---|---|---|
| src/ble/de1device.cpp:526-541 | UNREACHABLE | setSimulationMode(true) on a build with no simulator | WARN + return | fabricates a connected DE1 (fake firmware/water/temp), dead "simulating with no engine" UI | 7 | 8 | yes (fakes machine link state; sends nothing) | no | Only caller main.cpp:1263, fed by SettingsApp::simulationMode(), hard-false without DECENZA_SIMULATOR (settings_app.cpp:~523). No QML write (grep qml). MCP refuses (mcptools_write.cpp:1463-1471). SettingsApp::setSimulationMode has its own identical guard. Three layers above it. |
| src/ble/blemanager.h:253 | UNREACHABLE | empty `kind` -> "unknown" in ScaleSkipHighLatch::set | ternary | latch persisted with empty triggerKind | 1 | 2 | no | no | Production callers of set(): blemanager.cpp:831 <- :702 (literal "seed:sdk<30") and qtscalebletransport.cpp:687 <- triggerScaleBackoff at :580 ("de1-fault-cluster") and :619 ("scale-feed-stall"). All non-empty literals. rehydrate() sanitises separately. |

## IMPROBABLE
| location | class | guards | fires how | without it | code | cmt | machine | spec | what would have to happen |
|---|---|---|---|---|---|---|---|---|---|
| src/core/updatechecker.cpp:1230-1241 and :1289-1300 (two copies) | IMPROBABLE | downloaded APK left when a later release check finds no update while an install result is pending | deletes APK on thread, clears path | stale APK on disk, downloadReady stays true | 24 | 13 | no | android-update-relaunch/spec.md covers install flow (not read in full) | Release pulled between download and install result; parseReleaseInfo (:473) already clears when not installing. Comment says reachable today, no sighting cited. |
| src/ble/transport/qtscalebletransport.{h:89,cpp:261,314,383,415} | IMPROBABLE | isLinkReady() guard on write/read/notify | log + failGattOperation | write into torn-down QLowEnergyController (iOS crash class #1400/#1405 - sibling, not this transport) | ~35 | ~20 | no (scale) | no | Periodic scale heartbeat after link drops. Comment: "no Android/desktop crash report yet". |
| src/ble/blemanager.h:970 etc. | (n/a, see NOT-A-GUARD) | | | | | | | | |
| src/visualizershotlist PageCeiling: src/network/visualizershotlist.h:36,70,84,130-138; visualizershotsync.cpp:143+; visualizerimporter.cpp:826,856-871 | IMPROBABLE | kMaxPages (50x100) ceiling | fails with PageCeiling, user message | silent partial result / unbounded paging | ~20 | ~12 | no | no | >5000 shots in the window on Visualizer; header calls it "belt-and-braces". |
| src/core/translationmanager.cpp:3150-3159 (+flag use) | IMPROBABLE | m_autoTranslateCancelled branch after parse | emits finished(false) | cancel-from-progress-signal re-entry reports wrong outcome | 10 | 7 | no | no | QML handler calls cancelAutoTranslate() re-entrantly from a progress signal inside the parser. Comment itself says "NOT a fixed defect". |
| src/core/profilesavehelper.cpp:373-381 | IMPROBABLE | m_controller (QPointer) null in titleToFilename | WARN + local sanitiser | wrong filename scheme / null deref | 9 | 1 | no | no | MainController destroyed before importer; ctor callers visualizerimporter.cpp:42, profileimporter.cpp:100 pass live controller. |
| src/machine/machinestate.cpp:900-907 | IMPROBABLE | "machine skipped preheating" scale timer reset+start | sends reset+start to scale | scale timer not started on a non-independent-reset scale | 8 | 3 | scale only | no | Missed BLE substate notification. No log cited. |
| src/controllers/firmwareupdater.cpp:362-369 | IMPROBABLE | leaving active-flash state without completeSuccess/failWith | WARN + clears m_firmwareFlashInProgress | DE1 writes silently dropped (MMR guard stuck on); other clears at :264, :1044, :1070 | 8 | 0 | yes (firmware flash) | firmware-update spec covers interruption, not this net | A state transition that bypasses all four clear sites; not proven absent. |
| src/controllers/maincontroller.cpp:3011-3015 | IMPROBABLE (comment says cannot change) | isConnected() before resendLastShotSettings | logs, returns | resend to disconnected device (dropped) | 5 | 7 | yes (ShotSettings write) | no | Comment says no event loop since the top-of-function check; I could not find that top check in range read. |
| src/ble/de1device.cpp:2020-2022 | IMPROBABLE | upload started while previous in flight | finishProfileUpload(false) | tracker overwritten, earlier upload never reported failed | 3 | 4 | yes (profile upload) | no | Caller re-issues uploadProfile before drain; ProfileManager has m_uploadInFlight gate; other callers (mcptools_profiles.cpp:590 via ProfileManager) not shown to bypass it. |
| src/controllers/profilemanager.cpp:2682-2685 | IMPROBABLE | re-upload after save "catches edge cases" | uploadCurrentProfile() | machine holds pre-save frames | 3 | 1 | yes (profile upload) | mcp-server/spec.md:1069 mentions re-upload in a different flow | Earlier upload incomplete. May also be the primary sync path; not established. |
| src/core/databasebackupmanager.cpp:546-552 | IMPROBABLE | thread finished without result signal | WARN + backupFailed | m_backupInProgress stuck true | 7 | 2 | no | no | Unhandled exception/early return in worker. Reachable early-returns all reset the flag. |
| src/network/shotserver.cpp:578-584 | IMPROBABLE | socket closed while state still Connected | cleanup + return | QIODevice::read warning / readAll on closed device | 7 | 15 | no | no | Comment: #1295 "did not observe" it; kept on speculation. |
| src/network/shotserver.cpp:441-448 | IMPROBABLE | leftover map entries after retireSocket pass | clear() x4 | stale pointers in next start() | 4 | 4 | no | no | Pointer in maps but not in m_clients. Writers: shotserver.cpp:511, 528, 585, 1853; shotserver_remoteweb.cpp:38,42. Not all traced. |
| src/mcp/mcptools_scale.cpp:36-39 | IMPROBABLE | machineState->scale() null | returns error | null deref | 4 | 7 | scale cmd | no | m_scale null only before main.cpp:1271; setScale callers at main.cpp:3247-4009 pass FlowScale, physicalScale.get(), usbScale (non-null not proven for all). |
| src/ble/scales/decentscale.cpp:476-481 | IMPROBABLE | scale firmware version changes mid-connect | WARN | nothing visible | 5 | 2 | no | no | "shouldn't happen on a live scale". |
| src/ble/scales/flowscale.cpp:40 | IMPROBABLE | deltaTime outside (0,1) s | skips sample | one bad integration step | 1 | 1 | indirect (feeds estimated weight/SAW) | no | Gap of >=1 s between flow samples (BLE stall). |
| src/machine/weightprocessor.cpp:287-291 | IMPROBABLE | qMax(1, ...) interval | clamps | all synthetic timestamps identical | 1 | 3 | yes (SAW input) | no | >span-ms arrivals in one wall-clock ms window. |
| src/core/batterymanager.cpp:491 | IMPROBABLE | `|| m_androidPlugged == 0` second signal (NOT_CHARGING) | counts mismatch, resends charger cmd | missed DE1 USB cut | 1 | 3 | yes (charger write) | no | Cable connected, DE1 cut output. No log cited. |
| src/usb/usbscalemanager.h:166-174 | IMPROBABLE | Android 60 s fallback poll for missed hotplug broadcast | poll tick | USB scale not detected | 4 | 4 | no | usb-device-discovery/spec.md (not read) | Broadcast dropped (background/OEM). |
| src/controllers/maincontroller.cpp:4924-4927 (+maincontroller.h:567) | IMPROBABLE | QML "weight" stop reason when C++ SAW flag missed | stoppedBy="weight" | recorded "profileEnd" | 2 | 4 | no | no | QML weight signal without onSawTriggered. |
| src/controllers/maincontroller.cpp:4589 | IMPROBABLE | m_pendingStopReason.clear() "belt-and-suspenders" | clear | QML stop reason bleeds into next shot | 1 | 3 | no | no | Signal-ordering race. |
| src/controllers/profilemanager.cpp:403-405 | IMPROBABLE | title overrides editorType "for imports" | returns dflow/aflow | wrong editor for imported profile | 2 | 1 | no | no | Import with wrong editorType. |
| src/ai/livesteamcoach.cpp:125 | IMPROBABLE | `!m_sawShotTick` | return | classify off stale clock | 1 | 2 | no | no | Emitter fires without observed flow ("already only fires for observed flow"). |
| src/core/datamigrationclient.cpp:957 | IMPROBABLE | "mqttPassword" in import exclude list | excluded | password imported if endpoint ever sent it | 0-1 | 2 | no | no | Endpoint forces includeSensitive=false. |
| src/core/grinderaliases.h:636 | IMPROBABLE | micronA == micronB division | nullopt | divide by zero (inf/NaN) | 1 | 3 | no | no | Two linear anchors reading same micron. |
| src/core/settings_calibration.cpp:99-101 | IMPROBABLE | normalise scaleType "defensively" | normalize call | legacy display name keys SAW wrongly | 1 | 2 | indirect (SAW key) | stop-at-weight-learning (not read) | Legacy name survives migration. |
| src/ble/bletransport.cpp:147 | IMPROBABLE | stop() in watchdog slot | stop | re-entrant Connecting re-arm | 1 | 0 | no | no | Re-entrant state change in slot. |
| src/ble/bletransport.h:218 (reset in disconnect tail) | IMPROBABLE | redundant flag reset | reset | none (next connect resets) | 1 | 2 | no | no | n/a, comment says redundant. |
| src/core/accessibilitymanager.cpp:54 | IMPROBABLE | std::atomic on construction counter | n/a | counter race | 1 | 3 | no | no | Second construction off GUI thread. |
| src/main.qml:258-264 | IMPROBABLE | close dialog in onStateChanged | close() | stale reboot dialog | 6 | 2 | no | firmware-update (not read) | needsManualReboot stays true after state leaves AwaitingReboot; writers firmwareupdater.cpp:182,444,1018,1048,1078 (clears emit changed, so handler is redundant for them). |
| qml/components/SteamPlanText.qml:80 | IMPROBABLE | Accessible.ignored guards future role | none today | duplicate a11y announcement | 1 | 3 | no | no | Someone adds a role. |
| qml/components/layout/items/ShotPlanItem.qml:69 | IMPROBABLE | second operand `fullSteamPlan.text !== ""` | none (same binding as compact) | none | 1 | 5 | no | no | The two instances' text diverge. |
| qml/pages/IdlePage.qml:41 | IMPROBABLE | releasePanelClearance on activate | reset offset | stale slide offset after popup destroyed open | 1 | 2 | no | no | Popup destroyed with onClosed unfired. |
| qml/pages/IdlePage.qml:1433 | IMPROBABLE | Math.min(rest, contentImplicitHeight) | clamp | scale >1 in transient eval order | 1 | 3 | no | no | Transient evaluation order. |
| qml/pages/settings/SettingsConnectionsTab.qml:1968 | IMPROBABLE | close dialog defensively | close | dialog stacked | 1 | 1 | no | no | User reopens dialog mid-validation. |

(The stray row "blemanager.h:970 etc." above is a drafting artefact, ignore; it is NOT-A-GUARD.)

## EVIDENCED
- src/main.cpp:2730 ASan use-after-scope abort on quit (no issue number; described).
- src/core/accessibilitymanager.cpp:171 session 2026-08-30T14:05:45 SM-X210 (double initTts).
- src/core/dbutils.h:58 recipe save lost twice in a three-day log ("database is locked").
- src/core/sanitizers.h:16 nightly UBSan leg on GCC showed "Sanitizers: none".
- src/core/translationmanager.cpp:3746 seven shipped translations found missing placeholders.
- src/network/webdebuglogger.cpp:618 real 21,553-line log.
- src/ai/shotanalysis.h:2 clangd redefinition false positive across sibling worktrees.

## NOT-A-GUARD (58 hits)
main.cpp:1228, 1638, 3857, 5080; batterymanager.cpp:489; translationmanager.cpp:141, 351, 1296; de1device.cpp:1511, 1828, 1878; settings_calibration.cpp:113; blemanager.h:970, 985; bletransport.h:337, 360; difluidr2.cpp:787; exifdate.h:12; mdnsresolver.cpp:1300 (atomic fixes real race); mdnsresolver.h:243; visualizeruploader.cpp:985; visualizerimporter.cpp:656 (deliberately no net); mcpsession.h:31; mcpserver.cpp:2536; de1apptclfields.h:16; shotanalysis.h:459; shotanalysis.cpp:727, 780; de1simulator.cpp:799; machinestate.cpp:1326, 1348 (designed hot-water SAV ceiling; machine-facing: yes, specified-like behaviour); dialing_helpers.h:93; shotsummarizer.cpp:346; recipestorage.cpp:1460; weightprocessor.cpp:119, 496, 624, 672 (untared-cup detection is the feature); weightprocessor.h:216, 351; steamhealthtracker.h:156, 165; shothistorystorage_internal.cpp:74; shothistorystorage_queries.cpp:2271, 2736; shothistorystorage.cpp:4433; equipmentstorage.h:334; firmwareupdater.cpp:687, 688 (starts the erase timeout the firmware-update spec requires, "Erase phase timeout"; comment mislabels it); maincontroller.cpp:472, 1391; shottimingcontroller.cpp:371; profilemanager.cpp:1365; BeanBaseDetailsRow.qml:70; HistoryShotGraph.qml:368; BackgroundSurface.qml:49; SettingsConnectionsTab.qml:3179; FlushPage.qml:195.

## Totals (by hit / by distinct guard)
- UNREACHABLE: 2 / 2, ~8 code lines, ~10 comment lines
- IMPROBABLE: 41 hits / 35 distinct guards, ~182 code lines (estimates), ~170 comment lines
- EVIDENCED: 7
- NOT-A-GUARD: 58
- Machine-facing IMPROBABLE/UNREACHABLE: de1device 526, firmwareupdater 362, maincontroller 3011, de1device 2020, profilemanager 2682, weightprocessor 287, batterymanager 491 (+indirect: flowscale, settings_calibration)
