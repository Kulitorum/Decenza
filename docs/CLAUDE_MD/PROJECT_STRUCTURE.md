# Finding the code

[Native startup](../../src/main.cpp) wires the host. The [browser entry](../../src/webclient/main.cpp)
connects a Wasm client. Both use [shared QML](SHARED_UI.md). For a feature,
start at the visible control, follow the service’s `.rep` contract to its
source, then look for the controller or storage operation it calls.

| Task | Start here |
|---|---|
| Screen or control | [Pages](../../qml/pages/), [components](../../qml/components/), [Theme](../../qml/Theme.qml), [navigation](QML_NAVIGATION.md) |
| Remote calls | [Facades, contracts and native sources](../../src/remote/), [shared inputs](../../cmake/shared_remote_inputs.cmake) |
| Device data | [DE1Device](../../src/ble/de1device.cpp), [transport](BLE_PROTOCOL.md), [models](MACHINE_MODELS.md), [simulator](../simulation.md) |
| Phase or stop | [MachineState](../../src/machine/machinestate.cpp), [WeightProcessor](../../src/machine/weightprocessor.cpp), [shot timing](../../src/controllers/shottimingcontroller.cpp) |
| Graph | [ShotDataModel](../../src/models/shotdatamodel.cpp), [renderers](../../src/rendering/), [chart measurements](PERFORMANCE_BASELINE.md) |
| Profile | [ProfileManager](../../src/controllers/profilemanager.cpp), [parsing and generation](../../src/profile/), [editor guide](PROFILE_EDITORS.md) |
| Saved or selected data | [Settings](SETTINGS.md), [recipes](RECIPES.md), [history](../SHOT_HISTORY.md), [review](../SHOT_REVIEW.md) |
| External clients | [ShotServer](SHOTSERVER.md), [MCP](MCP_SERVER.md), [advisor](AI_ADVISOR.md), [home automation](../HOME_AUTOMATION.md) |
| Tests and packaging | [Test targets](../../tests/CMakeLists.txt), [native build](../../CMakeLists.txt), [Wasm build](../../src/webclient/CMakeLists.txt), [CI](CI_CD.md) |

Machine telemetry and stop decisions run on the host. A graph update or browser
snapshot may be batched. When debugging timing, follow the original device
sample through the host decision before comparing display timestamps.
