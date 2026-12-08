# Design

## Context

See proposal.md for motivation. The current state that shapes the approach:

- **Pocket today.** Pocket talks only to the relay, `wss://ws.decenza.coffee`, from three places: its in-app `RelayClient`, the Android `PowerWidgetCommandService` and `DecenzaFcmService`, and the iOS `WebSocketCommand.swift`. The ready alert is a sound that plays only while the relay socket is open. Only the Android widget receives pushed state, through FCM; iOS FCM was never wired up.
- **Decenza today.** `RelayClient` starts only when a Pocket pairing token is set and "Pocket Integration" is on. Every command it handles is a Pocket command.
- **Backend.** The decenza-shotmap backend (now on Hetzner) serves the relay and the shot map's live feed on the same WebSocket. Only the relay and FCM actions are Pocket's.
- **Remote Web Access** (`remote-web-access` spec) already gives a phone a capability URL, a 90-day admission cookie (`kAdmissionLifetimeDays`), optional authenticator sign-in (90-day session), and a route allowlist limited to what the web interface uses.
- **Wasm transport.** The Wasm client uses Qt Remote Objects over the session WebSocket and is admitted only when its package and host ids match the host's. The served entry page names both ids in `decenza-session-package` and `decenza-session-host` meta tags.
- **Pocket's own REST calls.** `GET /api/theme`, which Pocket's `fetchTheme` calls, no longer exists. `GET /api/power/wake` now answers 405, so Pocket's LAN wake path is already broken.

## Goals / Non-Goals

**Goals:**
- No relay, push service or screen-capture path anywhere: in either app or in the backend.
- Pocket opens the Wasm client for everything beyond its own status and power screen, so it gets every Decenza feature without its own copy of the UI.
- The Pocket app works with a released Decenza that has Remote Web Access, without a Decenza update. Decenza carries no Pocket-specific API.
- Widgets and alerts keep working without any server between the phone and the tablet.

**Non-Goals:**
- Push notifications of any kind, including APNs Live Activities.
- Widgets on a Decenza that predates this change. They show "Update Decenza" there; the app still works.
- Supporting the old relay-based Pocket from the new Decenza.
- Removing the non-Pocket `api.decenza.coffee` uses: crash reports, the shot map, translations and the screensaver feed.
- Making Pocket work without Tailscale (for example, on the LAN only, without Remote Web Access).

## Decisions

### D1. Pocket's own screen, with the Wasm client one tap away
Pocket's main screen is its own: the status card (state, temperature, water), Turn On/Off and the connection line. The Web Interface button, in place of the old Remote Control button, opens the safe URL's Wasm client in a Qt WebView page (WKWebView on iOS, the system WebView on Android). The served client is always the host's own build.
- **Sizing:** Qt WebView forwards a hidden `QWebView` window's 160x160 default size onto the native view after `QQuickWindowContainer` has sized it, so the page renders in a small square ([QTBUG-149182](https://qt-project.atlassian.net/browse/QTBUG-149182), `qdarwinwebview.mm:343-344`, `qandroidwebview.cpp:146-147`). Pocket disconnects that forwarding when the page is created.

### D2. The app uses the web session; the widgets use the power API
**App.** Pocket joins the same session the Wasm client uses, through dynamic Qt Remote Objects replicas:
- `GET /` with the admission and session cookies: `200` means signed in and carries the package and host ids; `401` means the authenticator code is needed.
- `wss://<host>/api/session/objects?packageId&hostId&clientId`, same-origin, with the same cookies.
- `HostSessionState.snapshot.machineUi` for the status card (`de1Connected`, `phase`, `temperature`, `waterLevelMl`, `controlContextId`); `appearanceSnapshot` for the theme (D9).
- `MachineControlState.execute("wake-machine" | "sleep-machine", {}, controlContextId)` for power.

Decenza v2.2.0 already serves all of these, so the app needs no Decenza update. This reverses the earlier rejection of Pocket as a replica: the ids are read fresh from the served page on every connect, and dynamic replicas read maps rather than a compiled `.rep`, so a Decenza release does not break Pocket.

