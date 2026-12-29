# Machine models

[DE1Device](../../src/ble/de1device.cpp) owns connection state and I/O.
[MachineModel](../../src/machine/models/machinemodel.h) converts values,
encodes bytes and answers firmware and capability questions. Keep model
implementations free of transport state so tests can use recorded inputs.

## Identification

Bluetooth names and USB IDs help find a device. The model register determines
the selected model through [MachineModels::forNumber](../../src/machine/models/machinemodels.cpp).
During identification, hold model-dependent settings and profile uploads.
`finishIdentification` sets up any model-specific shot subscription and sends
initial settings. If the read expires with an unknown model, the device warns
and continues with DE1 behavior. A zero model number still means unknown.
Check disconnect, transport switch and delayed replies in
[MMR tests](../../tests/tst_de1device_mmrreads.cpp).

## Changing behavior

| Change | Where it belongs |
|---|---|
| New model or build-dependent behavior | Add the answer in [models](../../src/machine/models/). Name the capability at the caller. Specify how an unknown firmware build behaves. |
| Shared packet format | [Profile wire encoding](../../src/machine/models/profilewire.cpp) or [shared registers](../../src/ble/protocol/de1characteristics.h). |
| Model-only register | Its model’s register definitions. Include a descriptive log name and unit. |
| Optional control | [Feature interfaces](../../src/machine/models/featureinterfaces.h), a [feature controller](../../src/machine/features/) and [the host service](../../src/remote/machinefeaturesservicesource.cpp). An absent interface means unavailable. |
| Optional measurement | Carry presence in the sample and test it at the consumer. |

[The isolation check](../../scripts/check_machine_model_isolation.py) detects
model and firmware comparisons outside the model layer and simulator.
Use independent byte expectations from captures or reference implementations.

## Bengle evidence

[The simulator](../../src/simulator/simulatedbengle.h) provides an independent
register implementation. The initial implementation used Decaid and de1app
for lights, warmer, clock and schedule, and Decaid for scale calibration and
piston purge. Real hardware confirmation was outstanding at handoff. In
particular, check clock and schedule readback and purge capability bit `0x04`
without `0x01`. See [device checks](../plans/2026-12-29-device-checks.md).

Filter [logs](LOGGING.md) by `[DE1]` and the feature tag. Compare reported
state, requested changes and the readback. Use intervening MMR records to
check register names, raw packed values and units. Distinguish unsupported
hardware, a missing reply and a different returned value.
