# Design

## Context

- **Where the protocol comes from.** It was recovered from DiFluid's CoffeeOS app:
  - decompiled: `~/Development/difluid-rs-reverse/decompiled/CoffeeOS`;
  - disassembled where the decompile stops: `libs/libapp.so`.
- **Hardware.** The RS has been updated over WiFi by CoffeeOS on hardware, and Jeff's is now current. The R2 path is identical in the app but unproven on a device.
- **The device does the work.** Decenza only verifies that an update is available, unlocks the device, hands it WiFi details and a firmware link, and waits until it reports that it joined the network. After that nothing on the phone is involved: CoffeeOS can be closed.
- **What the drivers already have.** `DiFluidR2` (on FF01) and `DiFluidRS` already share `DiFluidFrame::Channel`, which encodes, decodes and assembles encrypted frames at key level 1 with a per-model constant cipher.
- **What HDS already has.** `HdsFirmwareUpdateController` sets the pattern for availability, the shared timer and "started is not installed". This change mirrors it rather than generalizing it, because the source of truth differs: a GitHub manifest there, an authenticated cloud API here.

### Decoded protocol

Pool offsets and addresses refer to `libapp.so`. All commands come from `common_config.dart` `_cmdsReverseAddr` (addr 0, replies addr 1) and are the same for R2 and RS.

| Step | Where | Request | Reply |
|---|---|---|---|
| 1 `GET_SN_AND_MAC` | device, func 6 / reg 0, level 1 | none | `sn char[16], mac[6]` (6/1) |
| 2 random | cloud `POST /system/device/tool/random` | `{deviceModel, mac, sn}` | `random` |
| 3 `VERIFICATION_RANDOM` | device, 6/2, level 1 | `random char[16]` | `cipher char[16]` (func 6) |
| 4 bleKey | cloud `POST /system/device/tool/bleKey` | `{cipher, deviceModel, mac, sn}`, cipher as lower-case hex, MAC without colons | `bleKey` |
| 5 key and IV | local (`checkCipher` 0x1374360) | key = first half of the `bleKey` string; IV = first 32 hex of `sha256(utf8(random))`; both hex-decoded | |
| 6 `CHECK_2_LEVEL_KEY` | device, 6/4, level 1 | `val char[16]` = first block of AES-CBC(key, IV, ASCII `"000102030405060708090a0b0c0d0e0f"`) (`encryptAndReturnHex` 0x1373f28, string at pp+0x58920) | `state u8` (func 6) |
| 7 `OTA_REG_WIFI_WITH_CONNECT` | device, 0/7, level 2 | `ssid char[32], password char[64], url char[256]`, UTF-8, URL with `https` replaced by `http` | 0/7 |
| 8 `OTA_REG_WIFI_ASK_STATE` | device, 0/6, level 2, every 2 s | none | `val u8`: 1 and 2 still connecting; 6 begun; 3 WiFi failed; others no internet; five failures end it |

Availability comes from a cloud call, `POST /system/device/tool/version` with `{deviceModel, deviceVersion}`. The reply carries:
- `isNeedUpdate`
- `deviceVersion`
- `updateDescList` / `updateDesc`
- `deviceBinUrl`

The host is `https://cloud-gateway-os.digitizefluid.com`, and bodies are JSON. CoffeeOS also sends an `authorization` header when logged in, and `x-device-sn/-type/-name` headers.

### First complete run (RS V003-018, 2026-11-29)

Run with the version override set, so the RS reinstalled V003-018. Every step worked as decoded:
- **Serial/MAC** (6/0) answers on 6/1. Its MAC ends `d0 d6`; the device-info MAC ends `d0 d4`.
- **Cloud challenge** is a 16-character string, written to the device's 16-byte field as is.
- **Challenge answer** (6/2 → 6/3) is 16 raw bytes. The cloud wants them as **lower-case hex**: as text it answered 20011 "The cipher validation failed", and as a JSON array 400 "Parameter verification failed".
- **`bleKey`** comes back as a bare 64-character string. The derived key and IV were accepted by the device.
- **Key check** (6/4) answers on 6/6 with 8 bytes, the first `01`.
- **WiFi connect** (0/7, level 2) is echoed back in full on 0/7: 352 bytes including the password, so only its length is logged.
- **State polling** (0/6, level 2) went `01`, `01`, `02`, `06`, then the update began.
- **The device also pushes** its state unasked on 0/8 at level 1 (`01`, `02`, `06`), and one level-2 frame on 0/3, `0b 00 00 00 00`. Neither is needed; both are logged.

## Goals / Non-Goals

**Goals:**
- One update path shared by the R2 and RS; the drivers contribute only identity and a send/receive hook.
- A first attempt that fails still answers every open question below from its log.

