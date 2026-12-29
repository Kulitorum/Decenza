# Tasks

## 1. Steam Health

- [x] 1.1 Move the Steam Health card from `SettingsCalibrationTab` to `SettingsMachineTab`, directly below Maintenance; verify Reset Baseline still works and the Calibration tab no longer has the card
- [x] 1.2 Regenerate the settings search index and its test snapshot; verify "steam health" opens the Machine tab
- [x] 1.3 Update where the wiki manual says Steam Health is; verify no entry still puts it on the Calibration tab

## 2. Cleaning profile on the machine

- [x] 2.1 Add the optional stand-in profile and `machineProfile()` to `ProfileManager`, used for upload, stop targets, group temperature and the shot latch; verify in `tst_profilemanager` that the machine receives it, and that the loaded profile, unsaved edits and dialed values are unchanged and uploaded again when it is cleared
- [x] 2.2 Show the machine's profile in the shot plan and the Espresso page title; verify the shot plan names the cleaning profile while it is on the machine (a cleaning run itself shows on the Backflush page, not the Espresso page)
- [x] 2.3 Hold off the active recipe's hot water and delayed steam heating, and read the machine's profile in the missing-scale check, the MQTT flag and the step exit weights; verify on the simulator that an americano recipe dispenses no water after a cleaning run (no test can construct `MainController`)

## 3. Count and reminder

- [x] 3.1 Add the count and reminder choice to `SettingsHardware`, settings backup and the AI `settings` tool, bumping `McpSurfaceVersion`; verify the backup round trip in the existing settings tests and with `scripts/check_mcp_tool_budget.py`
- [x] 3.2 Count saved shots, and on a cleaning run that reaches its last step reset the count and emit `cleaningRunFinished`; verify on the simulator with a saved shot, a finished run and one stopped early
- [x] 3.3 Work out when the reminder is due; verify with one table test covering Never, reaching the number, Later, the next wake, and cleaning after Later
- [x] 3.4 Add the Home reminder dialog; verify it closes on every screen when answered on one, and waits for the next-shot reminder (the wait checked by reading the binding, not run)

## 4. Backflush page

- [x] 4.1 Add the backflush state and its operations to `MaintenanceService`; verify on the simulator that finished runs are marked, an early stop is not, and leaving, choosing a recipe, sleep and steam each put the brew profile back
- [x] 4.2 Add `ProcedurePage` and `BackflushPage` on it, one step at a time, with each run on the page; register them for the app and the browser, and verify the build's QML gate passes
- [x] 4.3 Add the Backflush row with the count to the Maintenance card, and Reset count and the reminder choice to the Backflush page; verify "backflush" and "reminder" find the row in settings search
- [x] 4.4 Add a short Backflush entry to the wiki manual; verify it is 3 to 5 sentences

## 5. The other procedures

- [x] 5.1 Move Piston Purge and Built-in Scale Calibration onto the shared page; verify every text and button of the old pages is still there, and that Piston Purge is still offered only on a Bengle
- [x] 5.2 Move Descaling and Transport onto it; verify on the simulator a full run, a stop, Run Again, Done, Cancel, and that the heater hold ends with Done or Cancel
- [x] 5.3 Move the pressure and temperature calibrations onto it with their test profile as a stand-in, and delete the restore code and its browser route state; verify unsaved profile edits survive a calibration
- [x] 5.4 Remove Cancel from the Heater Calibration window; verify Done closes it

## 6. Integration

- [ ] 6.1 Run the full build and test suite through Qt Creator; verify all pass
- [x] 6.2 Do a backflush on the simulator in the app and a browser, with an americano recipe active, a dialed temperature and an unsaved profile edit; verify each run shows on the Backflush page, all three are intact afterwards, and no hot water ran
- [x] 6.3 Compare the pages with Beanie's and Nova's cleaning screens, wide and narrow, light and dark

## Workflow follow-up

- On a real DE1 in the next beta: start both runs from the group head, then make a shot without choosing the recipe again. Also a descale, a drain and a pressure calibration.
- Archive this change as the pull request's last commit.
- [ ] 6.4 Turn the steam heater off each time Descaling opens, not only the first; verify that opening it, going back, steaming and opening it again turns the heater off
