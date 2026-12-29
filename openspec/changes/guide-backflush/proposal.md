# Proposal

## Why

Backflushing keeps the group head and its valve clean, but Decenza never says when it is due. The built-in Cleaning/Forward Flush x5 profile does the job, yet its steps are hidden in its notes, and loading it switches the recipe off. Steam Health, the other sign that a machine needs cleaning, is on a different settings tab from the Maintenance card. This is recommendation 8 of the `survey-decaid-skins` change.

## What Changes

- Steam Health moves from the Calibration tab to the Machine tab, directly below the Maintenance card.
- The Maintenance card gains **Backflush**: the shots since the last cleaning, for example "57 of 80 shots", **Run now**, **Reset count**, and how many shots until the reminder: 0 (Never) to 200 in steps of 5, 80 by default.
- When the count reaches the chosen number, Home shows a reminder with **Run now** and **Later**. **Later** asks again the next time the machine wakes.
- **Run now** opens one page with the cleaning steps, and puts Cleaning/Forward Flush x5 on the machine while it is open. Each run shows on the normal Espresso page, with its live graph and Stop button, and then returns to the steps.
- The recipe, profile, dialed values and unsaved profile edits stay as they were, and the machine has them back when the backflush is over.
- Any cleaning profile that runs to its last step starts the count again, whether it was started from the Backflush page or from Profiles.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `machine-maintenance`: the Maintenance card lists Backflush, with Steam Health below it; adds the cleaning count, the reminder and the backflush page.

## Impact

- `ProfileManager` can put a cleaning profile on the machine without loading it.
- `MaintenanceService` gains the backflush state and operations, the count and the reminder, so the tablet and the browser show the same thing.
- `MainController` reports a finished cleaning run, and an active recipe's own steps no longer follow one.
- `SettingsHardware` gains the count and the reminder choice, included in settings backup and the AI `settings` tool.
- `SettingsMachineTab` and `SettingsCalibrationTab`; a new `BackflushPage` and a reminder dialog on Home.
- The wiki manual's Maintenance, Steam Health and settings entries.
- No database change.
