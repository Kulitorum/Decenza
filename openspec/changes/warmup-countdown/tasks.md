## 1. Measure

- [x] 1.1 Time warm-ups, keep their history and count down in `WarmupTimer`; verify with `tst_MachineState`
- [x] 1.2 Remove the warm-up code from `SettingsAutoWake` and `MachineState`; verify that the power status still reports the average, and with the full suite

## 2. Show

- [x] 2.1 Show the time left beside "Heating" in the Machine Status widget, and let a screen reader follow it; verify the text at a few values with the widget rendered off-screen
- [x] 2.2 Send the time left to the web client; verify with `tst_MachineUiSnapshot`

## 3. Finish

- [x] 3.1 Build and run the full test suite in Qt Creator; verify it passes
- [x] 3.2 Set recommendation 2 in `survey-decaid-skins` to point at this change; verify its Status and task 2.2

## Workflow follow-up

- Archive this change as the last commit of its pull request.
- The check on a real DE1 rides the next beta.