**Non-Goals:**
- BLE chunked OTA, language-change firmware, and two-part (`up_version`/`down_version`) devices.
- Remembering WiFi credentials. Updates are rare and a stored password is a liability.

## Decisions

### 1. Three shared pieces, two thin driver hooks

- **`DiFluidUpdateLink`.** A small interface implemented by `DiFluidRS`, and by `DiFluidR2` only when it is on FF01. It provides:
  - `model()`, `firmwareVersion()`;
  - `sendCommand(Command, payload, const Cipher&, keyLevel)`;
  - a `commandReplied(Message, keyLevel)` signal.

  Each driver forwards to the `Channel` it already owns. The session reaches it with a `qobject_cast` on `RefractometerProxy`'s target, so `RefractometerDevice` gains nothing DiFluid-specific.
- **`DiFluidCloudClient`.** The four POSTs, one JSON envelope parser, and the capture logging (decision 6). It is stateless apart from its `QNetworkAccessManager`.
- **`DiFluidFirmwareUpdateController`.** It owns availability, the session state machine and the Q_PROPERTYs the Connections service publishes. Its states are:
  - `idle`, `checking`, `available`;
  - `unlocking`, `connecting` (polling), `begun`;
  - `failed(reason)`.

Considered: generalizing `HdsFirmwareUpdateController` over a device interface. Rejected, because the controllers share only the shape "check, then start". Their sources, eligibility rules and start protocols all differ, so the shared base would be mostly hooks. The UI dialog is the part worth sharing, and it is QML (decision 5).

### 2. Level-2 frames come from the existing codec

- **Encode.** `DiFluidFrame::encode` takes the key level instead of assuming `KEY_LEVEL`. The level-2 cipher is a runtime `Cipher` built from step 5, using the model's padding.
- **Decode.** `decode` accepts an expected-level set, so level-1 and level-2 replies both parse on one channel. Which level the device uses for replies to level-2 commands is unverified, so both are accepted and the level is logged.
- **No second codec.** There is no OTA framing: only the cipher and level differ.

### 3. `CHECK_2_LEVEL_KEY`: the first cipher block, and its reply is not a gate (the RS accepted it, first run)

The request model fixes `val` at 16 bytes, while the encrypted 32-byte string is 32 or more bytes of ciphertext. Decenza sends the first 16 bytes. Under CBC that block is the same whatever padding the app applies, so the one unverifiable detail cannot matter.

CoffeeOS never reads the device's `state` reply: `DFDeviceOta.action` goes straight from `check2LevelKey` to `startWifiUpgrade` (0x136e138 to 0x136e17c). Decenza logs the reply and does the same. The key's real test is whether the device answers the level-2 WiFi commands; a device that does not answer within the session's reply wait ends the attempt as "did not accept the update".

### 4. Cloud identity and model strings

- **`deviceModel`.** The cloud knows each model by its product code from CoffeeOS's device table (`bluetoothDeviceConfigs`, device/config.dart): `DFT-R102` for the R2, `ZG301-C` for the RS. The model a device reports is not it: for the RS's `R3` the cloud answers `isNeedUpdate: 0` for any version, with no error (live, 2026-11-29). With `ZG301-C`, V003-017 is offered V003-018 with a firmware link, and V003-018 is up to date.
- **Version.** The version is the firmware string the driver already parses.
- **Headers.** The `x-device-*` headers are not sent: their values are unknown, and they would put the serial into the background check. The `authorization` header carries the sign-in token (decision 6a).

### 5. UI and remote surface

- **Shared host and web client.** The controller is published through `NativeSettingsConnectionsServiceSource` as `snapshot["difluidFirmware"]`, mirroring `hdsFirmware`, so the web client gets the same dialog.
- **Operations.** Two operations go through the existing `execute`: `signInDiFluid {email, password, remember}` and `startDiFluidFirmwareUpdate {ssid, password}`. Release notes arrive with the version check, so they need no request of their own. The password is consumed by the controller and never stored in the snapshot. The `.rep` is unchanged: the dialog closes when the snapshot shows no update and no attempt.
- **QML.** The dialog reuses the HDS dialog's structure in `SettingsConnectionsTab.qml`: versions, the shared `FirmwareReleaseNotes` block and the accessible-name rule. DiFluid's strings are shown as plain text. It adds two `StyledTextField`s inside a `KeyboardAwareContainer`, with `Keyboard.commit()` before reading them.

### 6a. DiFluid sign-in, once

The first live run and a `curl` probe showed `/system/device/tool/version` answers code 401, "Log in to experience the full functionality", with or without CoffeeOS's common headers. CoffeeOS signs in with `POST /user/user/login` (`DFUserController::login`, user.dart) and sends `authorization: bearer <accessToken>` afterwards (`setHttpHeader`, user.dart:837).

