# Tasks

Builds and tests run through Qt Creator, asking first. Byte expectations come from both Decaid and de1app; note the file in the test.

## 1. Move the DE1 behind the machine-model layer (no behaviour change)

- [x] 1.1 Confirm what already pins the DE1's profile bytes. `tst_profileeditorparity` compares the encoder byte for byte with de1app's own packer (92 profiles in `tests/data/de1app_packed`, 2 boundary cases in `tests/data/pack_property`), and `tst_blefidelity` covers the built-in profiles' flags, so a second fixture of our own output would add nothing. Verify: both pass after the move with only their calls changed.
- [x] 1.2 Move `ShotSample` to `src/machine/shotsample.h`. Verify: builds; no other change in the diff.
- [x] 1.3 Add `MachineModel`, the model list, `profilewire` and `De1Model`; move profile encoding out of `Profile` and both sample formats out of `DE1Device`. Verify: 1.1, `tst_profile`, `tst_profileeditorparity` and `tst_shotsampledecode` pass with only their calls changed.
- [x] 1.4 Move the three firmware build rules and the descale schedule into `De1Model`. Verify: existing tests for cold maintenance, the standby warning and descale progress pass; no build threshold remains outside the layer.
- [x] 1.5 Use the one model list for the version text, the "Machine info" log line, `DecentShotRecord::modelName`, Bluetooth name matching and USB ids. Verify: existing tests pass; the version text is unchanged for every model number, and uploads now also name models 6 and 7 (Jeff, 2026-12-24).
- [x] 1.6 Remove the duplication listed in design decision 3, and any other met in the moved code, one commit per item. Verify: 1.1 and the `MockTransport` tests show the same writes in the same order; a simplification that would change bytes, outgoing text or behaviour is raised with Jeff before it is made.
- [x] 1.7 Add `scripts/check_machine_model_isolation.py` with a self-test, and run it in `text-invariants.yml`. The Android filter file is held to the one USB list by `tst_usbdecentscale`, which already compared product ids and now compares vendor ids too. Verify: it passes on the tree, and fails when a build comparison is put back into `machinestate.cpp`.
- [x] 1.8 Write `docs/CLAUDE_MD/MACHINE_MODELS.md` (what belongs where, how to add a register, a feature or a machine), list it in `CLAUDE.md`, and update `PROJECT_STRUCTURE.md`.
- [x] 1.9 Run the full suite and commit the group before starting group 2.

## 2. Identify the machine first

- [x] 2.1 Read the model number before `sendInitialSettings`; select the model; reset on disconnect and on a transport switch. Verify in `tst_de1device_mmrreads` with `MockTransport`: nothing but the read and the wake is written before the answer; an unanswered read ends in the DE1 path with a warning; a second machine is identified afresh.
- [x] 2.2 Offer and start bundled firmware only for an identified machine whose family matches the manifest, leaving the retry of a started update alone. Show the build and a short explanation on the Firmware tab for a Bengle. Verify in `tst_firmwareupdater`: Bengle, unknown model, DE1, and retry after a failed flash.
- [x] 2.3 One UI for the connected machine (design 12): a firmware card per kind of machine, each with its settings condition; the DE1 firmware dialog loses its branch for other machines. Verify: `settings_search_index.py` lists both cards with opposite conditions; the value behind them is tested in `tst_firmwareupdater` for a DE1, a Bengle, an unread model and no machine.

## 3. Bengle profile and shot data

- [x] 3.1 Add `BengleModel` and `bengleregisters.h`, with its firmware rules and log names. Verify: `tst_blefidelity` covers header, frames, limits and rounding against expected bytes from both references, including 9.0 bar, 8.0 mL/s and 25.5.
- [x] 3.2 Decode 0xA013, subscribe to it after identification on Bluetooth and USB, and ignore 0xA00D from then on. Verify in `tst_shotsampledecode`: a full packet, a negative weight, no probe, and a 27-byte packet; and one point per moment when both kinds arrive.
- [x] 3.3 Log one line per connection, for every machine: raw model number, build and connection type (the serial number has its own line). Follow `LOGGING.md`. Verify: `check_log_markers.py` passes.

## 4. Built-in scale

- [x] 4.1 Add `IntegratedScale` with its type id (all three places in `scaletypeids.h`; it needs no `sensorLag` row, because the machine ends its shots). Verify: `tst_saw_settings` vocabulary test covers it.
- [x] 4.2 Decide the active scale in one class (external if connected, else built-in, else flow estimate) and connect listeners to the scale proxy once, replacing the wiring repeated in `main.cpp`. Verify by test: each hand-over, that samples reach a listener once, and that a DE1 behaves as before.
- [x] 4.3 List the built-in scale and make it selectable, as the USB scale is; select it on the first connection, disconnecting a scale that connected earlier. Read the kind of a saved address in one helper. Verify by test: the kinds of saved address and that a built-in one is never dialed (`tst_wifiscaleresult`). Selecting it in the list needs the running app: checked with the simulated Bengle in 8.3.
- [x] 4.4 Let a weight sample carry a measured flow and use it in `WeightProcessor`. Verify in `tst_weightprocessor`: a drop to zero mid-shot with steady measured flow gives no negative flow; scales without one behave as before.
- [x] 4.5 Confirm it counts as a configured scale for volume stops, which its saved address should give without new code. Verify in `tst_sav`.

## 5. The machine ends the shot

- [x] 5.1 Write the stop weight from one function on connection, target change and scale change; write 0 without a target or with an external scale. Verify with `MockTransport`: each trigger, and a target change during a shot.
- [x] 5.2 Configure `WeightProcessor` without a target when the built-in scale is active at shot start. Verify in `tst_saw`: no stop is sent, and a step with an exit weight still advances.
- [x] 5.3 Record the stop as weight, settle, and skip learning. Verify in `tst_preparationcontroller`: machine stop near the target, profile end well short of it, and a stop from the app; in `tst_settling`: learning data unchanged.

