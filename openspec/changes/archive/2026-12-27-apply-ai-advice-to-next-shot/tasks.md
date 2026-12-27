# Tasks

## 1. Work out, apply and undo the changes

- [x] 1.1 Share the check that tells a usable grind, RPM, dose or target weight from prose or a bad number, with adherence scoring as its other caller; verify with the existing adherence tests in `tst_dialing_blocks`
- [x] 1.2 Add `AdvisorNextShot`: the list of changes for a reply against the current setup, offered only when coffee, profile, equipment and recipe match; verify in `tst_ProfileManager` with grind and dose advised, nothing to change, grind in words, dose only under a ratio, and another recipe active
- [x] 1.3 Apply the list through `applyBrewSettings`, keeping a ratio as a ratio, and refuse while the machine is running or after the setup changed; verify in `tst_ProfileManager` the values set, temperature left alone, and nothing changed on a refusal
- [x] 1.4 Undo to the previous values while nothing else has changed; verify in `tst_ProfileManager` that every value comes back and that a later change withdraws Undo
- [x] 1.5 End Undo when a shot starts; verify in `tst_ProfileManager`

## 2. The strip in the AI windows

- [x] 2.1 Publish the offer and the update and undo actions with the AI window's state, for the window's shot or the last shot named in Continue Chat's conversation; verify in `tst_AIManager`, which already runs the real source, that a reply about an earlier shot is not offered and one about this shot is, and that both actions report their result to the client that asked
- [x] 2.2 Add one strip component, with a screen reader name for each change and button, and use it in `ConversationOverlay.qml` and the Continue Chat window; verify with the build's QML lint and `tst_qmlinventory`, then on screen in the simulator in both windows at tablet and phone width

## 3. The reminder

- [x] 3.1 Record the by-hand changes at each update, keep the first old value across updates, restore the previous reminder on Undo, and publish only what still applies to the setup; verify in `tst_ProfileManager` with a weight-only update, two updates, Undo, a recipe switch and back, and a grind changed since
- [x] 3.2 Add the "Before your next shot" dialog to `IdlePage.qml`, closed only by OK and hidden while another page is open; verify in the simulator that tapping outside and Escape do nothing, that a shot shows nothing over it, that the dialog is back afterwards and after a restart, and that OK in the web client closes it on both
- [x] 3.3 Add the "Remind me to make the AI's changes" switch beside "Ask how the shot tasted before chatting", on by default, discarding a waiting reminder when turned off; verify with `tst_settingspreferencesservice`, and that settings search finds it

## 4. Finish

- [x] 4.1 Describe the offer and the reminder in `docs/CLAUDE_MD/AI_ADVISOR.md`, and add a sentence or two to "Using the Dialing Assistant" in the wiki manual; verify both read correctly against the finished screens
- [x] 4.2 Build and run the full test suite in Qt Creator; verify it passes
- [x] 4.3 Ask the advisor about a simulated shot, tap Update next shot, and follow it through to the next shot; verify the recipe and Shot Plan show the new values

## 5. AI chat faults found in review

- [x] 5.1 Keep the shots of an earlier summary when a conversation is trimmed again; verify in `tst_AIManager` with six follow-ups about one shot
- [x] 5.2 Never save a question that failed, whether the window is closed or another question replaces it; verify in `tst_AIManager`, starting from a thread an earlier version saved with one
- [x] 5.3 Make "Remove shot data" work, and after Clear include the shot's data again and list the new conversation; verify in `tst_AIManager` what the next question carries and which conversation is most recent
- [x] 5.4 Build and run the full test suite in Qt Creator; verify it passes
- [x] 5.5 Shorten only what is sent and keep the conversation whole; verify in `tst_AIManager`, including a conversation 2.2.3 shortened
- [x] 5.6 Save and list a conversation only once it has an answer; verify in `tst_AIManager` with a first question that fails and with an empty conversation 2.2.3 listed
- [x] 5.7 Keep the shot's data attached until a question about the shot is answered; verify in `tst_AIManager` that the question asked in place of a failed one carries it
- [x] 5.8 Let AI Advice continue a conversation only MCP has used, and show what was added to it since; verify in `tst_AIManager`
- [x] 5.9 Reload the list after a restore from the backup list; verify the signal in `tst_BackupOperationPolicy`
- [x] 5.10 Build and run the full test suite in Qt Creator; verify it passes
- [x] 5.11 List a conversation only MCP has used when it is answered in the app, not when it is opened; verify in `tst_AIManager`
- [x] 5.12 Clear an error when another conversation is loaded or another question is sent
- [x] 5.13 Build and run the full test suite in Qt Creator; verify it passes
- [x] 5.14 Scroll AI Advice to each question and its answer; verify in the running app with two identical answers, a failed question replaced by another, and Retry after leaving the page
- [x] 5.15 Build and run the full test suite in Qt Creator; verify it passes
- [x] 5.16 Open Continue Chat in the AI Advice window (`ConversationOverlay.openMostRecent`) and remove its separate window; verify in the running app that it opens the latest conversation at its end, keeps the text while waiting, opens a long answer at its question, and that Clear, Back and leaving Settings with an unsent message still work
- [x] 5.17 Show no chat until the opened one has arrived, so another coffee's chat neither flashes nor leaves the window blank; verify in `tst_CustomWidgetHtml` and in the running app, from a long chat to a shorter one
- [x] 5.18 Build and run the full test suite in Qt Creator; verify it passes
- [x] 5.19 Keep a message typed in the phone editor when it is left with Back, show no error when Continue Chat opens during an answer, and leave the window open when Clear is refused; verify the kept message in `tst_CustomWidgetHtml` and the other two in the running app
- [x] 5.20 Build and run the full test suite in Qt Creator; verify it passes

## Workflow follow-up

- Archive this change as the last commit of its pull request.
- The check on a real DE1 rides the next beta, including a shot started from the group head while the dialog is open, and TalkBack on the strip and the dialog.
