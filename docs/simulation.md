# DE1 Simulation System

## Enabling Simulation

**Verify the connected host before touching a machine control.** In Wasm, check `GHCSimulatorService.ready && GHCSimulatorService.available`. The [host snapshot](../src/remote/ghcsimulatorservicesource.cpp) requires both live simulation mode and an attached simulator. On native, check `DE1Device.simulationMode` and the current session’s `Simulated DE1 attached` startup log. If you cannot confirm both conditions, treat the target as physical and follow [Safety and authorization](../CLAUDE.md#safety-and-authorization).

`Settings.app.simulationMode` is the preference for the **next launch**. Changing it can leave a physical machine connected until restart. The desktop Ctrl+D shortcut changes the live flag independently. Neither the saved preference nor the build type establishes where [device commands](../src/ble/de1device.cpp) go.

The simulator is included on desktop and in mobile Debug builds. See [SettingsApp](../src/core/settings_app.cpp) for defaults and [startup](../src/main.cpp) for attachment. Scale simulation is independent. A simulated machine can use a physical scale.

## What the simulator exercises

- [GHCSimulator](../src/simulator/ghcsimulator.cpp) models the group head buttons and LEDs. [DE1Simulator](../src/simulator/de1simulator.cpp) feeds machine states and shot samples into the normal telemetry path.
- Puck resistance changes as the puck wets and degrades. After saturation, output flow depends on pressure and a smooth rise in extraction efficiency. Use the [model constants](../src/simulator/de1simulator.h) and implementation for numerical expectations.
- [SimulatedScale](../src/simulator/simulatedscale.cpp) supplies weight and tare behavior for [stop tests](CLAUDE_MD/TESTING.md#stop-conditions). For update testing see [simulated firmware](CLAUDE_MD/FIRMWARE_UPDATE.md#simulator-behaviour).

## References

- [Coffee ad Astra - Puck Resistance Study](https://coffeeadastra.com/2021/01/16/a-study-of-espresso-puck-resistance-and-how-puck-preparation-affects-it/)
- [Espresso Aficionados - Pressure & Flow](https://espressoaf.com/info/flow_and_pressure.html)
- [itstorque - Espresso Simulations](https://www.itstorque.com/blog/2024_08_21_espresso_sims/)
- [Scott Rao - DE1 Pressure Profiling](https://www.scottrao.com/blog/2018/6/3/introduction-to-the-decent-espresso-machine)
