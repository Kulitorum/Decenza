# Machine status widgets

[MachineStatusSnapshot](../../src/widget/machinestatussnapshot.cpp) publishes
JSON for the phone’s home screen. For in-app widgets see [layout](../layout.md).

## Changing the snapshot

[The C++ serializer](../../src/widget/machinestatussnapshot.h) defines the
value type. Swift and Java copy the [transport keys](../../src/widget/widgetsharedkeys.h)
by hand. Check both copies when a key changes. Neither reader negotiates
`schemaVersion`, so keep older snapshots readable. Trace new fields through
serialization to both displays.

| Platform | Write path | Read path |
|---|---|---|
| iOS | [App Group bridge](../../ios/MachineStatusWidgetBridge.mm) | [snapshot parser](../../ios/widget/MachineStatusSnapshot.swift) and [WidgetKit view](../../ios/widget/DecenzaWidget.swift) |
| Android | [SharedPreferences writer](../../android/src/io/github/kulitorum/decenza_de1/MachineStatusWidget.java) | [widget provider](../../android/src/io/github/kulitorum/decenza_de1/MachineStatusWidgetProvider.java) |
| Desktop | `<AppDataLocation>/widget/machine_status.json` | Inspect the JSON for parity. |

The platform readers still map phase labels independently. Check both for any
change to [MachineState::Phase](../../src/machine/machinestate.h). Unknown phase
strings fall back to their raw labels.

## Verification

Use [snapshot tests](../../tests/tst_machinestatussnapshot.cpp). Check missing
and malformed input, disconnect, stale timestamps, absent temperatures and
small versus expanded layouts. A disconnected widget must not imply a live
temperature. Check last-shot updates only after persistence and ensure a
pending write cannot undo the final disconnected state on shutdown.

After a clean exit, expect Disconnected. For a connected snapshot with an old,
missing or invalid timestamp, check the [stale warning](../../openspec/specs/home-screen-widget/spec.md#scenario-stale-snapshot)
on the next refresh in both sizes.
