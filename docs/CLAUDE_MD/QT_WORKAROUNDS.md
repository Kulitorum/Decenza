# Qt workarounds

Follow the [Qt reporting policy](../../CLAUDE.md#qt-and-conventions). This registry includes open bugs without workarounds. For a missing feature or build-speed workaround, record the reason in place of a defect ID. On upgrade, check status and fix versions, remove fixes made redundant by Qt and update remaining entries. Search by QTBUG to locate code.

Last checked against Qt 6.12.1 on 2026-12-15. Jira statuses refreshed on 2026-12-30.

For the 6.12.2 upgrade, “Fixed (6.12.2)” means Jira lists that fix version and the change landed on the 6.12 branch. For fixes marked “6.12 branch”, Jira lists no fix version. Check the release tag before relying on them.

## Kept

| Where | Qt problem | QTBUG | Status (fix version) |
|---|---|---|---|
| `resources/webclient/index.html` (srcObject shim) | Wasm/iOS: `getVideoTracks()` called on a null `srcObject` | QTBUG-151807 | Fixed (6.13). The 6.12 pick (Gerrit 793173) has conflicts. Remove the shim with the fix: its empty stream passes Qt's new null check |
| `resources/webclient/index.html` (`playsinline`) | Wasm: the hidden `<video>` lacks `playsinline`, so iOS plays it outside the page | QTBUG-152548 | Reported |
| `resources/webclient/index.html` (`touch-action`) | Wasm: `.qt-screen div { touch-action: none }` blocks browser pinch-zoom, with no opt-out | None: feature request, not filed | |
| `resources/webclient/index.html` (16px inputs) | Wasm: shadow inputs use a small default font, so iPhone Safari zooms on focus | None: not filed (Qt's own page disables zoom; confirm on iPhone first) | |
| `resources/webclient/qt-dialog-accessibility.js` | Wasm: `<dialog>` is never `open`, so its content is hidden from assistive technology | QTBUG-144330 | In Progress |
| `src/remote/browserdisplay.cpp` (`reportInputlessKeyUnhandled`) | Wasm: an accepted key release or lone modifier arms `m_ignoreNextInput`, so the first paste into a Popup's text field is dropped | QTBUG-153576 | Reported |
| `src/webclient/main.cpp`, `src/remote/browserdisplay.cpp` (wheel) | Wasm: pixel deltas also sent as angle deltas, with no scroll phases | QTBUG-141540 | In Review |
| `qml/pages/ScreensaverPage.qml` (`emptied` filter) | Wasm: `emptied` reported as EndOfMedia on load | QTBUG-151769 | Fixed (6.13). The 6.12 pick (Gerrit 783944) has conflicts |
| `qml/pages/ScreensaverPage.qml` (mute order) | Wasm: `AudioOutput.muted` set before the video element is attached is lost | QTBUG-152549 | Reported |
| `qml/components/SharedTextField.qml`, `src/core/accessiblevaluechange.*` | Wasm: programmatic text changes (TextUpdated) never reach the shadow input | QTBUG-151711 | Fixed (6.12.2). Delete `AccessibleValueChange` at the upgrade |
| `qml/pages/settings/StringBrowserPage.qml` (row role) | Wasm: a ListItem's NameChanged replaces its div's content, removing a nested editor | QTBUG-151770 | Fixed (6.12.2). Revert the row to `Accessible.ListItem` |
| `qml/components/SharedSuggestionFieldChrome.qml` | Wasm: accessible children of an EditableText land inside its `<input>` and are lost | QTBUG-152558 | Reported |
| `qml/components/TapFocus.js` (`leaveField`) | iOS: `QIOSTapRecognizer`'s queued block reads a stale `_focusView` and crashes | QTBUG-146020 | Reported. On a fix, make `leaveField` call its action directly, or inline it at its callers |
| `src/remote/systemlogservice.cpp` | QtRO: a second in-process replica of a live source gets no signals | QTBUG-152550 | Reported |
| `src/remote/remoteservice.h` | QtRO: an in-process replica never reaches `State::Valid` | QTBUG-152555 | Reported |
| `src/remote/localfileselection.cpp` | Wasm: `weblocalfile:` QFile reads block the main thread (`suspendExclusive`), and since 6.12.1 `open()` fails without JSPI or asyncify | None: feature request, not filed | |
| `src/controllers/maincontroller.h` (QML_FOREIGN wrappers) | QML: `new T` is preferred over `T::create()` when T is default-constructible | QTBUG-119369 | Reported |
| `tests/tst_qmlregistration.cpp` (`noRuntimeRegistrationIntoTheModule`) | QML: a `qmlRegister*` or `qmlTypeId` call into a plugin-less module before its first import drops every `QML_ELEMENT` type in it, silently | QTBUG-152559 | Fixed (6.12.2) for the `qmlTypeId` half only; mixing registration styles stays unsupported, so the guard is permanent |
| `qml/components/OperationCompletionOverlay.qml` | qmlcachegen segfaults on the call inside the bool binding | QTBUG-152061 | Fixed (6.12.2) |
| `qml/components/graphs/DecenzaGraphsTheme.qml` | Qt Graphs: no tick-length setting | QTBUG-151286 | Open |
| `qml/components/graphs/DecenzaGraphsTheme.qml` (`import QtGraphs2D.impl`), `installer/setup.iss` (file checks) | Qt Graphs: `QtGraphs/qmldir` omits its `QtGraphs2D.impl` dependency, so windeployqt skips the module and any `GraphsView` crashes on Windows. Fixed in 6.12.0, lost in 6.12.1 | QTBUG-153582 | Reported. The [6.12 maintenance branch](https://github.com/qt/qtgraphs/blob/8cd41b905c23e1a560022be9b5f414dac6483c26/src/CMakeLists.txt#L165-L177) still lacks the fix as of 2026-12-30 (Gerrit 801087). Keep the import until the shipped `QtGraphs/qmldir` declares `depends QtGraphs2D.impl`. Keep the installer checks after removing the import |
| `src/history/coffeebagstorage.cpp` | QSQLITE: `numRowsAffected()` reports the connection's latest statement | QTBUG-152551 | Fixed (6.12.2) |
| `src/network/screencaptureservice.cpp` (`isExposed()` guard) | Android, threaded render loop: `grabWindow()` on a window hidden after its first frame calls `beginFrame()` with a null swapchain and crashes. New in 6.12.1: qtbase `debe8a9a46` releases the swapchain on surface destruction | QTBUG-152982 | In Review (Gerrit 798239) |
| `qml/components/GrindPickerDialog.qml` (`wheelDelegate` implicitHeight) | Tumbler: rows created inside its own `currentIndex` assignment are never sized, so a delegate with no implicit height stays at 0 | QTBUG-152903 | Reported |
| `qml/components/GrindPickerDialog.qml` (`_nudge`) | Tumbler: no accessible role, value or increase/decrease action, so a screen reader cannot turn the wheel | QTBUG-124263 | Reported. On a fix, drop the hand-set role, description and `_nudge` handlers |
| `src/core/markdownrenderer.h` | Markdown import: an inline `<img>` without `/>` swallows the rest of the document | QTBUG-134796 | Reported |
| `src/main.cpp`, `DecenzaActivity.java` (BLE binder death) | Android QtBluetoothLE: DeadObject in `writeCharacteristic`/`writeDescriptor` kills the app | QTBUG-152552 | Fixed (6.12.2) for read/write jobs. Keep the handler: Qt's `close()` and `setCharacteristicNotification` callback paths are still unwrapped |
| `qml/components/LiveAnnouncer.qml` (focused readout) | Android: TalkBack no longer hears a focused item's `Accessible.name` change (regression from the QTBUG-150377 fix, 6.12.1 and 6.8.10) | QTBUG-152907 | Reported. On a fix, drop the readout source and the readouts' `onActiveFocusChanged` lines; the Extraction announcements source stays |
| `src/ble/blegattqueue.h` | Android QtBluetoothLE: a GATT timeout emits no error | QTBUG-152556 | Reported |
| `DecenzaActivity.java` (alias launch) | Android: an `activity-alias` launch skips loading Qt, then crashes in `onResume` (regression from the QTBUG-142822 fix) | QTBUG-152557 | Reported |
| `src/core/permissionrequests.h` | Android: a cancelled permission request is reported as Granted and cached | QTBUG-152553 | Fixed (6.12.2). Keep the serialization: after the fix a cancelled request reports Denied without asking (Gerrit 791917), so on upgrade only the header's reason changes |
| `src/network/locationprovider.cpp` | CoreLocation backend reports every error as AccessError | QTBUG-152554 | In Review |
| `src/ble/applebtstate.h` | iOS has no working QBluetoothLocalDevice | QTBUG-152204 | Reported |
| `src/ble/scales/decentscalewifi.cpp`, `src/network/mdnsresolver.h` | No `.local` resolution on Android; no DNS-SD browse | QTBUG-97534, QTBUG-30823 | Open |
| `cmake/qmlcachegen_stable.py` | qmlcachegen rewrites byte-identical output, defeating Ninja restat | None: build-speed request, not a defect | |
| `cmake/QmlCacheGeneration.cmake` | Cachegen units do not depend on the QML files they read types from | QTBUG-110961 | Fixed (6.8). Qt detects stale units at runtime and runs them interpreted. Keep the build dependencies to avoid that fallback |
| `cmake/remote_object_replicas.cmake` | repc replica moc emits no metatypes JSON | QTBUG-130903 | Fixed (6.13). Dev only (Gerrit 786486); Jira's 6.12 fix version has no pick |
| `CMakeLists.txt` (per-directory includes) | qmltyperegistrar includes generated headers by basename | QTBUG-93443 | Reported |
| `tests/CMakeLists.txt` (duplicate URI) | Two modules with one URI in a directory overwrite each other's qmldir resource | QTBUG-123169 | Reported |
| `.github/qt-modules.txt` (qttasktree) | Qt6Qml pulls in AssetDownloader, which requires TaskTree | QTBUG-151927 | Reported |
| `src/webclient/CMakeLists.txt`, `release.yml` | No Multimedia or Remote Objects package for `wasm_singlethread` | QTBUG-137351 (Multimedia), QTBUG-145598 (RO) | Multimedia task fixed (6.11). Remote Objects closed as Out of scope. Both packages remain unavailable |
| `src/main.cpp`, `CMakeLists.txt` (darwin media backend on Apple) | The FFmpeg backend leaked ~10 MB per video transition on macOS (March 2026) | None: a choice, not re-tested. The darwin backend works and keeps FFmpeg out of the iOS app | |
| `cmake/webclient_bundle.cmake` (Xcode) | `BIG_RESOURCES` does not work with the Xcode generator | QTBUG-103497 | Done (limitation documented) |

## No workaround

Nothing to remove when these are fixed. Add a row when filing or hitting a bug we will not work around; delete it once we ship the fix.

| Qt problem | Seen in Decenza | QTBUG | Status (fix version) |
|---|---|---|---|
| Android: a `QSoundEffect` voice can be destroyed on the audio thread, leaving a stale main-thread `QSocketNotifier` | Suspected cause of [#2511](https://github.com/Kulitorum/Decenza/issues/2511) after `playCaptureDing` in `src/core/accessibilitymanager.cpp` | [QTBUG-152329](https://qt-project.atlassian.net/browse/QTBUG-152329) | Fixed (6.12 branch, [b0498c15](https://github.com/qt/qtmultimedia/commit/b0498c15f71d983ca44763b4b37bc5ff61b1cf46)). Retest repeated dose captures with sound enabled on Android |
| Android, FFmpeg backend: each hardware video decoder leaks a `Surface` JNI global reference, until ART aborts at its 51,200 cap | Crash after a very long run of screensaver videos (#2212, #2288) | QTBUG-152285 | Fixed (6.12 branch, [3272b04a](https://github.com/qt/qtmultimedia/commit/3272b04a8a763d9f19e78ef33b2ae25d17b46bab), Gerrit 789028) |
| Android: `CursorHandle.setPosition()` throws BadTokenException when a text handle is shown while the activity's window is not attached | Crash on returning from Android Settings with a text field focused (#2086, #2313) | QTBUG-153046 | Reported (6.12.2 targeted) |
| Android: with an accessibility service active, Qt's accessibility calls block the Android UI thread | Keyboard opens 16-26 s after tapping a field (#2313) | QTBUG-146975 (not ours) | In Review |
| `TextEdit`: text over 10,000 characters, scrolled down, then replaced by shorter text draws nothing. Only the visible part had nodes, and `updatePaintNode()` skips every block before the first of them (`qquicktextedit.cpp:2470,2563`) | AI chat blank after another coffee's longer one. `ConversationOverlay` never draws one chat after another; long text elsewhere must be emptied, and drawn empty, before it is replaced | QTBUG-145449 (not ours) | Reported |
| Wasm: a text field's `Accessible.name` never reaches its HTML input | Web client: screen readers find unnamed text fields | QTBUG-151710 | In Progress |
| Wasm: a checkbox the user has toggled stays checked for assistive technology after the app resets it | Qt-only repro in `tools/webclient/upstream-accessibility.md` | QTBUG-151799 | Reported, but 6.12.1 sets the live `checked` property (`qwasmaccessibility.cpp:953`). Re-run the repro, then delete this row |

## Removed for 6.12.1, to confirm in the beta

Removed on source evidence. Delete each row once its check passes; restore the workaround if it fails.

| Removed | Why 6.12.1 no longer needs it | Check |
|---|---|---|
| `src/main.cpp`: iOS clipboard `blockSignals` | Text fields test only the pasteboard's types, never its text (`qquicktextcontrol.cpp:1648`, `qiosclipboard.mm:91-104`; QTBUG-149610) | iPhone: copy in Safari, return; no "Allow Paste" prompt |
| `src/main.cpp`: Android `QAccessible::setActive(false/true)` on suspend/resume | `eglSurface()` takes no lock and no deadlock protector (`qandroidplatformopenglwindow.cpp:43-58`), so the accessibility thread's blocking call to the main thread has nothing to deadlock with. Calls still run while suspended: `background_running=true` turns off that check (`androidjniaccessibility.cpp:113-114`) | TalkBack tablet: background and resume several times |
| `src/main.cpp`: iOS `QSG_RENDER_LOOP=basic` | Added for the FFmpeg backend; the darwin backend makes no UIKit call from the render thread | iPad: cycle screensaver videos |

## Our code, not Qt's: change it rather than work around

| Where | What we do against Qt's design | Qt's intended way |
|---|---|---|
| `qml/main.qml` (singleton guard) | A singleton can be registered with no instance, which reads as truthy | Always provide an instance |
| `qml/components/layout/items/ShotPlanItem.qml` | Changes `Accessible.role` at runtime; Qt cannot signal role changes | A fixed role per item |
| `qml/pages/ScreensaverPage.qml` | Reads `Qt.application.state`, which is not guaranteed to be a QQuickApplication (QTBUG-119643) | The QtQuick `Application` singleton |
| `src/history/shotprojection.h`, `src/ai/aimanager.cpp` | Passes JS objects to `QVariantMap` parameters through a registered converter, a compatibility-only path | `QML_VALUE_TYPE` / `QML_STRUCTURED_VALUE` |
