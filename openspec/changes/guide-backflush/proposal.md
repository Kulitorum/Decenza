# Proposal

## Why

Backflushing keeps the group head and its valve clean, but Decenza never says when it is due. The built-in Cleaning/Forward Flush x5 profile does the job, yet its steps are hidden in its notes, and loading it switches the recipe off. Steam Health, the other sign that a machine needs cleaning, is on a different settings tab from the Maintenance card. This is recommendation 8 of the `survey-decaid-skins` change.

The other maintenance and calibration pages each look different, mostly as long pages of text. The pressure and temperature calibrations also load a test profile and put the user's own back afterwards, which loses unsaved profile edits.

## What Changes

- Steam Health moves from the Calibration tab to the Machine tab, directly below the Maintenance card.
- The Maintenance card gains **Backflush**: a row like the others that opens the Backflush page and shows the shots since the last cleaning, for example "57 of 80 shots". That page also has **Reset count** and how many shots until the reminder: 0 (Never) to 200 in steps of 5, 80 by default.
- When the count reaches the chosen number, Home shows a reminder with **Run now** and **Later**. **Later** asks again the next time the machine wakes.
- The Backflush page puts Cleaning/Forward Flush x5 on the machine while it is open. Each run shows on that page, on every connected screen and also when it is started at the group head: the profile's step name, the cycle, the time left, pressure, flow and Stop.
- Every maintenance and calibration procedure uses one shared page: its steps on the left, and the step to do now or the live run on the right. Backflush, Descaling, Transport, Piston Purge, Built-in Scale Calibration, and the pressure and temperature calibrations move onto it, with their safety rules unchanged.
- The pressure and temperature calibrations put their test profile on the machine the way Backflush does, show the machine's own reading in large type during the test, and have a Start button on machines that the app may start.
- Heater Calibration loses its Cancel button, which cancelled nothing.
- The recipe, profile, dialed values and unsaved profile edits stay as they were, and the machine has them back when the backflush is over.
- Any cleaning profile that runs to its last step starts the count again, whether it was started from the Backflush page or from Profiles.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `machine-maintenance`: the Maintenance card lists Backflush, with Steam Health below it; adds the cleaning count, the reminder, the backflush page and the page every procedure shares.
- `machine-sensor-calibration`: the test profile stands in on the machine instead of being loaded, and the run shows on the calibration page.

## Impact

- `ProfileManager` can put a built-in profile on the machine without loading it.
- `MaintenanceService` gains the backflush state and operations, the count and the reminder, so the tablet and the browser show the same thing.
- `MainController` reports a finished cleaning run, and an active recipe's own steps no longer follow one.
- `SettingsHardware` gains the count and the reminder choice, included in settings backup and the AI `settings` tool.
- `SettingsMachineTab` and `SettingsCalibrationTab`; a new `BackflushPage`, the shared `ProcedurePage`, and a reminder dialog on Home. `DescalingPage`, `TransportPage`, `PistonPurgePage`, `ScaleCalibrationPage` and `SensorCalibrationPage` are rewritten on it.
- The wiki manual's Maintenance, Steam Health and settings entries.
- No database change.
