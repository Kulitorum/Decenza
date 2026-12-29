# Device transport and recovery

For packet layouts see [DE1 BLE](../DE1_BLE_PROTOCOL.md). For model-specific
behavior see [machine models](MACHINE_MODELS.md).

## Shared GATT queue

[BleGattQueue](../../src/ble/blegattqueue.h) serializes GATT operations across
peripherals. Qt’s per-controller ordering cannot prevent scale discovery from
interfering with DE1 notification setup. A connected controller can still lack
state, shot samples or water notifications.

- Queue discovery, reads, writes and descriptor changes. A connection attempt
  is separate because it can hold up all established devices.
- Dispatch the next operation on completion. Match the correct requester and
  operation. A priority write still waits for the in-flight operation.
  Preserve connection setup when cancelling unrelated work.
- Keep retry policy with the operation. [BleTransport](../../src/ble/bletransport.h)
  documents the DE1 retry budget. Applying that budget to a dead accessory
  can starve machine control. Check actual hardware response limits before
  changing discovery or write timeouts.
- Test interleaving, disconnect, queue clearing and stale completions in
  [queue tests](../../tests/tst_blegattqueue.cpp).

## Diagnosing a silent link

In [BleTransport::evaluateLinkLiveness](../../src/ble/bletransport.cpp),
an abandoned write and missing inbound traffic together indicate a dead link.
A transient write failure or quiet period alone is inconclusive. Incoming read
responses count as activity. Teardown signals disconnection to the existing
reconnect path.

[BLEManager](../../src/ble/blemanager.h) persists the dual-HIGH failure latch
across reconnects. Check detection epoch and policy mode before diagnosing a
BALANCED link. Observe mode can override a latch without erasing it.
An epoch change reclassifies devices and can expose them to the original fault.

## Profile uploads

[DE1Device](../../src/ble/de1device.cpp) compares acknowledged frame identifiers
with the queued sequence, including extensions and tail. A write count can hide
a dropped, duplicate or reordered frame. Check the header and, for a combined
upload and start, the requested-state acknowledgement. Check resulting machine state separately from transport acknowledgements.

Check [profile upload tests](../../tests/tst_profileupload.cpp) for mismatch,
timeout, cancellation, supersession and disconnect. Firmware transfers have a
[separate verification protocol](FIRMWARE_UPDATE.md).

## Refractometers

[DiFluid R2](../../src/ble/refractometers/difluidr2.cpp) uses the action in
the response. A physical-button measurement can look like an app request.

| Action | Result | End |
|---|---|---|
| Single (0) | Individual packet 2 | Result |
| Average (1) | Packet 3, ignoring intermediate individual tests | Status 6 |
| Loop (3) | Packet 2 on each pass | Status 9 |

Progress, including status 10, restarts the hardware silence watchdog. A long
measurement can still be live. Check [R2 tests](../../tests/tst_difluidr2.cpp)
and [review ownership](../SHOT_REVIEW.md#1-review-and-editing).
The [RS driver](../../src/ble/refractometers/difluidrs.cpp) has no verified
command for writing dose, beverage weight or extraction yield back to its history.
**Never write to RS register 3/23.** The [RS investigation](https://github.com/Kulitorum/Decenza/pull/2272)
identified it as the calibration table.

## Other hardware paths

- [WiFi discovery](../../src/network/wifiscalediscovery.cpp) can browse stale
  instances that never resolve. Account for duplicate names, missing TXT fields
  and prefixed firmware versions. [MdnsResolver](../../src/network/mdnsresolver.cpp)
  selects the backend. Check `NSBonjourServices` on both Apple platforms and
  the [network measurements](../WIFI_SCALE_MDNS.md) before attributing loss.
- [SteamHeaterPolicy](../../src/controllers/steamheaterpolicy.cpp) resolves
  pitcher and recipe behavior. An explicit heating request can override Heater
  off. The removed calibration experiment found pressure stability alone could
  select wet or weak steam. See its [postmortem](https://github.com/Kulitorum/Decenza/blob/a5cc6f77c5afc4ca812a750a405c6226dc50a600/docs/CLAUDE_MD/STEAM_CALIBRATION.md).
- [Smart battery charging](../SMART_BATTERY_CHARGING.md) covers charger writes.
