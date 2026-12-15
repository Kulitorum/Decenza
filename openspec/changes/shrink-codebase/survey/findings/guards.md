# Lifetime and staleness guards: inventory (read-only; no removal recommended)

Method: grep/python over src/ and qml/, plus reads of main.cpp, remoteservice.h, the *source/*service pairs, and the tests. Counts are mine; "lines" = code lines, comments excluded.

## Part 1: QPointer in src/remote

Totals in src/remote: 545 `QPointer<` lines. Members: 159 in *source.h/.cpp (host side), 91 in *service.h (client side), 84 of those are `QPointer<QRemoteObjectNode>`.

### Ownership facts (read: src/main.cpp 1150-2450 and 5149+, src/remote/remoteservice.h, src/controllers/maincontroller.cpp ctor, src/webclient/remoteobjectconnection.cpp)
- HOST side: all ~41 `*ServiceSource` objects are stack locals in main() (main.cpp:2218-2390), declared AFTER the objects they point at: `Settings` (1150), `DE1Device` (1251), `MachineState` (1269), `MainController` (1279), `AIManager` (1854), `RemoteAccess`, `McpServer`, `CrashReporter`, etc. Locals are destroyed in reverse order, so sources die before their targets. The MainController sub-objects they receive (`profileManager()`, `shotHistory()`, `bagStorage()`, `visualizer()`, `shotServer()`, `updateChecker()`, `firmwareUpdater()` ...) are all `new X(..., this)` children of MainController (maincontroller.cpp:219-1163); I found no `delete`/reset of them in controllers/, core/, main.cpp. Settings sub-objects are children of Settings. `QRemoteObjectHost sharedServiceHost` (main.cpp:2413) is declared after all sources, so it dies first.
- Host-side exception that is real: `NativeImportServiceSource importServiceSource` is declared at main.cpp:2383, AFTER the screensaver/backup/update/language sources that hold `QPointer<NativeImportServiceSource>` (set via setImportService at 2384-2393). So it is destroyed before its holders at quit (6 member sites). Only matters if a holder's destructor touches it.
- Host-side null: the tests construct sources with nullptr targets (14 sites, e.g. tst_backupoperationpolicy.cpp:1037, tst_historyservice.cpp:351). That, not destruction, is what the null checks currently serve.
- Host-side children of the source itself: `EquipmentUiOperations` (`new ...(this)`, equipmentservicesource.cpp:103), `AIConversation`, `OpaqueFileBundleStore` (explicitly `delete`d at shotreviewactionssource.cpp:342, so that one is real), `BagLinkController` (conditionally created).
- CLIENT side (Wasm and the native in-process client): the node is created and `deleteLater`'d on every reconnect (webclient/remoteobjectconnection.cpp:79-87, 141). Replicas are `setParent(owner)` but are swapped and `deleteLater`'d by `RemoteServiceReplica::replace` (remoteservice.h:36-62). So `QPointer<QRemoteObjectNode>` and `QPointer<*Replica>` CAN die before the holder, by design. `FastLineRenderer` (9) are QML-created items and can die. `QWebSocket` in qtrowebsocketdevice.h:58 likewise.

### Idiom table

| idiom | snippet location | sites | protects against | can the target die first? evidence | lines a helper would remove |
|---|---|---|---|---|---|
| A. Host source holds `QPointer<DomainObject>` per target; every handler starts `if (!m_x \|\| !m_y) reject/return` | machinecontrolservicesource.cpp:327 `if (!m_controller \|\| !m_settings \|\| !m_settings->brew()) {` ; steamservicesource.cpp:216 | 159 members in 41 source files; ~680 null-check lines (my regex, includes some multi-use lines) | target destroyed, or null passed to ctor | No in production: sources are stack locals constructed after targets (main.cpp above). Only tests pass nullptr. One exception: NativeImportServiceSource (6 members) dies before its holders. | 0 if the members stay pointers; up to ~450-650 check lines if ctor contract is "non-null, outlives" and checks go. Members become raw pointers (159 lines unchanged). |
| B. Self-guard: `const QPointer<Self> guard(this);` then `emit X(); if (!guard) return;` | comparisonservice.cpp:134-139; beansearchservice.cpp:60-68; steamservice.cpp:283-300 | 193 decls, ~290 use lines, in client services and a few sources | a connected slot (QML or other service) deleting the service or calling setNode() during an emit | Service owner: client services are owned by the connection/engine; a slot deleting the service mid-emit is the claim. Only synthetic tests (tst_steamservice liveDetachRejectsAReentrantSteamRequest, tst_beansearchservice liveDetachCancelsOldSearchBeforeReentrantRefresh) drive it. | one RAII "alive + generation" scope (decl+gen+check = 3 lines -> 1-2): ~200-300 lines |
| C. Snapshot-compare: `const QPointer<XStateReplica> requested = m_state;` ... `requested != m_state` after a call that can re-enter | steamservice.cpp:226-235, 120, 284 | 33 snapshot decls, 29 compare lines (+ `5 x const QPointer<replica>` in other forms) | setNode()/replace() during an emit swapping the replica under a half-finished method | Yes by design: replica is swapped and deleteLater'd (remoteservice.h:55-62). Reachable only via re-entrant emit; tests are synthetic (steam, liveshot, conversation, equipment). | merges with B: part of the same ~200-300 |
| D. File-static `QPointer<QRemoteObjectNode> s_publishedNode;` + `setPublishedNode()/publishedNode()` per service | steamservice.cpp:22, 90-98, 156 | 29 service .cpp files (30 lines carrying `QPointer<QRemoteObjectNode> s_publishedNode`) | in-process node identity check in `isReady` (the Suspect/QTBUG-152555 case) | The node is the in-process host node; main creates it once. QPointer here is a nullable observer; could be a plain pointer if it is never destroyed before services. Not read to conclusion. | ~8-10 lines per file duplicated: ~230-290 lines to one shared slot |
| E. Node/replica members `QPointer<QRemoteObjectNode> m_node; QPointer<XReplica> m_state;` | steamservice.h:84-86 | 84 node + ~60 replica members | node destroyed / replica retired | Yes, real (see client side above). | helper `RemoteServiceReplica` already holds `replace`; members themselves stay |
| F. QML/transient objects (`QPointer<FastLineRenderer>` x9, QWebSocket, QThread, QNetworkReply) | liveshotgraphservice.h:138-146 | ~25 | genuine external lifetime | Yes: QML-created or per-operation | 0 |

Could one helper replace the repeated check? B+C+generation (Part 2) are the same three-line pattern ("pointer to self alive, replica unchanged, generation unchanged"); one small RAII scope type would cover ~33 snapshot sites and ~193 self-guards. A and D are removable only by changing the lifetime contract (A) or hoisting a shared static (D).

## Part 2: generation / epoch / token / stale

Dropped as not guards (counting by hits on your regex `\b(generation|epoch|m_\w*token|stale)\b` = 908 in src+qml here, not 965; 502 of the 908 are comment lines). NOTE: that regex misses the main counters: `\b` does not match inside `m_generation`, `m_epoch` etc., so `m_generation` (steamservice, comparison...) is not matched by it. A widened identifier scan (`\w*(generation|epoch|stale|token)\w*`, code only, strings stripped) gives 1847 identifier uses, of which I kept 485 code lines in the 26 mechanisms below. Dropped categories (counts approximate):
- `*SinceEpoch`/`fromEpoch`/`lastUsedEpoch`/`kBleDetectionEpoch` time values and BLE epoch-gate (`ble/bleepochgate.h`, a versioning decision, not a stale guard): ~400
- auth/capability tokens (`remoteMcpToken`, `remoteWebToken`, `pairingToken`, DiFluid token, shotserver_auth, CapabilityToken, background-image token secret): ~450
- request-correlation ids named token (beanuiservice 44 uses, recipeservice 25, localclipboard 44, aimanager `requestToken`/`m_*Token` 35, recipestorage `requestToken` 24, QML `requestToken`, `_webToken`, `_createToken`, mcp tools token): these match replies to callers; not staleness: ~350
- UI/feature "stale": BrewDialog `staleBrewSettings`, RecipeDrinkCard stale action/warning, auto-load stale toast, HotWater/Flush `staleDraftDialog`, `isRecipeStale`, `staleVisualizerId`, belkaportal/weightprocessor time-based staleness, mcpserver `m_staleSessionLog`, shotserver `staleConnections`: ~260

Repeated shape: `quint64/int m_gen; ++m_gen (on cancel/rebind/new request); const auto g = m_gen (capture); if (g != m_gen) return;` written by hand in ~24 classes. Only recipeapplyqueue.h wraps it (struct) and serviceoperation.cpp. No shared helper otherwise.

| mechanism | where | guards (async op) | code lines | evidence a stale result arrives | class | repeated shape at |
|---|---|---|---|---|---|---|
| steam service generation (+m_requestGeneration) | remote/steamservice.cpp/.h | post-emit re-entrancy and reply-after-rebind for execute()/graph | 38 | tst_steamservice reentrant tests (synthetic) | IMPROBABLE | same as comparison, liveshot, language |
| comparison generation | remote/comparisonservice.cpp | snapshot replies superseded by newer request; post-emit checks | 23 | tst_comparisonservice requestCorrelationDiscardsSupersededSnapshots (ordinary) | EVIDENCED | steam |
| ServiceOperation generation | remote/serviceoperation.cpp/.h | queued failure reports after disconnect | 11 | tst_equipmentservice commonOperationTrackerRejectsLateRepliesAndReentrantDisconnect | EVIDENCED | 20+ services use it |
| localfileselection save/selection generations | remote/localfileselection.cpp/.h | queued success after cancel / replaced selection | 46 | tst_localfilesave cancellationAfterSelectionSuppressesQueuedSuccess | EVIDENCED | per-request map instead of counter |
| liveshotgraph epoch/snapshotGeneration | remote/liveshotgraphservice*.cpp/.h | delta epoch vs snapshot admission | 48 | tst_liveshotgraphservice reentrantSnapshotRequest... (synthetic) + delta epoch is protocol | IMPROBABLE (the delta `resetEpoch` part is protocol, not a guard) | |
| languageservice generations | remote/languageservice.cpp | strings catalog replies, internal requests | 16 | tst_languageservicesource cancellation tests | EVIDENCED | |
| shotreviewactions generation + measurementGeneration | remote/shotreviewactions*.cpp/.h | review operation replies after rebind | 23 | tst_conversationsession/others partial | EVIDENCED | |
| recipeservicesource inventoryGeneration | remote/recipeservicesource.cpp/.h | inventory reads | 13 | recipe tests | EVIDENCED | |
| conversationsessionsource contextGeneration | remote/conversationsessionsource.cpp | AI context after change | 6 | tst_conversationsession disconnectCompletesAllRetiredRequestsAfterReentrantRebind (synthetic) | IMPROBABLE | |
| screensaverservicesource catalogGeneration | remote/screensaverservicesource.cpp | media import after catalog change | 5 | tst_* screensaver | EVIDENCED | |
| remotesessionbackend generation + m_stale | webclient/remotesessionbackend.cpp/.h | after every emit in connect/disconnect/lost/resume (e.g. lines 120-275) | 48 | tst_remotesessionbackend reentrantDisconnectCannotRestoreFreshState (synthetic) | IMPROBABLE | steam, comparison |
| remoteobjectconnection connectionGeneration | webclient/remoteobjectconnection.cpp | node attempts after reconnect | 17 | tst_remotesessionbackend (1 file) | EVIDENCED | |
| remotemachineuisource generation | webclient/remotemachineuisource.cpp | publish after re-entrant change | 8 | none found | IMPROBABLE | |
| remoteaccessibilitymanager m_staleConnection | webclient/remoteaccessibilitymanager.cpp | tst_remoteaccessibilitymanager | 6 | partial | IMPROBABLE | |
| datamigrationclient importGeneration/sessionToken | core/datamigrationclient.cpp | import callbacks after cancel | 21 | tst_datamigrationcommandpolicy cancelRetiresHeldImport... | EVIDENCED | |
| wifiscalediscovery probe/browse generation | network/wifiscalediscovery.cpp/.h | worker-thread mDNS/probe results after stop | 30 | tst_wifiscalediscovery (cancelled lookup, stopBrowse races) | EVIDENCED | decentscalewifi, mqtt |
| decentscalewifi resolveGeneration | ble/scales/decentscalewifi.cpp | mDNS/host resolve after reconnect; also has QPointer guard (391-392) | 11 | tst_decentscale* | EVIDENCED | wifidisc |
| mqttclient attemptGeneration | network/mqttclient.cpp/.h | mDNS answer after new attempt (Android) | 9 | tst_mqttclient aStaleMdnsAnswerDoesNotConnect | EVIDENCED | wifidisc |
| updatechecker s_downloadGeneration | core/updatechecker.cpp | 13 cleanup lambdas capture `capturedGen` before QFile::remove | 29 | none (tst_updatechecker has no guard test) | IMPROBABLE (untested) | 13 identical blocks in one file |
| blegattqueue m_generation | ble/blegattqueue.cpp | retry timer after forget() | 7 | tst_blegattqueue forget* | EVIDENCED | |
| visualizeruploader/shotsync push generations | network/visualizershotsync.cpp, visualizeruploader.* | late push result after newer push | 14 | none | IMPROBABLE (untested) | |
| mcptunnel_tsnet m_epoch | mcp/mcptunnel_tsnet.cpp/.h | worker updates after stop/restart; `Q_UNUSED(epoch)` in non-tsnet branch | 17 | none | IMPROBABLE (untested) | |
| recipeapplyqueue generation | controllers/recipeapplyqueue.h | dose/yield write after superseded activation | 8 | tst_recipeselectionmodel activationWaits...CompletesSuperseded, staleFailureDoesNotClobberNewerSelection | EVIDENCED | |
| maincontroller load/review generation | controllers/maincontroller.cpp/.h | brew-load apply after newer load | 14 | tst_profilemanager guardedBrewSettingsApply... (revision, not this) | IMPROBABLE | |
| profilemanager stale/generation | controllers/profilemanager.cpp | 9 | partial | IMPROBABLE | |
| firmwareflashsimulator generation | simulator/firmwareflashsimulator.h | simulator timers after reset (debug/sim only) | 8 | none | IMPROBABLE | |

No mechanism classified UNREACHABLE: I did not read every path of any of them. No issue number, QTBUG or log excerpt is cited at any of these guards (grep of `#NNNN|QTBUG|observed|crash` near guard words returned nothing in the 18 files I checked), so "EVIDENCED" here means a test drives an ordinary cancel/restart/late-reply through the public API, not that a field report exists.

Part 2 code lines by class: EVIDENCED 240, IMPROBABLE 245, UNREACHABLE 0 (total 485 lines, 26 mechanisms).

## Part 3: weakest guards (up to 20)

| location | why weak | code lines |
|---|---|---|
| remote/equipmentservicesource.cpp:254 `if (!m_operations)` | m_operations is `new EquipmentUiOperations(this)` in the ctor (line 103); null only if the source is gone | 4 |
| remote/comparisonservice.cpp:251-252 (`invokeMethod(guard.data(), [guard...]{ if (!guard \|\| ...`) | context object is `guard.data()`, so Qt already drops the call if it died; inner `!guard` redundant | 1 |
| remote/calibrationservice.cpp:147-148 | same shape (context `guard.data()` + inner `!guard`) | 1 |
| remote/maintenanceservice.cpp:173-174 | same shape | 1 |
| ble/scales/decentscalewifi.cpp:391-392 | context `guard.data()` + `!guard` + generation: the QPointer check is redundant with the context | 1 |
| remote/steamservice.cpp:226-235 | two identical 3-term guards separated only by `setBusy(true)` and `setErrorMessage({})` (cheap setters) | 2 |
| remote/steamservice.cpp:270-300 `onReplicaStateChanged` | 5 identical guard lines in 20 lines, each after a local call | 5 |
| remote/steamservice.cpp:112 `bindingGuard/bindingState/bindingGeneration` | 3 snapshots after resetGraphSync()+m_graph->clear(), which are local | 4 |
| remote/beansearchservice.cpp:60-68 | two `!guard` checks around a boolean-gated emit | 2 |
| webclient/remotesessionbackend.cpp:250-275 | generation check after each of 5-6 consecutive emits | ~12 |
| remote/comparisonservice.cpp:134-139 | guard+generation re-checked between two emits | 4 |
| remote/machinecontrolservicesource.cpp (66 null-check lines) | 8 QPointer targets, all stack/child of main(); null only from tests | 66 |
| remote/settingsconnectionsservicesource.* (44 lines, 12 QPointers) | targets are Settings sub-objects (children of Settings) | 44 |
| QPointer<SettingsApp/SettingsDye/SettingsNetwork/SettingsTheme/SettingsCalibration> in sources (12 members) | children of Settings, which outlives every source | 12 |
| remote/*service.cpp `s_publishedNode` x29 | same static written 29 times; target is main's single in-process node | ~250 |
| mqttclient.cpp:216 `[[maybe_unused]] ... generation` | the counter only matters on Android; bumped on every platform | 3 |
| mcp/mcptunnel_tsnet.cpp:243 `Q_UNUSED(epoch)` | epoch plumbed through a branch that never uses it | 1 |
| simulator/firmwareflashsimulator.h generation | debug/simulator-only class | 8 |
| core/updatechecker.cpp 13 `capturedGen` blocks | the same 3-line block 13 times, untested | 29 |
| QPointer<NativeImportServiceSource> (6 members) | NOT weak: dies before its holders (main.cpp:2383 vs 2356/2393); listed as a counter-example | 0 |

## Totals
- QPointer in src/remote: 545 lines. Host-side null-check lines ~680 (A), self-guard 193 decls + ~290 uses (B), snapshot compares 33+29 (C), s_publishedNode 29 files (D), genuinely lifetime-varying (E, F) ~170.
- Hand-written generation shape: ~24 classes, 485 code lines (EVIDENCED 240, IMPROBABLE 245, UNREACHABLE 0).
- Helper reach: one reentrancy scope would cover ~220 B/C sites (~200-300 lines); one shared published-node slot ~250 lines; a shared generation token across the 24 classes would turn ~485 lines into roughly 250-300.
