# Tasks

Decenza lands in two PRs. The first adds what the new Pocket needs (groups 2 and 3) and leaves the old Pocket working; the second removes the old Pocket's code (group 1 and 2.3) once the new Pocket has shipped. Three repos: Decenza (this one), DecenzaPocket (`~/Development/GitHub/DecenzaPocket`), and the decenza-shotmap backend (`~/Development/GitHub/decenza-shotmap`). Decenza builds and tests run through the Qt Creator MCP, per CLAUDE.md.

## 1. Decenza: remove the relay and screen mirroring (second PR)

- [x] 1.1 Delete `src/network/relayclient.*`, `src/network/screencaptureservice.*` and `tests/tst_relayclient.cpp`, and their entries in `CMakeLists.txt` and `tests/CMakeLists.txt`. Remove the `tst_RelayClient` friend from `de1device.h`. Verify that a grep for `RelayClient|ScreenCaptureService` over `src/ tests/` is empty.
- [x] 1.2 Remove the relay wiring from `src/main.cpp` (construction, the enable logic, the APK-install quieting, the window hand-off and the `aboutToQuit` shutdown) and remove `ShotServer::setRelayClient`/`m_relayClient`. Fix the `updatechecker.cpp` comment that names `RelayClient`. Verify the build succeeds.
- [x] 1.3 Remove `/api/pocket/pair`, `pocketPairingToken` and `screenCaptureEnabled`: the `SettingsApp` properties, their `settingspreferencesservicesource.cpp` plumbing, and the "Pocket Integration" card in `SettingsMachineTab.qml` along with its translation keys. Regenerate `SettingsSearchEntries.js`. Verify that the build, including the QML lint and settings-search gates, passes.
- [x] 1.4 Remove the relay entry from `PRIVACY.md`, and verify that no `ws.decenza.coffee` reference remains in the repo outside the archived OpenSpec changes.

## 2. Decenza: average warm-up time

- [x] 2.1 Record full warm-ups (from leaving Sleep through Heating to the first Ready, with no sleep or disconnect in between) in the matching settings domain sub-object, keeping the last 10. Expose the median as `averageWarmupSec`, absent when there is none. Verify with test cases added to an existing machine-state or settings test: a full warm-up is recorded; an interrupted one, one that never heats and one cut by a disconnect are not; and the median ignores an outlier.
- [ ] 2.2 Add `phase`, plus optional `temperature` (absent while the DE1 is disconnected) and `averageWarmupSec` (absent when none is recorded), to `GET /api/power/status`. Verify the fields in the response from a running app.
- [x] 2.3 Remove `GET /api/pocket/status` and its handler (second PR). Verify a grep for `pocket/status` over `src/` is empty.

## 3. Decenza: power endpoints on the remote route

- [x] 3.1 Route `POST /api/power/wake` and `/api/power/sleep` through `MachineControlServiceSource`'s wake and sleep, the ones its Wasm operations use, rather than calling `DE1Device` directly. Verify the Home Automation tests and `tst_webrequestguard` still pass.
- [ ] 3.2 Admit `/api/power/status` and `/api/power/wake|sleep` on the remote web route, and not `/api/pocket/status`, under the web admission and authenticator rules. Verify with cases in `tst_remoteaccess` covering each scenario in the `remote-web-access` delta.
- [ ] 3.3 Update the wiki Manual's Remote Web Access and Pocket entries (short, per CLAUDE.md): Pocket needs Remote Web Access and is paired by scanning the Network card's QR code. Verify the pages render on the wiki.

## 4. Pocket: toolchain and release

- [ ] 4.1 Move Pocket to Qt 6.12.1 using a root `qt-version.txt` that CMake and both workflows read (like Decenza), add the Qt WebView, RemoteObjects and WebSockets modules to CMake and to the CI Qt install, and update the README and CLAUDE.md. Verify that both iOS and Android build locally.
- [ ] 4.2 Make `ios-release.yml` attach `DecenzaPocket_v<version>_ios.ipa` to the GitHub release, following Decenza's `release.yml`. Verify with a manually dispatched run that the asset appears on a test release.

## 5. Pocket: remove dead code

- [ ] 5.1 Delete `RelayClient`, `Discovery`, `RemoteControlClient`/`RemoteFrameProvider`, `ConnectionManager`, `RemoteControlPage.qml`, `DecenzaClient::pair`/`fetchTheme`, the 0.5 °C phase override (D7), and the theme-data settings. Verify the app builds and a grep for `ws.decenza.coffee|relay|remoteframe` is empty.
- [ ] 5.2 Delete `DecenzaFcmService.java` and `registerFcmToken` (`nativebridge_*`), and remove the Firebase BOM, `firebase-messaging`, the `google-services` plugin and OkHttp from `build.gradle` and the manifest. Verify the Android build succeeds without `google-services.json`.
- [ ] 5.3 Update `PRIVACY.md` and `ios/PrivacyInfo.xcprivacy` to drop the relay and FCM, and verify that no data-collection entry references them.

