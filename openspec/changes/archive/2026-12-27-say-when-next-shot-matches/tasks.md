# Tasks

## 1. Say when the next shot already matches

- [x] 1.1 `AdvisorNextShot::offer` lists the advised values the next shot has when it has them all, except right after an update; verify in `tst_profilemanager`
- [x] 1.2 `NextShotStrip.qml` shows them in one line, with a screen reader name; verify with the build's QML lint, then on screen in the simulator

## 2. Tell the advisor the next shot's settings

- [x] 2.1 Read the settings in `AdvisorNextShot`, only for the setup asked about, and put them in the payload both surfaces build; verify in `tst_profilemanager` and `tst_aimanager`
- [x] 2.2 Send them with a follow-up while the stored message stays as typed; verify in `tst_aimanager` with the real source
- [x] 2.3 Describe the field in the system prompt and define "moving" against it
- [x] 2.4 Score advice to keep the last shot's value as followed; verify in `tst_dialing_blocks`
- [x] 2.5 Correct the drip prediction's advice, which counted the drip twice, and keep field names out of replies
- [x] 2.6 Send the current system prompt in saved conversations, so they follow these rules too; verify in `tst_aimanager`

## 3. Finish

- [x] 3.1 Update `docs/CLAUDE_MD/AI_ADVISOR.md`. The manual needs no change: the window states this itself
- [x] 3.2 Build and run the full suite in Qt Creator
- [x] 3.3 With Jeff's yes to the provider calls, ask about a shot after changing the grind and check that the reply starts from the shot and names the grind to set back or keep
- [x] 3.4 After the rebuild, ask once more and check that the target weight is the yield wanted and no field name shows
- [x] 3.5 Build and run the full suite again after 2.6
