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
   De1Model                           one class per kind of machine
```

| File | Holds |
|---|---|
| `machinemodel.h` | The interface: profile bytes, shot data, firmware rules, descale steps |
| `machinemodels.{h,cpp}` | The one list of model numbers and names, Bluetooth names and USB ids; `forNumber()` picks the model |
| `profilewire.{h,cpp}` | The profile layout the machines share, given each one's number format |
| `de1/de1model.{h,cpp}` | The DE1's answers |

USB chip ids are written once, in `src/usb/usbids.h`. Android's `device_filter.xml` needs them as
well, and `tst_usbdecentscale` fails when the two disagree.

## Rules

- **A model is pure.** No I/O, signals or state: values in, bytes or answers out. `DE1Device` does
  the sending. That is what lets a test check every byte without a machine.
- **Name the rule, not the build.** `reportsStandbySwitch(build)` rather than `build >= 1337` at the
  place that needs it. Build 0 means the machine has not reported one; each rule decides what that means.
- **Never ask which machine it is.** `scripts/check_machine_model_isolation.py` fails a PR that names
  a machine, or compares a build or model number, outside this folder and the simulator. Comparing
  with 0 ("has it told us?") is fine.
- **The model number decides**, from register `0x80000C`. A Bluetooth name, USB name or firmware
  build finds a machine or describes it, but does not identify it.

## Adding things

- **A firmware rule:** a pure virtual on `MachineModel`, answered by every model, with the evidence
  (de1app or Decaid file and line, or a measurement) in a comment at the answer.
- **A model number of a known machine:** a row in `machinemodels.cpp`.
- **A machine:** a folder beside `de1/` with its `MachineModel`, picked in `forNumber()`. Take byte
  expectations in its tests from de1app or Decaid, never from our own output.
- **A register every machine has:** `DE1::MMR` in `src/ble/protocol/de1characteristics.h`, as before.
