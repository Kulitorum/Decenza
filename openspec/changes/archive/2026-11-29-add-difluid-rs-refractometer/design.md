# Design

## Context

See `proposal.md` for motivation. Key constraints that shape the approach:

- Decenza already has a `RefractometerDevice` abstract base (`tdsChanged`/`temperature`/`measuring`/`autoTest` signals) with two concrete drivers, `DiFluidR1` and `DiFluidR2`. Both use `ScaleBleTransport` (the same platform BLE abstraction scales use) and are created by a name-keyed factory in `main.cpp`; `BLEManager` decides a device is a refractometer by name before scale detection runs.
- A crypto seam exists: `decenza::aes128` (`src/ble/refractometers/aes128.{h,cpp}`) wraps single-block AES-128 over OpenSSL (Linux/Android/Windows) and CommonCrypto (Apple), with **no new build dependency**. The R1 driver already uses it.
- The RS protocol is undocumented by DiFluid. It was recovered by decompiling the CoffeeOS Android app (`com.coffeeos.ap301`, Dart 3.11.4) with a patched `blutter`, plus direct disassembly of `libapp.so` for the `bluetooth_parser` package blutter's output did not include. The decompiled source and a captured connect+measure BLE trace live outside the repo at `~/Development/difluid-rs-reverse/` and `~/Downloads/trace [Live].pklg` (third-party material — **not** committed).

### The protocol (recovered and verified against the trace)

Every constant below was read from the app and then checked against all five RS frames in the trace: each decrypts, and both checksums verify.

