# Tasks

## 1. Codec: key level 2 and the OTA command table

- [x] 1.1 Let `DiFluidFrame::encode` take the key level, and let `decode` accept a set of expected levels while still rejecting anything else. Verify with a `tst_difluidr2` case that round-trips a level-2 frame under a runtime `Cipher` and rejects a level-3 one. Check that every existing codec test still passes unchanged.
- [x] 1.2 Add the OTA commands to `difluidframe.h` with source citations, and add a `encodeOtaWifiConnect(ssid, password, url)` builder that fills the 32/64/256-byte UTF-8 fields and applies the `https` to `http` rewrite. Commands: `GET_SN_AND_MAC` 6/0, `VERIFICATION_RANDOM` 6/2, `CHECK_2_LEVEL_KEY` 6/4, `OTA_REG_WIFI_WITH_CONNECT` 0/7, `OTA_REG_WIFI_ASK_STATE` 0/6. Verify with a test of the field layout, including an over-long SSID being refused rather than truncated.
- [x] 1.3 Add the key derivation:
  - key = first half of the `bleKey` string, hex-decoded;
  - IV = first 32 hex characters of `sha256(utf8(random))`, hex-decoded;
  - the `CHECK_2_LEVEL_KEY` proof = the first 16 bytes of AES-CBC of the ASCII string `"000102030405060708090a0b0c0d0e0f"`.

  Verify with a test against a vector computed independently (Python `cryptography`, recorded in the test with its script). Use `QCryptographicHash` for SHA-256.

## 2. Driver hook

- [x] 2.1 Add the `DiFluidUpdateLink` interface (design decision 1) and implement it in `DiFluidRS` and in `DiFluidR2`. The R2 reports itself as having a link only on FF01. Each forwards to its existing `Channel`, and replies at either key level reach `commandReplied`. Verify with tests: an RS and an FF01 R2 return a link that sends an encrypted level-2 frame through the mock transport, and a DF DF-only R2 returns none.
- [x] 2.2 Expose `firmwareVersion()` and the `DEVICE_PROPS` model string through the link, from what each driver already parses. Verify with the captured RS (V003-018) and R2 (V230) identity frames already in `tst_difluidr2`.

## 3. Cloud client

- [x] 3.1 Implement `DiFluidCloudClient`:
  - the base URL;
  - `version`, `random` and `bleKey` POSTs with JSON bodies (no `x-device-*` or `authorization` header, design decision 4);
  - one envelope parser that returns `{ok, code, msg, data}` and treats a missing expected field as failure.

  Verify with a mock `QNetworkAccessManager`: success, HTTP error, non-zero `code`, unauthorised, and missing `deviceBinUrl` each give the right result.
- [x] 3.2 Add the capture logging of design decision 6 through the refractometer subsystem's registered helpers. Verify with a test that runs a scripted session and asserts:
  - the log contains each endpoint, status and code;
  - it contains none of the password, `bleKey`, key, IV, `random` or `cipher` values;
  - `scripts/check_log_markers.py` passes.

## 4. Update controller

- [x] 4.1 Implement availability in `DiFluidFirmwareUpdateController`:
  - it follows `RefractometerProxy`'s target;
  - it checks on connect, on `UpdateChecker::periodicCheckTriggered` and from `MainController::checkForSoftwareUpdates`;
  - it keeps the last good result per device and version, and ignores superseded replies;
  - it never contacts the cloud without a link;
  - the debug-only `DECENZA_DIFLUID_REPORT_VERSION` override (design decision 7) is compiled out of release builds.

  Verify with controller tests mirroring `tst_hdsfirmwareupdatecontroller`'s availability cases.
- [x] 4.2 Implement the session:
  - order: SN/MAC, random, `VERIFICATION_RANDOM`, bleKey, key check (reply logged, not gated on, as in CoffeeOS), WiFi connect, `ASK_STATE` every 2 s;
  - outcomes: begun, wrong password, no internet, no answer under the key, server refused, and device lost;
  - nothing is sent to the update registers before the key has been proved.

  The 2 s poll is the device's own cadence. It is a periodic task, not a guard, and the end conditions are events (state value, failure count, disconnect). Verify with scripted-device tests for each outcome, including one that proves no level-2 command is sent when a cloud step fails.
- [x] 4.3 Wire the controller in `MainController` beside `HdsFirmwareUpdateController`. Verify with a build through Qt Creator and the controller tests passing.

## 4b. DiFluid sign-in

- [x] 4b.1 Add `login` to `DiFluidCloudClient` and the `authorization: bearer` header on every other request. Store the token, sign-in time and install UUID under `difluid/` in the controller's `AppSettings`. On sign-in, log the token's expiry when it is a JWT. On any 401, drop the token, log its age and require sign-in again. Verify with tests: no cloud contact without a token, sign-in stores the token and checks at once, a 401 drops it, a refused sign-in keeps none, and neither password nor token appears in the log.
- [x] 4b.2 Publish `signInRequired`, the sign-in state and an up-to-date result in the snapshot, and handle `signInDiFluid {email, password}` in `execute`. Verify by build and code read (same limit as 5.1).

## 5. Connections page and web client

- [x] 5.1 Publish `snapshot["difluidFirmware"]` (available, installed and available versions, notes, state, reason) from `NativeSettingsConnectionsServiceSource`. Handle `startDiFluidFirmwareUpdate {ssid, password}` in `execute`, without putting the password in the snapshot or the log. Verified by reading the code and by the controller's refusal tests: no test target compiles the native source (it pulls in BLEManager and most of the app), and its HDS operations are untested for the same reason.
- [ ] 5.2 Add the **Update** button to the saved-refractometer row and the dialog to `SettingsConnectionsTab.qml`, following the `settings-ui` delta:
  - fields: SSID and password as `StyledTextField`s in a `KeyboardAwareContainer`, with `Keyboard.commit()` before reading them;
  - the 2.4 GHz note, the connecting state, and the reasons announced to screen readers;
  - auto-close when the refractometer disconnects or changes;
  - all text through `TranslationManager.translate` and colours from `Theme`;
  - each control registered for settings search.

  Verify: the build's QML and settings-search gates pass, and the dialog opens in the app and in the web client at 375 px.
- [x] 5.3 Add a short entry to the wiki manual's Connections section: what the button does, that the network must be 2.4 GHz, and that the refractometer finishes on its own and switches off. Keep it to a few sentences and verify it in the pushed wiki.

## 6. Live first run (the capture)

- [x] 6.1 On the desktop debug build, run with `DECENZA_DIFLUID_REPORT_VERSION` set below the RS's installed version. Confirm that the Update button appears, then start the update on a 2.4 GHz network. Record from the log:
  - the cloud envelopes;
  - whether login was required;
  - the reply func/reg and key level for each step;
  - the key-check state value;
  - the `ASK_STATE` sequence.
- [x] 6.2 Fold the findings back in:
  - correct any reply register, key level or `deviceModel` string;
  - replace "unverified" notes in `difluidframe.h` and the design with the observed values.

  Verify with the full suite through Qt Creator.
- [ ] 6.3 Check that the RS reconnects after updating on the expected version and that no update is then offered.
- [x] 6.4 Run a check with an R2 on FF01, the cloud check at least, recording the outcome. Held for the beta if no R2 is at hand.

## 7. Integration

- [x] 7.1 Run the full test suite through Qt Creator (scope `all`) and the `text-invariants.yml` scripts locally. Record the result in the PR.

## Workflow follow-up

- Run the merge-gate audit, resolve Codex P1/P2 threads, then `openspec archive add-difluid-firmware-update --yes` as the final commit.
