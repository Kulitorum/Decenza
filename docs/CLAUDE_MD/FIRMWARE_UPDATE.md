# Machine firmware updates

Follow [hardware permissions](../../CLAUDE.md#safety-and-authorization).
The [Firmware tab](../../qml/pages/settings/SettingsFirmwareTab.qml) uses the
[bundled manifest](../../resources/firmware/manifest.json). Check the selected
channel, machine family and installed build. A successful version check alone
does not establish compatibility. The UI distinguishes upgrades, downgrades
and reflashing the same build.

## Validation and transfer

[The asset loader](../../src/core/firmwareassetcache.cpp) checks catalog metadata,
length, digest and [header structure](../../src/core/firmwareheader.h). A matching
board marker alone cannot verify the payload. Device-side verification is separate.

**Use [`buildChunk`](../../src/ble/protocol/firmwarepackets.h) for A006.**
Reversing the address bytes activated the pumps during a real flash.
If the protocol is unclear, compare [Decaid’s uploader](https://github.com/decentespresso/decaid/blob/c32f64fbad8da4f4f61ce562fd6e6ed7ff2cf3f1/lib/src/models/device/impl/de1/unified_de1/unified_de1.firmware.dart#L410-L435)
with Decenza’s implementation and tests. Erase and retry handling differ.

Follow [the transfer scenarios](../../openspec/specs/firmware-update/spec.md#requirement-three-phase-firmware-flash-procedure)
when changing [FirmwareUpdater](../../src/controllers/firmwareupdater.cpp).
Check `sendEraseRequest` on every platform. Exercise both early completion
and the missing-notification fallback. Keep competing writes suspended
during flashing and resume them on every terminal path.

## Interpreting A009

Use [the verification criteria](../../openspec/specs/firmware-update/spec.md#scenario-verify-response-decides-correctness)
only during verification. Erase replies echo the request’s `FirstError`.
Check late replies. A late verdict can resolve a timed-out
attempt until a new attempt starts.

For recovery, capture the phase, selected image, last acknowledged offset,
A009 fields, disconnect reason and reported build after reconnect. A full
progress bar alone cannot confirm the running firmware.

### Recovery checks

- The Firmware tab offers Retry, but `isFlashing` clears on failure. Verify
  the [required guards and retry banner](../../openspec/specs/firmware-update/spec.md#requirement-failure-recovery)
  across failure and restart.
- [ ] Simulate an abandoned erase or chunk write while notifications continue.
  `onFirmwareWriteAbandoned` handles only Sleep and verify. Check whether
  upload starts without erase confirmation or stalls waiting for a missing acknowledgement.

## Simulator behaviour

[Verify the live simulator](../simulation.md#enabling-simulation) before any
operation. [The simulated flash transport](../../src/simulator/firmwareflashsimulator.h)
applies a successful build locally without a physical power cycle.
[Updater tests](../../tests/tst_firmwareupdater.cpp) check that simulated work
does not write or subscribe on the physical transport. See also
[packet](../../tests/tst_firmwarepackets.cpp) and [asset tests](../../tests/tst_firmwareassetcachehelpers.cpp).

## Slow uploads

The [BLE timing summary](../../src/ble/firmwarewritetiming.h) separates dispatch,
Qt signal delivery, acknowledgement processing and the next dispatch gap.
`writeToQtSignal` includes platform, radio and device time. It cannot isolate
radio latency. Retry latency starts from the latest attempt while throughput
includes backoff. Compare equivalent windows and inspect retry count before
changing [queue behavior](BLE_PROTOCOL.md#shared-gatt-queue).
