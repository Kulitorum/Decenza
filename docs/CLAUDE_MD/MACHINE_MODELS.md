# Machine models

Everything that differs between Decent's machines lives in `src/machine/models/`. The rest of the
app asks a `MachineModel` and never works out which machine it has.

```
controllers, QML, web client, MCP     "may auto calibration go above 1.8?"
        |
   DE1Device                          connection, queue, retries, current state
        |
   MachineModel                       values <-> bytes, firmware rules
        |
   De1Model, BengleModel              one class per kind of machine
```

| File | Holds |
|---|---|
| `machinemodel.h` | The interface: name, profile bytes, shot data, firmware family and rules, descale steps, register names for the log |
| `featureinterfaces.h` | What only some machines have: one interface and one state struct per feature |
| `machinemodels.{h,cpp}` | The one list of model numbers and names, Bluetooth names and USB ids; `forNumber()` picks the model |
| `profilewire.{h,cpp}` | The profile layout the machines share, given each one's number format |
| `de1/de1model.{h,cpp}` | The DE1's answers |
| `bengle/benglemodel.{h,cpp}` | The Bengle's answers |
| `bengle/bengleregisters.h` | The Bengle's own characteristic and registers, and their log names |
| `bengle/bengle<feature>.cpp` | The Bengle's bytes for one feature each |
| `../features/` | One controller per feature: reads it on connection, sends what the user asks for, logs its story |

The ids of shared USB chips are written once, in `src/usb/usbids.h`. An id that other makers' boards
also use needs the USB product name beside it. Android's `device_filter.xml` repeats the ids and
names, and `tst_usbdecentscale` fails when the two disagree.

## On connection

`DE1Device` reads the model number first and sends nothing in a machine's own format until it has the
answer: `finishIdentification()` subscribes to that machine's shot data (failing that ends the
connection) and sends the settings, and
the profile upload waits on `awaitingModel()`. The wake or sleep request and the tablet charger switch
are the same on every machine and go out at once. A machine that never answers (about 12 s) is treated
as a DE1, with a warning. The model is forgotten on disconnect and on a Bluetooth to USB switch.

## Rules

- **A model is pure.** No I/O, signals or state: values in, bytes or answers out. `DE1Device` does
  the sending. That is what lets a test check every byte without a machine.
- **Name the rule, not the build.** `reportsStandbySwitch(build)` rather than `build >= 1337` at the
  place that needs it. Build 0 means the machine has not reported one; each rule decides what that means.
- **Never ask which machine it is.** `scripts/check_machine_model_isolation.py` fails a PR that names
  a machine, or compares a build number, model number or model name, outside this folder and the
  simulator. Comparing a number with 0 ("has it told us?") is fine.
- **The model number decides**, from register `0x80000C`. A Bluetooth name, USB name or firmware
  build finds a machine or describes it, but does not identify it.

## Adding things

- **A firmware rule:** a pure virtual on `MachineModel`, answered by every model, with the evidence
  (de1app or Decaid file and line, or a measurement) in a comment at the answer.
- **A model number of a known machine:** a row in `machinemodels.cpp`, which also puts it in the
  Simulated Machine picker (Settings -> Debug, debug builds).
- **A machine:** a folder beside `de1/` with its `MachineModel`, picked in `forNumber()`. Take byte
  expectations in its tests from de1app or Decaid, never from our own output.
- **A register every machine has:** `DE1::MMR` in `src/ble/protocol/de1characteristics.h`, as before.
- **A register one machine has:** its `<machine>registers.h`, with a `RegisterInfo` row so the log names
  it and shows its unit. Log through `m_model->describeRegister()`, which finds both kinds.
- **A feature one machine has:** a small interface in `featureinterfaces.h` that turns a request into
  register writes and answers into a state, and a virtual on `MachineModel` that returns it or null
  (`cupWarmer()`). A controller derived from `ReportedMachineFeature` does the rest. If users see it,
  add the controller to `NativeMachineFeaturesServiceSource` in `main.cpp`: its snapshot then reaches
  the native and web QML, and is empty while the connected machine lacks the feature.
  In simulation the writes reach `DE1Simulator::writeRegister()`, where `simulatedbengle.h` acts on
  them with its own scaling, so a wrong write shows without a machine.
- **Data one machine sends:** an optional field on `ShotSample`, empty from the machines without it.
  Code that uses it asks whether the value is there, not which machine sent it.

## What nobody here has seen on a real Bengle

None of the Bengle code has run against one. Its bytes come from Decaid and de1app:

| Feature | Known from |
|---|---|
| Cup warmer, lights, clock and schedule | Decaid and de1app |
| Scale calibration, piston purge | Decaid only |
| Reading back the clock, the idle minutes and the schedule's on/off | Decaid's register table; neither app reads them |
| Purge support announced with bit `0x04` alone | Nobody: Decaid always sends `0x01` with it |

A value the app has no name for is shown and logged with its number.

## Reading a feature's story in a submitted log

Filter the log by `[DE1]`. Each feature then tells, under its own tag (`[cupWarmer]`, `[lights]`,
`[wakeSchedule]`, `[scaleCalibration]`, `[pistonPurge]`):

1. `The machine holds: ...` after connecting: what it reported, or that it did not answer.
2. What the user asked for, and how it ended. A warning means refused, unanswered, unknown, or a value
   that is not the one sent.

The `[MMR]` lines between them are the registers written and read, by name with the raw number.
Packed registers keep their raw value beside the words, so a wrong decoding can be seen in the log.
