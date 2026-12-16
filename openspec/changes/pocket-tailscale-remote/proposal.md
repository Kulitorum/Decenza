# Proposal

## Why

DecenzaPocket reaches the machine only through the `ws.decenza.coffee` relay. The relay forwards commands, pushes status, carries screen-mirroring tiles, and sends FCM pushes to the Android widget. Decenza already has a direct, owner-controlled path from a phone to the tablet: Tailscale Remote Web Access, which serves the Wasm client. Moving Pocket onto that path removes a relay service, a push pipeline and two screen-sharing stacks, and gives Pocket the full Decenza UI instead of a mirrored image.

## What Changes

- **BREAKING:** Pocket requires Decenza's Remote Web Access (Tailscale). The relay, the pairing token and screen mirroring are removed. The Pocket app works with any Decenza that has Remote Web Access; only its home-screen widgets need this release of Decenza.
- Pocket pairs by scanning the Remote Web safe URL's QR code on Decenza's Network card, or by pasting the copied URL. It stores that URL in place of the pairing token. Decenza serves no pairing endpoint, so the link is never sent over the network to pair.
- Pocket keeps its own main screen (status card, Turn On/Off) and replaces the Remote Control button with a Web Interface button that opens the Wasm client Decenza serves, in a WebView. Screen mirroring (`ScreenCaptureService`, Pocket's `RemoteControlClient`) is removed.
- The Pocket app reaches Decenza only through the web interface's own session: Qt Remote Objects over `/api/session/objects`, for status, wake/sleep and theme. Decenza has no Pocket-specific API: `/api/pocket/status` is removed.
- Pocket's theme follows Decenza again, read from the session's appearance.
- The widgets use Decenza's general power API on the remote web route: `GET /api/power/status` (which gains optional `temperature` and `averageWarmupSec`) and `POST /api/power/wake|sleep`, admitted by the web capability and session.
- Decenza records the time from wake to ready for each full warm-up and reports the median of recent ones. Pocket also records the warm-ups it sees and uses its own median when Decenza reports none.
- The Pocket widgets (iOS and Android) send wake/sleep to the safe URL and refresh status periodically (15 minutes requested). There is no push.
- Android Pocket runs a short foreground service after a wake that it started. The service checks status every 10–15 s, shows warm-up progress, and posts the ready alert even when Pocket is closed.
- iOS Pocket schedules a local "should be ready" notification at the wake time plus the average warm-up time.
- Dead code is removed in a second Decenza release, once the new Pocket has shipped, so the old Pocket keeps working until then:
  - **Decenza:** `RelayClient`, `ScreenCaptureService`, `tst_relayclient`, `/api/pocket/pair`, the Pocket pairing token and screen-capture settings, and the "Pocket Integration" card.
  - **Pocket:** the relay client, LAN discovery, remote-control client, FCM service, Firebase and OkHttp dependencies, and the relay calls in the widgets.
  - **decenza-shotmap backend:** the relay and FCM actions and `GET /v1/device-state`. The shot map's live-feed WebSocket stays.
- Pocket moves to Qt 6.12.1, matching Decenza, and its iOS release attaches the IPA to the GitHub release.

## Capabilities

### New Capabilities
- `pocket-companion`: how the Pocket companion app pairs with Decenza and controls it over Remote Web Access. Covers QR pairing, the web-session client, theme, average warm-up time, widget refresh, and ready alerts.

### Modified Capabilities
- `remote-web-access`: the remote web route also admits the power status, wake and sleep endpoints, under the same capability and authenticator rules as the web interface.

## Impact

- **Decenza:** `src/network/relayclient.*`, `src/network/screencaptureservice.*`, `src/network/shotserver.*` (power status fields, `/api/pocket/status` removed), `src/network/remotewebroute.h` (route allowlist), `src/network/powerstatus.h`, `src/core/settings_app.*`, `src/remote/settingspreferencesservicesource.cpp`, `qml/pages/settings/SettingsMachineTab.qml`, `src/main.cpp`, `tests/tst_relayclient.cpp`, `CMakeLists.txt`, `tests/CMakeLists.txt`, `PRIVACY.md`, settings-search entries, translations, and warm-up recording in the machine-state or controller layer.
- **DecenzaPocket** (separate repo): networking (a Qt Remote Objects session client, adding the Qt RemoteObjects and WebSockets modules), QR-scan pairing (camera permission and a QR decoder), QML pages, the Android and iOS widgets, notifications, `build.gradle`, CI workflows (Qt 6.12.1, Qt WebView, IPA release asset), `PRIVACY.md`, `PrivacyInfo.xcprivacy`, README.
- **decenza-shotmap backend** (separate repo): `backend/lambdas/wsMessage.ts`, `getDeviceState.ts`, `shared/fcm.ts`, connection and FCM-token storage, and the `server/main.ts` routes.
- **Users:** existing Pocket users must update both apps and enable Remote Web Access. When the machine changes state somewhere else, the Android widget no longer updates instantly; it now refreshes periodically.
- **Manual:** the wiki's Pocket and Remote Web Access entries.