- **GATT**: service `0x00FA`; characteristic `FF01` (write-with-response + notify) carries commands and responses. (`AA01` is also present; not used.)
- **No key exchange.** The design originally assumed an ECDH handshake (the app links pointycastle's EC code, and the first three frames were 18/82/18 bytes). It is not one: those frames are ordinary commands — a device-info query and its reply, then the app setting the device's timezone. The `level2Key`/`level2Iv` names belong to the app's firmware-update path, not to connecting.
- **Cipher**: AES-128-CBC under one key/IV pair that is a constant of the app (key level 1, used by every R3 command), so identical for every RS. The plaintext is zero-padded to the next 16-byte boundary, always adding at least one byte (a 16-byte message gets a whole pad block). The device pads with random bytes instead; a reader ignores padding.
- **Plaintext**: `[addr][func][reg lo][reg hi][len lo][len hi] payload[len] CRC16` — CRC-16/MODBUS over header + payload, little-endian. Requests carry `addr = 0`; the device answers with `addr = 1` and the same func/reg.
- **Wire frame**: `DA DA`, then `ciphertext ‖ level`, then `checksum`, then `0A 0A`. `level` is one byte, random in its top six bits with the key level in its bottom two. `checksum` is `sum(ciphertext ‖ level) & 0xFF`. Every `FA`, `DA` or `0A` byte inside the frame is preceded by `FA`. **App quirk:** the app decides whether to escape the checksum by testing the *unmasked* running sum, so the checksum usually goes out unescaped even when it is `FA`/`DA`/`0A` (the trace has one ending `… FA 0A 0A`). Decenza encodes exactly as the app does, and decodes left-to-right, taking a lone trailing `FA` literally — which reads both forms.
- **R3 commands** (`r3_config.dart`; all `addr 0`, key level 1):

  | Name | func | reg | Response |
  |---|---|---|---|
  | `R3_DEVICE_PROPS` | 5 | 2 | sn `char[16]`, mac `[6]`, model `char[12]`, version `char[32]` (66 B) |
  | `R3_DET_REG_TEMPERATURE` | 3 | 14 | pt100/prism/liquid, each `int32` + `uint8` valid |
  | `R3_DET_REG_BATTERY_STATUS` | 3 | 15 | soc `u8`, voltage_mv `i32`, charging `u8` |
  | `R3_DET_REG_MEAS_SINGLE` | 3 | 18 | `DET_REG_MEAS_RESULT` |
  | `R3_DET_REG_MEAS_AVG` | 3 | 19 | `DET_REG_MEAS_RESULT` |

  `DET_REG_MEAS_RESULT` (30 B, packed little-endian): `error_code u8, brix f32, brix_avg f32, count u8, temperature f32, error_flags u32, refraction f32, x_pos_glue f32, x_pos_liquid f32`. The app shows `brix`, rounded to 2 decimals, as the TDS (`parseR3TdsMeasurePayload`); a live reading matched the RS's own screen. Firmware V003-018 sends 39 bytes; the 9 beyond this layout are ignored, as the app ignores them. History (16, 17) and settings (24–27) registers exist; Decenza does not use them.

Device under test: SN `L21016C11A05018`, MAC `A0:F2:62:73:D0:D4`, firmware `V003-018`, advertised `DiFluid RS 301324`. The trace's device-info reply decodes to exactly these.

## Goals / Non-Goals

**Goals:**
- A standalone `DiFluidRS` driver that connects, confirms the cipher with a device-info round trip, reads a TDS (with temperature), and emits the standard `RefractometerDevice` signals so the review page and TDS capture work unchanged.
- Route `DiFluid RS *` to the refractometer path and out of scale detection.
- The captured trace as a regression oracle, so the codec and cipher are testable without hardware.

**Non-Goals:**
- No change to R1/R2 behaviour or to the `refractometer-tds-capture` / `refractometer-averaged-measurement` requirements.
- No RS history download, firmware update, language or separate-temperature reads. The app itself never sends `MEAS_AVG` or the temperature register, so their request semantics and the temperature register's integer scale are unverified; temperature comes from the float in the measurement result instead.
- No DiFluid account, server call, or device-binding integration — out of scope by design, and unnecessary.
- No third-party crypto dependency.

## Decisions

- **New driver, not an extended R2.** The wire protocols are incompatible (encrypted vs plaintext, different service/char, framing and command model). The R2-reuse probe (stashed `difluid-rs-extract`) proved this directly.
- **Reuse `ScaleBleTransport` and `RefractometerDevice`,** exactly as R1/R2 do, with one added `isRSDevice()` predicate in the factory and `BLEManager`.
- **CBC on the existing block primitives.** `decenza::aes128` gains CBC encrypt/decrypt built from its single-block ECB calls (CBC is block XOR chaining), so no new backend code on any platform. Qt has no AES-with-IV API, and the third-party Qt AES libraries are unaudited.
- **Ready means a verified reply.** On connect the driver sends `R3_DEVICE_PROPS` and reports connected only when the reply decrypts and both checksums verify. A wrong key, unsupported firmware or no reply is a clean failure (logged, `errorOccurred`, disconnect), never a ready device producing garbage.
- **Event-driven start.** The first command goes out on the transport's `notificationsEnabled` for `FF01`, not after a settling timer (the Qt transport queues it behind the CCCD write; CoreBluetooth signals after the ack).
- **The codec is its own unit** (`difluidframe.{h,cpp}`): encode, decode, checksums, constants, result parsing — pure functions, tested against the trace. The driver holds link state only.
- **Failed readings name the reason.** `error_flags` maps to ten reasons (`r3_enum.dart` `localName`, English from `i18n/config/en.dart`; the R2's wording where it reports the same failure). The app tests a per-reason mask that the decompiled output does not carry, so bit = enum index is assumed until a live failure confirms it.
- **Battery is queried on connect** (`R3_DET_REG_BATTERY_STATUS`, func 3 / reg 15). The app never sends it, so whether the firmware answers is settled by a live probe before anything is built on it.
- **The R2's battery comes from the same encrypted protocol.** The R2 exposes FF01 beside AA01, and DiFluid's app speaks `DA DA` frames there under a second key/IV (pp+0x58918 / pp+0x58920) with its own padding (zeros to a multiple of 8, one more zero, then PKCS#7). Its heartbeat (func 10, reg 0) reply carries the battery at byte 5. Once FF01 notifications are on, the R2 reports its runs there (`R2_DET_REG_DET_RESULT`, func 3 / reg 6) and nothing on AA01, so the driver reads results from FF01: det_result 11 started, 0 a reading (TDS in `concentration_model_display0`, or `avg_result` on an averaged run), 2/3 a failure with the same four general codes as the `DF DF` class 2. The `DF DF` result handling stays for an R2 that does not switch.
- **The RS has no immediate power-off.** Its only power control is the auto-off timer (`R3_DET_REG_SETTING_POWEROFF_TIME`, reg 24), stored on the device: 1 = 3 min, 2 = 5 min, 3 = 10 min (option table at pool entry pp+0x5ac28).
- **Averaged measurement uses the base fallback** (a single measurement): `MEAS_AVG` takes no test count and the app never calls it.
- **One name classifier for every model.** `refractometerModelForName()` (`src/ble/refractometers/refractometermodel.h`) maps a name to R1 / RS (strict prefixes) or R2 (the existing heuristic). The driver factory, BLE discovery and the scale exclusion call it, and the review and connections services publish the saved model, so QML no longer matches names itself.
- **The sample temperature is saved with the reading** (`shots.drink_tds_temp_c`, migration 54). The review service refreshes its temperature property just before it emits a reading, and Remote Objects delivers the two in that order, so the page takes the temperature in its reading handler with no signal change.

## Risks / Trade-offs

- **The vendor's key is in Decenza's source.** It is an app-wide constant DiFluid ships in every copy of its app, not a per-user secret — the same position as the R1 driver's derivation. The decompiled material itself is not committed.
- **`brix` as TDS.** Confirmed on a water sample: the field matches the RS's own display. A high-TDS espresso reading has not been compared yet.
- **Live validation is one device, one firmware.** Unit tests cover codec + cipher + name matching offline; the live check was a single RS on V003-018.
- **Firmware variance.** Constants are from firmware `V003-018`. A firmware with a different key fails the device-info verification and is reported, not laundered into readings (the shared `MAX_PLAUSIBLE_TDS` gate is a second line).
- **Maintenance.** A reverse-engineered protocol with no vendor contract; DiFluid could change it. Accepted: the alternative is no RS support at all.
