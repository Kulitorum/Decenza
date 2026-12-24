# Design

## Context

- **DE1 knowledge is spread out today.** Profile bytes are built inside `Profile` (`toHeaderBytes`, `toFrameBytes`). Shot samples are decoded inside `DE1Device::parseShotSample`. Firmware build thresholds sit in three files (`de1device.cpp`, `machinestate.cpp`, `maincontroller.cpp`), model names in two lists (`de1device.cpp`, `decentshotrecord.cpp`), and device names and ids in `blemanager.cpp`, `usbmanager.cpp`, `usbhotplug.h` and Java.
- **The model number arrives late.** `DE1Device::sendInitialSettings` asks for it after sending about ten settings, then signals `initialSettingsComplete` without waiting, so the first profile upload can precede the answer.
- **References.** Decaid `c32f64fb` (`doc/device-notes/bengle.md`, `lib/src/models/device/impl/bengle/`) and de1app `913c72d5` (`de1plus/bengle.tcl`, `binary.tcl`, `de1_de1.tcl`).
- **No hardware.** The simulator hands over decoded samples and never touches wire bytes, so bytes are proven by tests against both references.

### Protocol facts used here

| What | Value |
|---|---|
| Model number | register 0x80000C; 128 or higher is a Bengle |
| Profile header | version 2; maximum flow 12.0, sent as 120 |
| Pressure and flow in frames | value x 10, one byte (DE1: x 16) |
| Shot data | characteristic 0xA013 (serial letter `S`), 28 bytes, big-endian |
| Weight in shot data | signed, 1/16 g |
| Weight flow, milk temperature | 1/100; milk temperature 0 means no probe |
| Stop weight | 0x803864, grams x 100, 0 = off, kept across power cycles |
| Tare | 0x80388C, write 1 |
| Target milk temperature | 0x8038A8, C x 10, up to 85 C, 0 = off |
| USB | vendor 0x2E8A, product 0x000A, product name `Bengle`; interface 0 is the machine |

The DE1-format sample (0xA00D) is also sent by a Bengle. 0xA013 carries everything in it and more.

## Goals / Non-Goals

**Goals:**

- Everything specific to one machine lives in that machine's own files, for the DE1 as much as the Bengle.
- A Bengle change (new register, changed format, new feature) touches the Bengle folder, plus a controller and a screen only when it adds something a user sees.
- A DE1 receives the same bytes as before.

**Non-Goals:**

- Renaming `DE1Device` or the word "DE1" on screens. The class becomes the connection to any Decent machine. Its name is also part of the QML and web client contract, and a rename would isolate nothing.
- Running the app's own weight stop as a backup to the Bengle's. Both would act on the same scale, and the app's would end the shot before the machine's own calculation does.

## Decisions

### 1. A machine model translates; the device connects

```
   controllers, QML, web client, MCP
        |  "can this machine ...?"  /  "stop at 36 g"
        v
   DE1Device          connection, queue, retries, current state
        |  values <-> bytes and register writes
        v
   MachineModel       pure translation: no I/O, no signals, no state
      /        \
  De1Model   BengleModel
                 |-- integrated scale
                 |-- milk stop
                 `-- (add-bengle-controls adds one entry per feature)
```

- `MachineModel` answers: name, profile bytes, which characteristic carries shot data and how to decode it, firmware rules for a build, bundled firmware family, and register names for logs.
- Optional features are small interfaces reached from the model, such as `integratedScale()` and `milkTemperatureStop()`. They are null when the machine lacks the feature. Whether a feature exists is therefore the same fact as having code for it, and no list of flags can disagree with it.
- A feature interface returns register writes. `DE1Device` sends them through its existing queue, duplicate check and retries.
- Because a model is pure, every byte is testable without a transport.

*Alternatives:*
- A `BengleDevice` subclass of `DE1Device`. The machine is known only after connecting, so the object that QML, the simulator and the web client hold would have to be replaced mid-connection. It would also mix translation with the queue again.
- `if (isBengle)` at each place. Least code now, and exactly the spread this change removes.

### 2. Files

```
src/machine/models/
  machinemodel.h            interface, feature interfaces, firmware rules
  machinemodels.{h,cpp}     the one list: model numbers, names, Bluetooth names, USB ids
  profilewire.{h,cpp}       frame layout shared by both, given a number format
  de1/de1model.{h,cpp}
  bengle/benglemodel.{h,cpp}
  bengle/bengleregisters.h  addresses, scales, log names