**Widgets.** They are separate Swift and Java processes and cannot speak Qt Remote Objects. They use Decenza's general power API, not a Pocket API:
- `GET /api/power/status`: `awake`, `state`, `substate`, `phase`, plus optional `temperature` (while the DE1 is connected) and `averageWarmupSec`. `phase` is `MachineState`'s, so widgets read Ready from it rather than rebuilding the rule. A request is dropped when there is no answer or the Funnel answers 502 or 504; Decenza's own 5xx is an answer.
- `POST /api/power/wake` and `/api/power/sleep` (the documented Home Automation endpoints).

These are admitted on the remote route by the same web capability and session rules as the Wasm client. A request dropped right after a fresh admission means Decenza does not serve that path remotely, and the widget shows "Update Decenza". Pocket uses only the web route: the same `/web/<token>` safe URL, Network-card QR code and admission cookie as a browser, never the MCP route or its token. REST wake and sleep go through `MachineControlServiceSource`'s wake and sleep, the same ones its Wasm operations use. `/api/pocket/status` is removed.

### D3. Pairing by scanning the Network card's QR code
The Network card already shows the safe URL as a QR code with a copy action, and shows it only while the route is reachable (`remote-web-access`, "Safe URL and QR code"). Pocket pairs by scanning that code with an in-app scanner, or by pasting the copied URL as a fallback. It then signs in with `/api/auth/login` over the remote route when the authenticator is required.
- **Validation:** before storing anything, Pocket checks that the scanned text has the safe-URL shape, `https://<node>.<tailnet>.ts.net/web/<22-char base64url token>`. Otherwise a stray or malicious QR code could make Pocket send authenticator codes and session cookies to another host.
- **Decoder:** zxing-cpp (Apache-2.0) on Qt Multimedia camera frames, so both platforms share one implementation. It works on phones without Google Play Services.
- **Pocket's UDP discovery** (`discovery.cpp`) is deleted. Decenza's discovery responder stays, because device data migration uses it.
- **Replaces:** `/api/pocket/pair`. Decenza gets no new endpoint.

*Alternative:* a LAN endpoint that returns the safe URL. Rejected because it serves the full-control link over HTTP to anyone on the LAN who can pass the LAN auth rule. Scanning needs line of sight to the tablet's screen instead.

### D4. Credentials Pocket keeps
Pocket stores the safe URL, plus the authenticator session token when one is required, in the iOS Keychain shared through the App Group, and in Android private storage the widget can read.
- **Native requests:** they carry the admission and session cookies.
- **WebView:** it is admitted separately by opening the safe URL. When the authenticator is required, the user signs in once in the WebView.
- **Expiry:** neither credential renews with use (`remoteaccess.cpp:1023-1034`, `shotserver_auth.cpp:376-386`), and neither expiry needs a trip home.
  - *Admission cookie expired:* Pocket and the widget request the stored safe URL again for a fresh admission, with no prompt.
  - *Authenticator session expired:* Pocket asks for the code, and sign-in works over the remote route. The widget cannot prompt, so it shows "Open Pocket to sign in".
- **Token rotated:** the stored link itself is dead. Pocket shows "Scan the new code on Decenza's Network card" instead of retrying. This is the only re-pair case.

### D5. Average warm-up time is a median of recorded full warm-ups
- **What is recorded:** Decenza records the duration of each full warm-up, from leaving Sleep through Heating to the first Ready, with no sleep or disconnect in between. A wake that goes straight to Ready (a machine still hot, or the simulator) is not one. It keeps the last 10 in settings, in the matching domain sub-object.
- **What is reported:** `averageWarmupSec` on `/api/power/status` is the median of those, and absent until one exists.
- **Pocket's fallback:** the field is optional. Pocket records the full warm-ups it observes (the app from the session, the Android tracker from its status reads), keeps the last 10 where the widget can read them, and uses their median whenever Decenza reports none.
- **Why a median:** an abandoned warm-up or an outlier would drag a mean far off. Durations are not grouped by starting temperature. A partly warm start makes the iOS notification fire late, which errs in the safe direction.
*Alternative:* predicting from the heating curve. Rejected: it adds machinery without a win the user would notice.