## 6. Pocket: pairing and main screen

- [ ] 6.1 Rework `PairingPage.qml` around an in-app QR scanner, with a paste-URL fallback:
  - use zxing-cpp on Qt Multimedia camera frames;
  - add the camera permission and its usage text on both platforms (`NSCameraUsageDescription`, `CAMERA`);
  - accept only the safe-URL shape, then sign in with the authenticator code over the remote route when it is required;
  - store the safe URL and session token in the Keychain/App Group (iOS) and in private storage readable by the widget (Android).

  - tell the user to turn on Remote Web Access on Decenza's Network card to show the code.

  Verify by scanning the Network card with Remote Web Access on, scanning a non-Decenza QR code (rejected), and scanning with the route unreachable.
- [ ] 6.2 Restore Pocket's own main screen (status card, Turn On/Off, connection line) with a Web Interface button in place of Remote Control, opening the safe URL's Wasm client in a WebView page with the QTBUG-149182 sizing fix. Verify on a phone off WiFi that the page fills the screen, including authenticator sign-in when it is required.
- [ ] 6.3 Handle credential expiry in the app and the widgets:
  - re-admit silently from the stored safe URL when the admission cookie expires;
  - when the authenticator session expires, prompt for the code in Pocket (accepted away from home), while the widget shows "Open Pocket to sign in";
  - show "Scan the new code on Decenza's Network card" only when the web token was rotated.

  Verify each case: delete the stored admission cookie, delete the stored session, and rotate the token on the tablet.
- [ ] 6.4 Replace Pocket's status polling with a web-session client: `GET /` for sign-in state and the session ids, then dynamic `HostSessionState` and `MachineControlState` replicas over `/api/session/objects` for the status card and wake/sleep. Verify against a Decenza v2.2.0 tablet: status shows, Turn On/Off works, and sign-in is asked for when required.
- [ ] 6.5 Restore theme sync from `appearanceSnapshot`, cached for the next launch. Verify that a theme change on the tablet reaches Pocket while it is open.

## 7. Pocket: widgets

- [ ] 7.1 iOS: replace `WebSocketCommand.swift` with HTTPS calls to the safe URL using `/api/power/status` and `/api/power/wake|sleep`, show "Update Decenza" when a request is dropped right after a fresh admission, set the timeline to `.after(now + 15 min)` with a status fetch in `getTimeline`, and add an unreachable state. Verify on a device that a tap wakes and sleeps the machine and that a change made on the tablet appears after a refresh.
- [ ] 7.2 Android: replace the relay call in `PowerWidgetCommandService` with HTTPS to the same power endpoints, with the same "Update Decenza" state, add a 15-minute WorkManager status refresh constrained to an available network, and add an unreachable state. Verify the same on a device.
- [ ] 7.3 Have the app update both widgets whenever its own status read changes. Verify that opening Pocket corrects a stale widget.

## 8. Pocket: ready alerts

- [ ] 8.1 Android: after a Pocket-initiated wake, start a `dataSync` foreground service that reads status every 10–15 s and shows temperature and `~N min`. It reads Ready from `phase`, posts a ready notification with sound, and stops on Ready, on Sleep, or after twice the average warm-up time. It records each full warm-up it observes. Verify with the app closed.
- [ ] 8.2 iOS: on a Pocket-initiated wake, schedule a "should be ready" local notification and a widget entry at the wake time plus the average warm-up (Decenza's `averageWarmupSec`, else the median of Pocket's own last 10 observed warm-ups); skip both when neither exists, and cancel them when a status read shows Sleep. Verify on a device, including the sleep-cancel case.
- [ ] 8.3 Both: while Pocket is in the foreground, follow the session's phase, play the ready sound on Heating→Ready, and record each full warm-up it observes. Verify with the app open.

## 9. Backend: remove the relay

- [ ] 9.1 In decenza-shotmap, remove the `register`, `command`, `command_response`, `status_push`, `binary_relay`, `register_fcm_token` and `get_device_state` actions from `wsMessage.ts`, along with `getDeviceState.ts` and its route, `shared/fcm.ts`, and the device/role/FCM-token storage and validation. Keep `subscribe`/`unsubscribe`/`ping`. Verify the backend builds and the shot map live feed still updates.

## 10. Release

- [ ] 10.1 End to end on Android and iOS with the phone off WiFi: pair, wake from the widget, receive the ready alert, sleep from the tablet, and see the widget update after a refresh. Record the build IDs and the results.
- [ ] 10.2 Tag Decenza and Pocket together, with release notes telling Pocket users to update both apps, enable Remote Web Access and scan the Network card's QR code. Verify both releases carry their assets, including the Pocket IPA.
- [ ] 10.3 After both releases, deploy the backend change from group 9 and drop the stored FCM tokens. Verify that the relay actions return errors and the shot map still works.

## Workflow follow-up

- Archive the change with `openspec archive pocket-tailscale-remote --yes` before merging the Decenza PR, per CLAUDE.md.
