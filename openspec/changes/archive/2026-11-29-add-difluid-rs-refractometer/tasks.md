# Tasks

## 1. Finalize the protocol from the decompiled source and captured trace

- [x] 1.1 From `~/Development/difluid-rs-reverse/decompiled/CoffeeOS/device/command/r3_config.dart`, transcribe the func/reg bytes and response layouts the driver uses (`R3_DEVICE_PROPS`, `MEAS_SINGLE`, `MEAS_AVG`, `DET_REG_MEAS_RESULT`) as named constants with a source citation.
- [x] 1.2 From `device/command/command.dart` and `device/bluetooth.dart`, pin the `DA DA … 0A 0A` frame codec: the exact escape alphabet (what `FA` escapes, how a literal `FA`/`DA`/`0A` in the body is encoded) and the checksum/length field if any. Validate the codec against the captured frames in `~/Downloads/trace [Live].pklg`.
- [x] 1.3 Establish whether the RS performs a key exchange. Result: it does not — the trace's 18/82/18-byte frames are a device-info query, its reply, and a timezone write, all under the fixed app key.
- [x] 1.4 Pin the session cipher: AES mode (CBC vs CTR), key/IV size, and padding. Confirm by decrypting a captured post-handshake data frame to a well-formed response.
- [x] 1.5 Write the findings up as a short protocol reference comment block in the codec header, every constant sourced, mirroring the R2 section.

## 2. Crypto backend (reuse the app's existing libraries)

- [x] 2.1 Extend `decenza::aes128` (`src/ble/refractometers/aes128.{h,cpp}`) with AES-128-CBC encrypt/decrypt built on its existing single-block primitives. No new dependency or backend code.
- [x] 2.2 Move `aes128.cpp` into a narrow test library linked by the R1 and RS tests, so it is not compiled into two test targets.
- [x] 2.3 Unit test CBC against the captured trace (known ciphertext → known plaintext, and re-encrypting it).

## 3. Frame codec

- [x] 3.1 Implement the `DA DA` frame encode/decode (escaping, additive checksum, CRC-16/MODBUS, key-level byte) as its own unit (`difluidframe.{h,cpp}`), not inlined in the driver.
- [x] 3.2 Unit test the codec against the captured raw frames, including the frame with an escaped `0A` and the frame whose checksum is an unescaped `FA`, and a corrupted-frame rejection.

## 4. DiFluidRS driver

- [x] 4.1 Add the `DiFluidRS` UUID block (service `0x00FA`, char `FF01`) to `src/ble/protocol/de1characteristics.h`.
- [x] 4.2 Implement `src/ble/refractometers/difluidrs.{h,cpp}` as a `RefractometerDevice` sibling of `DiFluidR2` using `ScaleBleTransport`: connect → enable notifications → send `R3_DEVICE_PROPS` → ready only on a verified reply (else error + disconnect); `MEAS_SINGLE` on request; any measurement result (including device-initiated) emits `temperature`/`tdsChanged`/`measurementComplete`; apply `MAX_PLAUSIBLE_TDS`; drop unverifiable frames.
- [x] 4.3 Add `static bool isRSDevice(const QString& name)` (strict `DiFluid RS` prefix) and register `difluidrs.cpp` and `difluidframe.cpp` in the app `CMakeLists.txt` and the test wiring.

## 5. Discovery and scale-detection routing

- [x] 5.1 In `main.cpp`'s refractometer factory, select `DiFluidRS` when `DiFluidRS::isRSDevice(name)` (checked before the R2 fallback, like R1's prefix).
- [x] 5.2 In `BLEManager`, include `DiFluidRS::isRSDevice()` in the refractometer name-match (both `couldBeOtherSensor` and the discovery classification).
- [x] 5.3 In `ScaleFactory::isDifluidScale()`, exclude a name beginning with `DiFluid RS` (next to the existing `r2` exclusion), so the RS is never classified as a Microbalance scale.

## 6. Tests

- [x] 6.1 `tst_difluidr2` (the RS cases share its target): name matching (`isRSDevice` accepts `DiFluid RS 301324`, rejects R1/R2/scale names), the driver going ready on the captured device-info reply and staying not-ready on a corrupted one, a measurement result producing the expected TDS and temperature, and out-of-range rejection.
- [x] 6.2 Scale-factory test: `DiFluid RS 301324` is NOT detected as a DiFluid scale; `DiFluid`/`Microbalance` still are.
- [x] 6.3 Confirm the new test FILE earns its place (one new `tst_*.cpp`); otherwise fold into an existing refractometer test per the project's test-cost rule.

## 7. Documentation

- [x] 7.1 Wiki manual: the Shot Review sentence now names the R1, R2 and RS Extract and says the sample temperature is saved beside EY (wiki f51e7ec, 2026-11-28). One edited sentence, no new section.

## 9. More from the RS

