# Proposal

## Why

A Bengle has features a DE1 lacks: a cup warmer, coloured lights, a clock and wake schedule of its own, a built-in scale that needs calibrating, and a piston purge it may demand after transport. Without them in Decenza, an owner needs a second app, and a machine waiting for a purge will not make coffee.

## What Changes

- **Cup warmer:** switch it on and off, set its temperature, see the current one, and have it warm up before a scheduled wake.
- **Lights:** choose the front and rear colours for awake and asleep, with a live preview.
- **Schedule on the machine:** Decenza's existing Auto-Wake and Auto-Sleep settings are also stored on the Bengle, so they work with the tablet off. No new settings.
- **Scale calibration:** a guided page for calibrating the built-in scale with a known weight.
- **Piston purge:** a guided page, offered only when the machine reports that it supports it, and a notice when the machine requires it. Decenza never starts one by itself.
- **Logging:** a submitted log shows, for each of these features, what the machine reported, what the app sent and what the machine answered.
- Settings that need a feature are hidden, on their tab and in search, when the connected machine lacks it.

Each feature is one more entry in the Bengle's part of the machine-model layer from `add-bengle-machine`. That change must land first. A DE1 user sees no difference.

## Capabilities

### New Capabilities

- `cup-warmer`: heating cups on the machine, by hand and before a scheduled wake.
- `machine-lighting`: the machine's front and rear light colours.
- `machine-wake-schedule`: keeping the wake schedule and sleep time on the machine.
- `integrated-scale-calibration`: guided calibration of the built-in scale.
- `piston-purge`: guided piston purge and the notice that one is required.

### Modified Capabilities

- `bengle-machine`: the log explains what each feature did.
- `settings-ui`: a setting may depend on what the connected machine can do.

## Impact

- **Evidence:** cup warmer, lights and schedule follow both Decaid and de1app. Scale calibration and piston purge follow Decaid alone, as de1app has neither. Nobody on the project has a Bengle; release notes will say so.
- **Code:** the Bengle folder of the machine-model layer; the simulator; cards on Settings -> Machine and Calibration; two guided pages; the machine state for a purge; settings search conditions; web client state; MCP tools.
- **Data:** no migration and no new app settings. Temperature, warm-up, colours and calibration are kept by the machine.
