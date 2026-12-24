# Tasks

Starts after `add-bengle-machine` has landed. Builds and tests run through Qt Creator, asking first. Each feature group is one commit or more and leaves the suite passing.

## 1. Shared groundwork

- [ ] 1.1 Add the feature registers and their log names to `bengleregisters.h`. Verify: the isolation check passes; each address is compared with both references.
- [ ] 1.2 Add one settings condition per feature to `SettingsSearchRegistry`, following the connected machine. Verify: `settings_search_index.py` self-test accepts them; a card with one is absent, and not searchable, with a DE1 or no machine.

## 2. Cup warmer

- [ ] 2.1 Add the feature interface, Bengle translation and controller. Verify by test: write order for both directions of warm-ahead, no reading shown as unknown, fault, and no switch-on at connection.
- [ ] 2.2 Add the card to Settings -> Machine, polling only while visible. Follow `SHARED_UI.md` and `ACCESSIBILITY.md`; translate text. Verify: temperatures follow the user's unit; the hint appears without an Auto-Wake day.
- [ ] 2.3 Add state and an action to the MCP tools within the budget; bump `McpSurfaceVersion`. Verify: `check_mcp_tool_budget.py`.
- [ ] 2.4 Model it in the simulated Bengle: heats only when awake and idle, off after a restart.

## 3. Lights

- [ ] 3.1 Add the feature interface, Bengle translation and controller. Verify by test: a save writes all four, a failed read blocks saving, preview skips repeats, and closing restores the pair for the current state.
- [ ] 3.2 Add the card with `ColorEditor`. Verify: a drag sends one preview, at its end.
- [ ] 3.3 Model it in the simulated Bengle.

## 4. Schedule on the machine

- [ ] 4.1 Write the function that builds periods from the settings. Verify by test: Sunday numbering, Stay awake on and off, Auto-Sleep Never, periods across midnight including Saturday to Sunday, a 720-minute period, and no days.
- [ ] 4.2 Send clear, clock, periods and enable, and the idle minutes, on connection and on change; set the clock before each sleep the app sends. Verify with `MockTransport`: order, bytes against de1app's packing, and nothing sent to a DE1.
- [ ] 4.3 Model the clock, periods and idle sleep in the simulated Bengle, including warm-ahead.

## 5. Scale calibration

- [ ] 5.1 Add the feature interface, Bengle translation of the packed state, and controller. Verify by test: every step, sensor and problem value, an unknown value, a refused command, and cancel on leaving.
- [ ] 5.2 Add the guided page and its row on Settings -> Calibration. Verify: Start is unavailable unless awake and idle; every problem has text saying what to do.
- [ ] 5.3 Model it in the simulated Bengle, with one failing measurement.

## 6. Piston purge

- [ ] 6.1 Add state 0x17 and its sub-states as a machine phase that counts as an operation. Verify: phase tests; auto-sleep pauses; every place that switches on phases handles it.
- [ ] 6.2 Add the feature interface, Bengle translation and controller. Verify with `MockTransport`: no support, no answer, support; only bit 0x04 written; each status re-read; a failed read keeps "required"; no start is ever sent without the user.
- [ ] 6.3 Add the guided page, the Maintenance row and the notice. Verify: each result has text; an unknown one is shown as unknown.
- [ ] 6.4 Model it in the simulated Bengle, with an environment variable that starts it with a purge required, as Decaid's simulator has.

## 7. Finish

- [ ] 7.1 Ask Jeff to start the desktop app with the simulated Bengle. Walk through each card and page, and the same cards in the web client. Repeat Settings with a simulated DE1: nothing new appears.
- [ ] 7.2 Manual: a few sentences each for the cup warmer, lights, scale calibration and piston purge, and one on the schedule working with the tablet off.
- [ ] 7.3 Add the features to `docs/CLAUDE_MD/MACHINE_MODELS.md`, and what is known from one reference only.
- [ ] 7.4 Run the full suite in Qt Creator and all build-free checks.

## Workflow follow-up

- Release notes state that these features are untested on hardware.
- Before merge: clean `audit-code` report, Codex threads resolved, then `openspec archive add-bengle-controls --yes` as the final commit.