## 6. Milk temperature

- [x] 6.1 Add the target setting to `SettingsBrew` (default 60 C, 30 to 85 C, off), with backup and restore. Verify: settings tests.
- [x] 6.2 Write the target on connection, target change and probe change; clear it otherwise. Send 120 s as the steam time while active, chosen in the one settings function from 1.6. Verify with `MockTransport`: without a probe the steam time sent is the pitcher's and the machine's target is cleared; plugging one in and out switches between the two; and the drift check stays quiet.
- [x] 6.3 Steam page: live milk temperature, target control and progress towards the temperature, shown from the reading alone. Follow `SHARED_UI.md` and `ACCESSIBILITY.md`; translate all text. Verify: without a probe the page is the same on a Bengle as on a DE1; nothing on it asks for the machine's model.
- [x] 6.4 Treat the session as untimed for the steam coach while active. Verify in `tst_livesteamcoach`.
- [x] 6.5 Add probe, temperature and target to `SteamState`, and to the MCP machine state and settings tools within the tool budget; bump `McpSurfaceVersion`. Verify: `tst_steamservice` and `check_mcp_tool_budget.py`.

## 7. USB

- [x] 7.1 Add the Bengle to the USB ids with its product name; use the same list in hotplug matching and desktop polling. Probe its ports one at a time. Verify: the matching test covers a Bengle, a DE1, each scale, and another board with the Bengle's ids.
- [x] 7.2 Android: add the Bengle with its product name to `device_filter.xml` after confirming in the Android source that the filter honours it; match it in `AndroidUsbSerial`; open the first interface pair. Verify by reading the interface choice against Decaid's; the DE1 has one pair, so its choice is the same.

## 8. Simulated Bengle

- [x] 8.1 Pass feature register writes to the simulator. Add the simulated Bengle: weight, weight flow, an optional milk probe (absent by default), stop at the received weight and milk temperature. Verify in `tst_de1simulator`: it stops only for a correctly scaled value.
- [x] 8.2 Add a picker for the simulated model to Settings -> Debug, beside Simulated Scale: every model in `machinemodels.cpp` and the Bengle, DE1PRO by default, applied at once. The version text names the chosen model. Add "Simulated Milk Probe", shown for a model that can have one and also applied at once. Verify: a test that a choice changes the model and is kept; both are absent, and not searchable, in a release build.
- [x] 8.3 Ask Jeff to start the desktop app and choose the Bengle. Check a shot, a step with an exit weight, a tare, steam without a probe (ends on the pitcher's time) and with one (ends at 60 C), that the About tab shows one firmware card, selecting another scale and back, and the web client's Steam page.
- [x] 8.4 Fix what 8.3 found. The live view's -/+ buttons send a step that may follow an unanswered one, on the steam, espresso, flush and hot water pages, so quick taps in the web client all count. A simulated shot is no longer sent to the public Shot Map. Verify: `tst_settings`, `tst_steamservice` and `tst_machinecontrolservice`; in the web client on a connection slowed by 700 ms, steam time, flush time, live flow, the live milk target, the hot water and espresso weight steps and Stop all passed on 2026-12-24.
- [x] 8.5 Number boxes in the web client lose quick taps too: four taps on the steam page's Duration box moved it 1 s. Approved by Jeff (design, section 13): `ValueInput` holds the user's number while a save is in progress and then sends the latest; every box that saves to the host uses it. Verify: `tst_sharedformcontrols` and `tst_customwidgethtml`; four quick taps on the slowed connection each count. Flush, hot water and a settings box passed on 2026-12-24. The steam boxes first failed, because the column around them was turned off during a save; with that fixed, Duration, Steam Flow and the milk target passed the same day.
- [x] 8.6 A hot water flow set during a pour lasts for that pour and never changes the vessel (Jeff, 2026-12-24). A pour started in the app already went back to the vessel's flow; one started from the group head or MCP kept the change, as on `main`, because the change became the vessel's setup. `RecipeWaterController::adjustLiveFlow` now leaves the setup alone, so the end of the pour puts it back. Verify: `tst_machinestate`; a second simulated pour started over MCP ran at the vessel's flow on 2026-12-24.
- [x] 8.7 A shot stopped over MCP is recorded as stopped by hand, as the app's own Stop and the MQTT stop already are. It was saved as if the profile had finished, so the shot's advice read a cut-short yield as a result. Found while testing 8.4. Verify: a simulated shot stopped over MCP logged `stoppedBy=manual` on 2026-12-24.

## 9. Finish

- [ ] 9.1 Manual: say in the machine and scale pages that a Bengle works, that its own scale is used, and how to set the milk temperature. Edit existing sentences where possible. Written 2026-12-24 on the local `bengle` branch of the wiki clone. Open when this change was archived: the manual describes what is on `main`, so it is published right after the merge.
- [x] 9.2 Break the code behind this change's new tests, in one run, and see each test fail. Done 2026-12-24: 41 breaks, and every new test in all 22 test programs failed at its own check. The code is restored.
- [x] 9.3 Run the full suite in Qt Creator and all build-free checks on the finished code. 202 of 202 test programs and all checks passed on 2026-12-24, again after the last audit fix (`6cc8661c7`).

## Workflow follow-up

- Release notes state that Bengle support is new and untested on hardware, and ask an owner to send a log.
- Held for the next beta, as Android code changes: a DE1 and a USB scale still connect by cable on the tablet.
- Before merge: clean `audit-code` report, Codex threads resolved, then `openspec archive add-bengle-machine --yes` as the final commit.
