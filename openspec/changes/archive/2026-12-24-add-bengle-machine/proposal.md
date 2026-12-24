# Proposal

## Why

Decent's Bengle speaks the DE1 protocol with its own profile format, shot data and built-in scale. Decenza accepts one over Bluetooth but treats it as a DE1: it sends profiles in the DE1 format, ignores the scale and milk probe, and would offer it DE1 firmware.

## What Changes

**First, DE1 code moves behind a machine-model layer, with no change in behaviour.** What is specific to one machine (profile encoding, shot data decoding, firmware build rules, model names, Bluetooth names and USB ids) is spread over several files today. It moves behind one interface, with the DE1 as its first implementation. The Bengle is the second. The rest of the app asks what the connected machine can do, never which machine it is, so later Bengle changes stay in the Bengle's own files. A build-free check keeps it that way.

Duplication and needless complexity found in the code being moved is removed in the same pass, not carried over.

**Then, Bengle support:**

- Recognise a Bengle by the model number it reports, before any setting or profile is sent to it. A Bengle on a USB cable is found too.
- Send profiles in the Bengle's format, and read its detailed shot data in place of the DE1's.
- Use the built-in scale as the scale, unless the user selects another one.
- Let the Bengle end the shot at the target weight when its own scale is in use. Decenza's learned stop timing does not apply to those shots. Profile steps that advance by weight stay with Decenza.
- When a milk probe is present, show its temperature while steaming and stop steam at a target milk temperature. A probe is optional; without one, steam works as it does today.
- Never offer a Bengle the bundled DE1 firmware.
- Let a debug build choose which model to simulate, a Bengle among them, so all of this can be used without the machine.
- In the web client, count every quick tap on a number box or a live -/+ button. Checking the milk target there showed that taps made before the host answered were lost, on every page.
- For a DE1, now that one place decides which scale is in use: automatic flow calibration works with a USB scale, the flow estimate keeps serving while a saved scale is away, a dropped scale is no longer announced as "connected Flow Scale", and MQTT reports a simulated scale as connected.

**Not included:** Bengle firmware updates, the raw EBus debug port, and pump shaping. Decaid limits firmware updates to testers, a failed one could leave a machine unusable, and nobody here can test it. No profile or screen in Decaid sets pump shaping.

The machine's own features (cup warmer, lights, on-machine schedule, scale calibration, piston purge) are the separate change `add-bengle-controls`, built on the same layer.

## Capabilities

### New Capabilities

- `bengle-machine`: recognising a Bengle, its profile format and shot data, the firmware rules applied to it, and the simulated Bengle.
- `integrated-scale`: the built-in scale as the active scale, taring it, and the machine ending the shot at the target weight.
- `milk-temperature-stop`: the milk probe reading and stopping steam at a target milk temperature.

### Modified Capabilities

- `firmware-update`: bundled firmware is offered only once the machine has reported its model, and never to a Bengle.
- `usb-device-discovery`: a Bengle on a cable is recognised by its USB identifiers and product name.
- `device-reconnect`: an external scale is not pursued while the built-in scale is the selected one.
- `settings-ui`: a setting that depends on the connected machine is hidden, on its tab and in search, while the machine lacks it.
- `stop-at-weight-learning`: a shot the machine stopped still settles for its final weight, but teaches nothing.
- `wasm-browser-client`: quick taps on a number box or a live -/+ button all count.
- `water-vessel-editing`: a hot water flow set during a pour lasts for that pour only.

## Impact

- **Evidence:** nobody on the project has a Bengle. The behaviour follows Decaid and de1app, whose code agrees on the profile format, shot data, stop weight, tare and milk target. Release notes will say that Bengle support is untested on hardware.
- **DE1 users:** the profile bytes sent to a DE1 do not change. On connect, settings wait for the model number, one short read.
- **Code:** the new layer (`src/machine/models/`); machine connection and decoding (`src/ble/`); profile encoding (`src/profile/`); USB discovery (`src/usb/`, `android/`); scale selection (`src/main.cpp`); shot timing and steam (`src/machine/`, `src/controllers/`); the firmware check, simulator, Steam and Settings screens, web client state and MCP tools.
- **Delivery:** one pull request. The DE1 move comes first in its own commits, with the full test suite passing before any Bengle code.
- **Data:** one new steam setting and two simulator settings. No database migration.