- [x] 9.1 Map `error_flags` to named reasons and surface them instead of the generic failure text; test single and combined flags.
- [x] 9.2 Confirm the flag bit order live: a dry-prism reading reported flags 0x10 = "No liquid detected" (2026-11-28), shown in a dialog titled "Refractometer" rather than "Connection Error".
- [x] 9.3 Query battery status after the device-info reply and log it.
- [x] 9.4 Battery: firmware V003-018 answers (93 %, 4069 mV live). The last reported level shows on the Connections refractometer row and in the Read TDS pill (battery icon and percent, or "Charging"); the battery indicator is shared with the scale row.
- [x] 9.5 Save RS battery after shot review: the RS has no off command, so every connect sets its auto-off timer to the shortest option (3 minutes) and logs the device's echo.
- [x] 9.6 Live check: the echo confirmed 3 minutes, and the RS turned itself off about 3 minutes after leaving shot review (2026-11-28).

## 10. Shared refractometer surfaces

- [x] 10.1 One name classifier (`refractometermodel.h`) for the driver factory, BLE discovery, scale exclusion and both pages; the pages read the saved model from the review and connections services.
- [x] 10.2 Offer Auto Test only for the R2 (the R1 and RS have none).
- [x] 10.3 Let the review-page hunt reconnect a real refractometer under the DE1 simulator, as the manual scan already does.
- [x] 10.4 Save the sample temperature with each reading (`drink_tds_temp_c`, migration 54), clear it on a typed TDS, show it beside EY, and expose it as `drinkTdsTempC` over MCP.
- [x] 10.7 R2 battery: the R2 also speaks the encrypted frame protocol on FF01 under its own key and padding (captured trace). Each connect sends one heartbeat there; byte 5 of the reply is the battery (96 % in the trace, matching DiFluid's app). The codec is shared as `DiFluidFrame` with a per-model `Cipher`, and notification reassembly moved into it.
- [x] 10.8 Live check: the R2 answered Decenza's heartbeat with 95 % (2026-11-28, 18:56), one point below the 96 % DiFluid's app showed an hour earlier, which confirms byte 5.
- [x] 10.9 R2 reads over FF01: with FF01 notifications on, the R2 reports runs only there (`R2_DET_REG_DET_RESULT`). Live V230: det_result 11 = started, 0 = reading (TDS in concentration_model_display0; avg_result only on averaged runs), 2/3 = failure (a dry read gave 2/3 = "No liquid detected"); bat_power updates the battery on every result. Tests replay the captured dry read and a 1.52 % read. Live on the new build (19:04): a dry read showed "No liquid detected", a 1.49 % read arrived as 1.49 with temperature and battery, and a device fault showed as "Error 0x01".
- [x] 10.10 R2 on FF01 end to end: an R2 exposing FF01 is commanded there (Auto Test, °C, single and averaged reads, button test count, heartbeat), since it reports on the channel that last spoke to it; identity (DEVICE_PROPS: firmware @6, serial @38, model in qrcode @60) and the Auto Test read go there too, and Auto Test is written only when the device's value differs. DF DF is used only by an R2 without FF01. Every class 2/3 error reaches the user on both channels, worded once (`r2ErrorReason`); DF DF error packets carry class and code after a leading 00 (live: 00 02 03, 00 03 01).
- [x] 10.11 Live check on FF01 (2026-11-28, V230-EN): the R2 answered DEVICE_PROPS (serial, DFT-R102, V230-EN) and the empty-payload Auto Test read (on, so nothing was written); an Auto Test run on water reported det_result 11 then 0 with TDS 0.00, RI 1.33299, 20.2 °C, battery 94 %, and nothing went over DF DF. The run was outside the review page, so Decenza disconnected afterwards (existing rule in `synchronizeReviewSessions`). Read TDS on the review page sent R2_START_SINGLE over FF01 and the reading (0.00, water) reached the page. The R2 answered that start with two frames in one notification, which the assembler dropped; it now splits a notification at each 0A 0A DA DA, and a test replays the captured notification.
- [x] 10.5 Check the six-column measurements row at phone width in the web client. Done 2026-11-28 in the Wasm client at 375 × 812 with TDS 10.25, EY 20.6 and 20.5 °C: all six fields fit on one row, nothing clipped.

## 8. Validation

- [x] 8.1 Full local test suite green via `mcp__qtcreator__run_tests` (scope `all`).
- [x] 8.2 Live verification against the physical RS: connect, read TDS and temperature, confirm the review page populates and the `brix` field reads as TDS. Done 2026-11-28 on the desktop build (firmware V003-018): connected and verified in ~1 s, a water sample read 0.08 %TDS at 20.5 °C, RI 1.33313, matching the RS's own screen (0.08). The extra 39-byte-payload field (0.098) would have shown 0.10, so `brix` is the displayed value.
- [x] 8.3 Gate audit (`audit-code`, Claude Opus 5.5) clean: one High and seven Mediums fixed in 2b162ef35, report posted on the PR (2026-11-29). The stashed `difluid-rs-extract` probe is discarded after merge.
- [ ] 8.4 HELD for the beta (Jeff, 2026-11-29): an R2 reading of real coffee saves its sample temperature, and a re-read at the same temperature keeps it. Not verified before merge; check on the beta and fix there if it fails.