- **Request:** `email`, `password`, `deviceId`, `installedId`, `code` (empty), `phoneName`, `phoneBrand`, `analyticsAppId: "coffeeos"`. `deviceId` and `installedId` are one random UUID per Decenza install, `phoneName` is "Decenza" and `phoneBrand` the platform, so DiFluid sees this client for what it is.
- **Storage:** the token, its sign-in time and the install UUID live under `difluid/` keys in the controller's own `AppSettings` handle. With **Remember my DiFluid sign-in** on (the default), the email and password are kept there too, as the Visualizer password is kept in settings. This is account state, not a preference: nothing in QML reads it and the settings export, which writes named properties only, never carries it.
- **Renewal:** the token lasts 30 days, and the `refreshToken` endpoint is not identified. A rejected token (code 401 on any request) is dropped; with a remembered sign-in Decenza signs in again at once, without asking. A renewed token refused before DiFluid ever accepted it is not renewed again, so a server that keeps refusing ends at **Check** rather than in a loop. The remembered sign-in is forgotten only when DiFluid refuses it (a changed password); a network failure keeps it.
- **Verification codes:** the `code` field suggests DiFluid sometimes asks for one. Its reply is logged; support is added only if a sign-in needs it.
- **First live sign-in (2026-11-29):** code 200 with no verification code. The reply's `data` holds `accessToken` (a 356-character JWT), `expiresIn`, `refreshToken`, `tokenType`, `isVisitorLogin` and `visitorUuid`. The token lasts 30 days, so the hourly check needs a sign-in about once a month and no daily renewal. The `refreshToken` could renew without the password; its endpoint is not identified and nothing uses it. With the token, the version check for `R3` / `V003-018` answered code 200 with `isNeedUpdate: 0`, which looked like confirmation of `R3`. It was not: the cloud says up to date for any version of an unknown model (decision 4).

### 6. Capture logging

- **Tag and tier.** Everything goes under the refractometer subsystem's registered helpers at INFO, per `LOGGING.md`.
- **Each cloud call:** endpoint, HTTP status, envelope `code` and `msg`, and the key names of `data` with their value lengths, never values. The one exception is the non-secret fields `isNeedUpdate`, `deviceVersion` and the host of `deviceBinUrl`.
- **Each device reply:** func/reg, key level, length, and hex for the replies that carry no secret (`ASK_STATE`, `CHECK_2_LEVEL_KEY` state, the `WITH_CONNECT` reply). Replies that carry secrets (`cipher`) get their length only.
- **Session end:** one summary line with the final state and the reason.
- **Never logged:** the password, `bleKey`, key, IV, `random` and `cipher`. A unit test asserts this over a scripted session's captured log.

### 7. Exercising it on an up-to-date device

In debug builds only (`#ifndef QT_NO_DEBUG`), the environment variable `DECENZA_DIFLUID_REPORT_VERSION` replaces the version sent in the availability check. Reporting an older version makes the cloud offer the current firmware, so the button, the dialog and the whole start path can be run on Jeff's RS, which then reinstalls its current firmware over WiFi. Release builds compile the override out.

## Risks / Trade-offs

- **[The cloud requires a DiFluid login]** → The first check logs the status and message, and the user sees "DiFluid's server refused the request". Supporting a login would be its own proposal.
- **[Wrong `deviceModel` string]** → The cloud's error message is logged; the string is one constant per driver to correct.
- **[The device ignores level-2 commands]** → The key-check reply and every cloud step are logged, so the failing step is identifiable. A device that cannot decrypt a level-2 frame discards it, so a failure is harmless to the device.
- **[Reinstalling the current firmware through the debug override]** → This is the same path CoffeeOS ran on this RS yesterday. The device verifies the image itself.
- **[Serial and MAC go to a third party]** → They are sent only on an explicit Start update, which is a user action naming DiFluid in the dialog text, and never on a background check.
- **[A cloud API change breaks it silently]** → The envelope parser treats a missing field as a failure with a logged reason, never as "no update".

## Open Questions

**Answered by the first live run (2026-11-29, RS V003-018):** `/system/device/tool/version` with `{deviceModel: "R3", deviceVersion: "V003-018"}` and no headers returns HTTP 200 with result code 401, an empty message and null data. The cloud wants an authorised caller. CoffeeOS gets one without an account through a guest login, `GET /user/api/visitorLogin` (`DFUserController::visitorLogin`, user.dart), sending `loginSource`, `platform`, `visitorUuid`, `deviceId` and `installedId`; it reuses a stored visitor identity rather than minting a new one. How Decenza authorises is an open decision for the user.

Still answered by the first logged attempt, and none of them changes the approach:
- the meaning of `ASK_STATE` values 1 and 9;
- whether the R2 behaves as the RS does.