### D6. Widget refresh
- **iOS:** the timeline uses `.after(now + 15 min)`, and `getTimeline` fetches status. iOS rations reloads, so the 15 minutes is a request, not a guarantee.
- **Android:** a WorkManager periodic job every 15 minutes, which is the platform minimum, and only when a network is available.
- **Both:** a tap toggles the icon optimistically and corrects it from the command response. While Pocket is open, it updates the widget whenever its own status read changes.

### D7. Warm-up tracking after a Pocket-initiated wake
"Ready" means the phase the DE1 reports, the same one Decenza records warm-ups against and the tablet shows. The old Pocket's override, which kept showing Heating until the temperature was within 0.5 °C of the goal, is dropped (decided 2026-12-08), so the alert, the estimate and the tablet agree.
- **Android:** a foreground service of type `dataSync` reads status every 10–15 s. It shows temperature and `~N min` in its notification, posts the ready alert (notification and sound) when the machine reaches Ready, then stops. It also stops if the machine goes back to sleep or after twice the average warm-up time.
- **iOS:** on wake, Pocket schedules a local "should be ready" notification at the wake time plus the average warm-up (Decenza's, else Pocket's own, D5), along with a matching widget timeline entry. A later status read that shows Sleep cancels both. With no average from either, Pocket schedules nothing.
- **App in foreground (both):** Pocket follows the session's phase and plays the ready sound on Heating→Ready.

### D8. One release, three repos
Decenza and Pocket release together, though the app also works with an older Decenza that has Remote Web Access. The backend cleanup deploys after both, because until users update, removing the relay only breaks the old apps sooner. Pocket CI moves to Qt 6.12.1 and reads it from a `qt-version.txt` file, as Decenza does. CI also installs Qt WebView. The iOS job attaches `DecenzaPocket_v<version>_ios.ipa` to the GitHub release, in the same way as Decenza's `release.yml`.

### D9. Theme sync from the session
Pocket draws its screens in Decenza's active palette and font sizes, read from `HostSessionState.appearanceSnapshot` (`themeInputs.customThemeColors`, `fontSizes`), the same values the Wasm client renders with. Pocket keeps the last values so it opens in Decenza's theme before the session connects.

## Risks / Trade-offs

- **Instant updates.** [Android widget loses instant updates for state changes made elsewhere] → Periodic refresh, plus a refresh whenever Pocket opens.
- **Estimate accuracy.** [The iOS ready notification can be wrong] → It is worded "should be ready", based on this machine's history, and cancelled when a status read shows Sleep.
- **Funnel down.** [When Funnel is unreachable, the widget silently fails] → The widget shows a "can't reach Decenza" state when a fetch fails, distinct from asleep.
- **Link exposure.** [The safe URL on the phone is a full-control capability] → It is kept in Keychain or private storage, never logged, and revocable by rotating the token on the tablet.
- **Extra prerequisite.** [Users without Tailscale lose Pocket] → This is accepted, since Remote Web Access is the supported remote path. Pocket's pairing screen explains the requirement.
- **Hostile QR code.** [A scanned code points Pocket at another host] → Strict safe-URL shape check before storing (D3).
- **Session compatibility.** [A future Decenza could rename a snapshot field or operation] → Pocket reads maps by name and shows "--" for a missing value; the names are those the Wasm client already depends on.
- **Bundle size.** [Qt RemoteObjects and WebSockets add about 1.2 MB of libraries on Android] → Accepted for an app that needs no Decenza update and no Pocket API.
- **Battery.** [A periodic fetch costs battery] → 15 minutes, network-constrained, and deferred by the OS while the phone is idle. Cost is about one small HTTPS request per run.

## Migration Plan

1. Merge the Decenza and Pocket changes; tag both releases together.
2. The release notes and the wiki tell Pocket users to update both apps, enable Remote Web Access, and pair by scanning the Network card's QR code.
3. After the releases, deploy the backend relay/FCM removal and drop the FCM token data.

Rollback means reverting both app releases; the backend step is not run until the apps are settled.
