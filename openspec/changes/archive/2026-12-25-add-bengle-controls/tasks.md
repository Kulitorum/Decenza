# Tasks

Starts after `add-bengle-machine` has landed. Builds and tests run through Qt Creator, asking first. Each feature group is one commit or more and leaves the suite passing.

## 1. Shared groundwork

- [x] 1.1 Add the feature registers and their log names to `bengleregisters.h`. Verify: the isolation check passes; each address is compared with both references.
- [x] 1.2 Add one settings condition per feature to `SettingsSearchRegistry`, following the connected machine. Verify: `settings_search_index.py` self-test accepts them; a card with one is absent, and not searchable, with a DE1 or no machine.
- [x] 1.3 Log each answer to a register read in `DE1Device`, dropping unchanged repeats, and log unnamed machine states and sub-states with their number. Verify by test: an answer without its own handler is logged with name, raw number and unit; a repeat is not; state 0x17's number appears before 6.1 names it.
- [x] 1.4 Add one helper that reads a kept value back after a write and warns when it differs, used by every feature. Verify by test: a value the machine did not take, and a read it does not answer.

## 2. Cup warmer

- [x] 2.1 Add the feature interface, Bengle translation and controller. Verify by test: write order for both directions of warm-ahead, no reading shown as unknown, fault, and no switch-on at connection. Verify the log: values on connection, a target the machine did not take, a sensor fault, and no new lines from an unchanged poll.
- [x] 2.2 Add the card to Settings -> Machine, polling only while visible. Follow `SHARED_UI.md` and `ACCESSIBILITY.md`; translate text. Verify: temperatures follow the user's unit; the hint appears without an Auto-Wake day.
- [x] 2.3 Add state and an action to the MCP tools within the budget; bump `McpSurfaceVersion`. Verify: `check_mcp_tool_budget.py`.
- [x] 2.4 Model it in the simulated Bengle: heats only when awake and idle, off after a restart.

## 3. Lights

- [x] 3.1 Add the feature interface, Bengle translation and controller. Verify by test: a save writes only the chosen colour, a failed read blocks saving, preview skips repeats, and closing restores the pair for the current state. Verify the log: the four colours on connection, and which colour failed to read or save.
- [x] 3.2 Add the card with `ColorEditor`. Verify: a drag sends one preview, at its end.
- [x] 3.3 Model it in the simulated Bengle.

## 4. Schedule on the machine

- [x] 4.1 Write the function that builds periods from the settings. Verify by test: Sunday numbering, Stay awake on and off, Auto-Sleep Never, periods across midnight including Saturday to Sunday, a 720-minute period, and no days.
- [x] 4.2 Send clear, clock, periods and enable, and the idle minutes, on connection and on change; set the clock with each sleep the app sends. Verify with `MockTransport`: order, bytes against de1app's packing, and nothing sent to a DE1. Verify the log: periods as days and times, the clock sent and the clock read back, and a schedule the machine did not switch on.
- [x] 4.3 Model the clock and periods in the simulated Bengle, including warm-ahead. It keeps the idle minutes but does not act on them: a machine does so only while no app is connected, and the simulated one always has the app.

## 5. Scale calibration

- [x] 5.1 Add the feature interface, Bengle translation of the packed state, and controller. Verify by test: every step, sensor and problem value, an unknown value, a refused command, and cancel on leaving. Verify the log: each step with its raw state, and a refusal with the state before and after.
- [x] 5.2 Add the guided page and its row on Settings -> Calibration. Verify: Start is unavailable unless awake and idle; every problem has text saying what to do.
- [x] 5.3 Model it in the simulated Bengle, with one failing measurement.

## 6. Piston purge

- [x] 6.1 Add state 0x17 and its sub-states as a machine phase that counts as an operation. Verify: phase tests; auto-sleep pauses; every place that switches on phases handles it.
- [x] 6.2 Add the feature interface, Bengle translation and controller. Verify with `MockTransport`: no support, no answer, support; only bit 0x04 written; each status re-read; a failed read keeps "required"; no start is ever sent without the user. Verify the log: the raw support bits, each status in words and raw, each stage, and a start the machine ignored.
- [x] 6.3 Add the guided page, the Maintenance row and the notice. Verify: each result has text; an unknown one is shown as unknown.
- [x] 6.4 Model it in the simulated Bengle, with an environment variable that starts it with a purge required, as Decaid's simulator has.

## 7. Finish

- [x] 7.1 Ask Jeff to start the desktop app with the simulated Bengle. Walk through each card and page, and the same cards in the web client. Repeat Settings with a simulated DE1: nothing new appears. Then read the session's log filtered by `[DE1]`: each feature's story can be told from it alone.
- [x] 7.2 Manual: a few sentences each for the cup warmer, lights, scale calibration and piston purge, and one on the schedule working with the tablet off.
- [x] 7.3 Add the features to `docs/CLAUDE_MD/MACHINE_MODELS.md`, what is known from one reference only, and how to read a feature's story in a submitted log.
- [x] 7.4 Run the full suite in Qt Creator and all build-free checks.

## Workflow follow-up

- Release notes state that these features are untested on hardware, and ask an owner to send a log.
- Before merge: clean `audit-code` report, Codex threads resolved, then `openspec archive add-bengle-controls --yes` as the final commit.
