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

Trace the [updater](../../src/controllers/firmwareupdater.cpp) with the
[packet helpers](../../src/ble/protocol/firmwarepackets.h).

1. Wait for the Sleep write acknowledgement. Suspend competing peripheral
   activity during flashing and ensure it resumes on terminal paths.
2. Subscribe to A009 before requesting erase of the inactive bank. Ignore stale
   notifications before the matching erase acknowledgement. Check both the
   completion notification path and hardware wait fallback.
3. Upload sequential A006 chunks. Progress counts acknowledged bytes. A full
   progress bar still requires verification. Subscribe to A009 again before
   verifying.
4. Start the verify response timeout on the exact verify request’s write
   acknowledgement. Reject abandoned writes. A late terminal reply after timeout
   can still apply to that attempt if a new one has not started.

## Interpreting A009

During verify, require `WindowIncrement == 0`, `fwToErase == 0`,
`fwToMap == 1` and `FirstError != FF FF FF`. The all-ones field can be an
echo. Intermediate offsets can be scan positions. Only a terminal response
with `FF FF FD` signals success. Other terminal offsets identify a failure.
Erase completion uses different criteria.

A physical device can continue running its old build until power cycled.
Check the reported version after reconnect. On failure capture the phase,
selected image, last acknowledged offset, A009 fields and disconnect reason
before diagnosing recovery. Dual-bank design alone cannot guarantee recovery.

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
