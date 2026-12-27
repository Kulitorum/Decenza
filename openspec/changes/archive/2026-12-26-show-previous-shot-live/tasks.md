## 1. Settings

- [x] 1.1 Store the Earlier Shot choice, starting from Advanced Curves, and project it to the web client; verify with the settings, remote settings and preferences service tests
- [x] 1.2 Add the dropdown to the extraction view selector and to the Extraction View card in Machine settings; verify both places change the same setting in the running app
- [x] 1.3 Make the extraction view selector scroll when it is taller than the window; verify every option is reachable at 960x600

## 2. Earlier shots

- [x] 2.1 Move Genius Grind's picking rule to `ShotMerit` and call it from there; verify the existing grind calibration tests pass unchanged
- [x] 2.2 Find the previous and the best prior shot, recipe first, then beans and profile; verify with a test
- [x] 2.3 Read their curves off the main thread when a shot starts or the option changes during one; verify in the running app with simulated shots
- [x] 2.4 Send the curves in the live graph snapshot and drop them when the next shot starts; verify with a live graph service test

## 3. Graph

- [x] 3.1 Draw it behind the live curves, following the legend, and redraw it when the plot changes size; verify in the running app in the dark and light themes
- [x] 3.2 Stretch the time axis to its end; verify in the running app that a longer shot still grows past it
- [x] 3.3 Tint dropdown boxes with the text color; verify in the running app that the Earlier Shot box shows in the light theme and looks the same in the dark one

## 4. Finish

- [x] 4.1 Add the option to the wiki manual; verify the change is in the wiki clone, ready to push at merge
- [x] 4.2 Build and run the full test suite in Qt Creator; verify it passes
- [x] 4.3 Set recommendation 1 in `survey-decaid-skins` to point at this change; verify its Status and task 2.1

## Workflow follow-up

- Archive this change as the last commit of its pull request.
- The check on a real DE1 rides the next beta.