src/machine/shotsample.h    ShotSample, moved out of de1device.h
src/ble/scales/integratedscale.{h,cpp}
```

The two profile formats share their layout and differ only in header version, header maximum flow and the pressure/flow number format. `profilewire` owns the layout and each model passes its format, so there is no second copy of the frame code. `Profile` stops knowing about bytes.

### 3. The DE1 moves first, byte for byte

Group 1 of the tasks moves the DE1 code and nothing else. Tests that hold expected bytes keep them and change only the call. The full suite must pass before the Bengle folder exists. The move also covers what the Bengle does not need changed, such as the descale schedule and the two model name lists, so the pattern is complete rather than partial.

**The move also simplifies.** Code that passes through group 1 is not carried over with its duplication. Already found:

| Today | After |
|---|---|
| Model names listed twice, in `de1device.cpp` (0 to 7) and `decentshotrecord.cpp` (1 to 5) | one list in the layer |
| The same four-byte register decode written out in five handlers of the register reply | one decode call |
| The USB ids of the DE1 and the scales written in three C++ headers and two Java files, besides the Android filter file | one C++ list; Java receives it; the filter file is checked against it |
| Heater settings written out twice in `sendInitialSettings`, once with fixed defaults for a missing settings object | one list |
| Four callers assemble the same steam, water and group values for `setShotSettings` | one function; each caller passes only what it changes |

Anything else met on the way is treated the same, within the files the move touches. Three limits: the bytes sent to a DE1 stay the same; text that leaves the app (upload model names, the version line) stays the same; and nothing a user can do is removed. The old 17-byte sample format of early DE1 firmware therefore stays. If a simplification would need one of these to change, Jeff decides first. He has decided one: shots uploaded to Decent now name the DE1XXL and DE1XXXL, which the shorter of the two name lists left out.

### 4. A check keeps other code out

`scripts/check_machine_model_isolation.py` joins the build-free per-PR job. Outside `src/machine/models/` and `src/simulator/`, it fails on an identifier containing "Bengle", on a comparison with a firmware build number, and on a comparison with a model number. Comments and user-visible text are ignored. Like the existing checks it carries a self-test, so it is proven able to fail.

### 5. Identify, then configure

On connect the device reads the model number alone, selects the model, and only then runs `sendInitialSettings`. On failure after the existing retries it proceeds as a DE1, which is what happens today when that read fails. A disconnect returns the device to "not identified". The Bengle's shot data characteristic is subscribed after identification; DE1-format samples are ignored from then on.

*Alternative:* detect 0xA013 during Bluetooth discovery, with no extra read. It does not work over USB, and two ways to identify a machine can disagree.

### 6. Firmware rules are named, per machine

The model answers three questions for a build: must a heating machine be prepared before maintenance, is the standby switch report trustworthy, and what is the automatic flow calibration limit. For a Bengle the answers are yes, no and 1.8. The first two are what Decaid and de1app do with one today. The third is the lower DE1 limit, because the Bengle's own is not known.

### 7. The built-in scale is an ordinary `ScaleDevice`

- `IntegratedScale` is fed from shot samples and tares through the device, so readouts, dose capture, hot water by weight, step exits and recording need no change.
- **It is selected like the Half Decent Scale on USB** (Jeff, 2026-12-24: preferred, but the user can select another). It is listed while its machine is connected, at the fixed address `machine:scale`, and is the saved scale once selected. Selecting another scale saves that one instead, and the choice lasts. The first connection selects it, which is what "preferred" adds to the USB rule: not being in the known scales yet is what marks a first connection, so no extra setting is needed.
- When the selected scale is not connected, the built-in scale takes the place that estimating from flow has on a DE1. This also differs from the USB scale, which has to be selected to be used at all.
- One class decides the active scale: the external one if connected, else the built-in one, else the flow estimate. `ScaleDeviceProxy` already forwards whichever scale that is, so listeners connect to it once. `main.cpp` repeats that wiring at about ten places today, and those go.
- It has its own type id in the scale vocabulary, so nothing falls back to a saved scale's learning.
- A weight sample may carry a measured flow. When it does, `WeightProcessor` uses it in place of its own slope. The Bengle zeroes its scale as the pour starts, and a slope across that step reads as strongly negative flow. de1app hit this and uses the machine's flow for the same reason.
- Automatic connects only ever pursue the saved scale, so saving the built-in one is what stops the pursuit of others. No separate rule is needed. The kind of a saved address (Bluetooth, WiFi, USB, machine, simulated) is read by one helper in place of the prefix tests repeated today.
- One consequence, the same as with a USB scale that is unplugged: someone who uses a DE1 and a Bengle with one tablet selects the scale again after changing machine.

### 8. Who stops the shot is decided once, at shot start

When the built-in scale is active at `espressoCycleStarted`, `WeightProcessor` is configured with no target weight, which turns off the app's stop and leaves step exits working. The machine's stop weight is written by one function that listens to the target weight, the active scale and the connection. It writes 0 when there is no target or an external scale is active. The decision holds until the shot is over: a scale that connects mid-shot would otherwise clear the machine's stop when the app has no target of its own. It is written again as each shot starts, since a cleared Bluetooth queue may have dropped it.

At the end of the shot, a machine stop counts as a weight stop when the cup is within `maxPlausibleDripG(flow)` of the target. That helper already bounds what a stop can still add: three seconds of the current flow, at least 5 g and at most 12 g. The shot then settles as an app stop does, with the learning step skipped. The Bengle does not say why a shot ended, so this is inferred, and never for a shot the app itself asked to end (Stop button, volume, MQTT, MCP). A stop at the machine near the target therefore reads as a weight stop.

### 9. Steam: the machine owns the temperature stop, time becomes the limit

The one function that assembles the machine's steam and water settings (decision 3) chooses the steam time: 120 s while the temperature stop is active, otherwise the pitcher's time. 120 s is the longest time the Steam page allows. The one-second time that `softStopSteam` sends to end a steam is unaffected.

*Alternative:* keep sending the pitcher's time, as de1app does. A 30 s pitcher would then cut the steam before the milk reaches the target, and the user would have to lengthen every pitcher by hand.

**Most machines will have no probe, and a DE1 may get one.** So the reading and the stop are separate, and neither is tied to the Bengle:

- *Reading:* a shot sample carries an optional milk temperature. No value means no probe. The Steam page, coach, web client and MCP look only at that value, never at the model.
- *Stop:* `milkTemperatureStop()` on the machine model turns a target into register writes. Only the Bengle has it today.

If a DE1 gains a probe that its firmware reports, `De1Model` fills in the same value and the same interface, and no screen changes. A separate Bluetooth probe would supply the same value from its own driver, with the app ending the steam. Neither exists, so nothing is built for them now.

The target is one setting in `SettingsBrew`, not one per pitcher: it depends on the drink, not the jug. de1app does the same, and its default (60 C) and range (30 to 85 C) are used here.

### 10. USB: names where ids are shared, first port on Android

- The Bengle's ids are those of any Raspberry Pi Pico-style board. The Android filter also names the product, so plugging in another board does not open Decenza.
- `AndroidUsbSerial` keeps the last serial interface pair it finds. On a Bengle that is a debug port. It must take the first.
- On a computer the three ports are probed one after the other with the existing `<+M>` probe, and only the machine answers. The scan used to try only the first port of a device. The name is used here too, but a missing or generic one ("USB Serial Device") leaves it to the probe, as in Decaid: Windows can report the driver's text, and de1app says a Bengle reports "USB Serial".
- Android's filter matches exact names only, so it lists the two that are known: "Bengle" (Decaid) and "USB Serial" (de1app). A Bengle that reports another name connects over Bluetooth.
- The DE1's chip is also in some scales, and a port can be open only once. On a computer the scale scan lost that race at launch and did not try again until a manual scan. The machine scan now hands the port over when the device is not a machine, as it already did on Android.

### 11. The simulator receives real register writes

In simulation, register writes go to the simulator as address and value, after the same repeat check and log line as on a real machine. The simulated Bengle therefore ends a shot or a steam only if the app wrote the right register with the right scale.

**Which model is simulated is a picker in Settings -> Debug** (Jeff, 2026-12-24), on the card with the Simulated Scale switch. That card already carries the `debug` condition, which hides it in release builds, on the tab and in search. Its rows come from the one list in `machinemodels.cpp`. A choice forgets the model and selects the new one, which is what a real reconnect does, so it takes effect at once and exercises the same path.

The simulated scale steps aside like any other scale: choosing the Bengle selects its built-in scale, and picking Simulated Scale in the Connections list brings that one back. Leaving Simulation Mode drops the built-in scale if it was still selected, and the first real scale in the list takes its place.

### 12. One UI for the connected machine

Jeff, 2026-12-24: only one machine's UI is in the running app. Three ways to meet it, in this order:

1. **Follow the data.** Show a control when its value or feature exists, as the milk temperature does. Nothing asks for the machine.
2. **A settings condition.** A card that belongs to one kind of machine names a condition in `SettingsSearchRegistry`, which hides it on its tab and in search together. `add-bengle-controls` uses the same for its cards.
3. **Two versions, one condition each,** when both machines need the thing but not the same controls. The firmware card is the only case so far: the DE1 card opens the update dialog; the other shows the installed build. The dialog itself is DE1-only and has no branches for other machines.

A disabled control or a "not available on this machine" row inside a DE1 screen does not meet the rule. With no machine connected the DE1 screens show, as today, because the model is unknown then.

### 13. Quick taps in the web client

Found while checking the milk target live, and approved by Jeff on 2026-12-24 for this change: a tap started from the last value the browser had received, so taps made before the host answered were lost.

- **Live -/+ buttons send a step** ("one degree up"), not a value, and a step may be sent while earlier ones are unanswered. The steam service used to refuse any second request, Stop included; steps and Stop now go through. The espresso, flush and hot water pages dropped a second step themselves.
- **Number boxes hold the number.** `ValueInput` has one input for it, `saving`. While it is true the box shows and steps from the committed number, keeps a newer one back, and sends the latest when the save ends. A refused save falls back to the host's value. A change that is not the echo of its own save means the box now shows something else, and drops what was waiting. Nothing around the box may be turned off by the save either: the steam page's column was, and swallowed the taps.
- **Such a box saves once, on release.** Several settings boxes used to save on every step of a drag and refuse those that came during a save, so a drag could end on the wrong number.
- **Flush and Hot Water** edit a local draft, so the draft does the holding (`SharedPresetDraft`). After a refused save nothing follows by itself, because the draft may be out of date and the user is asked.
- **The host publishes before it replies.** The steam service answered "saved" first and published the new value and revision a moment later, so a box would have flashed the old number and the next save would have been refused.

## Risks / Trade-offs

- **[Nobody can test on a Bengle]** → Byte tests against both references, one log line with everything the machine reports at connection, and a plain statement in the release notes.
- **[Moving DE1 code could change a DE1]** → Existing byte tests keep their expected values; the move is separate commits that pass the full suite; it rides a beta before a release.
- **[The machine may not stop at the target, for example with an uncalibrated scale]** → The user's stop button works as on a DE1, and the profile's own end still applies.
- **[Weight format has changed before]** (August 2026, no version marker) → A Bengle on older firmware would show about twice the real weight. The logged build identifies it. Both references support only the current format.
- **[A weight stop is inferred]** → A shot the profile ends within a few grams of its target is recorded as a weight stop. The yield is right either way.
- **[120 s limit with the probe out of the milk]** → Steam can run longer than the pitcher's time. The page shows the milk temperature, which then stays flat.
