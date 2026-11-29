# Proposal

## Why

The DiFluid RS Extract (model DFT-RS01) is DiFluid's current TDS refractometer, sold as the successor to the R2 Extract. Decenza supports the R1 and R2 but not the RS: because the RS advertises a name containing "difluid", the scale factory misclassifies it as a DiFluid Microbalance scale, and the connection fails with *"DiFluid RS … does not look like a DiFluid scale."* An owner cannot read TDS from an RS at all.

Unlike the R2 (which speaks a plaintext `DF DF` protocol), the RS encrypts all BLE traffic with AES-128-CBC. That protocol is undocumented by DiFluid. It was recovered for this change by decompiling DiFluid's CoffeeOS Android app and checked against a captured connect+measure trace: the key and IV are fixed constants in the app, shared by every RS, and there is no key exchange — so Decenza can drive the RS offline, with no DiFluid account, server call, or device binding.

## What Changes

- Add a new `DiFluidRS` refractometer driver (a sibling of `DiFluidR2`, **not** a modification of it — the wire protocols are incompatible), implementing:
  - the AES-128-CBC cipher (fixed key/IV) applied to every frame,
  - the `DA DA … 0A 0A` frame codec (`FA` byte-escaping, additive checksum, inner CRC-16/MODBUS) on GATT service `0x00FA`, characteristic `FF01`,
  - a connect-time device-info query whose reply must decrypt and verify before the device is reported ready,
  - the "R3" register commands it needs: device info and single measure (the register map for averaged measure, temperature, battery, history and settings is recorded, not driven).
- Route a device whose advertised name matches `DiFluid RS *` to the refractometer discovery/connect path (alongside R1 and R2).
- Exclude `DiFluid RS *` from scale detection so it is never misclassified as a DiFluid Microbalance scale. **(Fixes the "does not look like a DiFluid scale" error.)**
- The RS emits the same `tdsChanged` / `temperature` signals as the R1/R2, so existing TDS-capture, averaged-measurement, and review-page behaviour apply to it unchanged.
- Tests for the frame codec and cipher (against the captured frames), the ready-on-verified-reply path, name matching, and scale-detection exclusion.
- A short wiki manual entry noting the RS is supported.

The reconstructed protocol is documented in `design.md`; a captured connect + measure trace is the test oracle.

## Capabilities

### New Capabilities
- `refractometer-difluid-rs`: the DiFluid RS Extract driver — advertised-name matching, the fixed-key AES-128-CBC cipher, the `DA DA` frame codec, the verified-reply ready gate, and the R3 measure command that produces `tdsChanged`/`temperature` readings.

### Modified Capabilities
- `refractometer-tds-capture`: a reading's sample temperature is saved on the shot and shown beside EY (all models).

The "RS is a refractometer, not a scale" behaviour — excluding `DiFluid RS *` from DiFluid scale detection, mirroring the existing R2 exclusion — is owned by the new `refractometer-difluid-rs` capability (its first requirement), not by `scale-type-identity` (which governs canonical type-id keying, a different concern). The `ScaleFactory::isDifluidScale()` edit is an implementation detail of that requirement.

## Impact

- **New code**: `src/ble/refractometers/difluidrs.{h,cpp}`; its registration in `main.cpp`'s refractometer factory and in `BLEManager`'s refractometer name-matching; a `DiFluidRS` UUID block in `src/ble/protocol/de1characteristics.h`; the frame-codec and session-cipher helpers.
- **Modified code**: `ScaleFactory::isDifluidScale()` (exclude `DiFluid RS *`); `BLEManager` discovery classification; `src/ble/refractometers/CMakeLists.txt` / test wiring.
- **Crypto**: AES-128-CBC built on the existing `decenza::aes128` block primitives. No key agreement, no new dependency.
- **Shared changes, all models:** one refractometer name classifier replaces per-driver name checks; Auto Test is offered only for the R2; the review-page hunt runs under the DE1 simulator; and each reading's sample temperature is saved (schema 54) and shown beside EY. No change to `refractometer-averaged-measurement`.
- **Supersedes** the throwaway `difluid-rs-extract` experimental branch (an R2-reuse probe), which is stashed, not merged.
- **Hardware-gated validation**: live verification requires a physical RS; recorded against the captured trace until then. In particular, the app reports the result's `brix` field as TDS; only a real reading confirms that number is TDS.
