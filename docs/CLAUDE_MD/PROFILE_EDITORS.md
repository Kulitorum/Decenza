# Profile editors

## Opening and saving

[Profile::editorType](../../src/profile/profile.cpp) checks the title first.
D-Flow and A-Flow prefixes win, ignoring case and a leading `*`. Otherwise
`settings_2a` selects Pressure, `settings_2b` Flow, and other types Advanced.
Renaming can change the editor. The derived type is transient.

Native and Wasm editors use [ProfileEditorDraft](../../src/profile/profileeditordraft.cpp)
and [ProfileEditModel](../../src/profile/profileeditmodel.cpp). Opening a draft
leaves the active profile alone. Save, Save As and Try go through the host’s
[ProfileManager::commitEditorDraft](../../src/controllers/profilemanager_editors.cpp).
Check the source revision, machine phase and validity. Overwriting a Save As
destination also needs its revision. Try uses the temporary current profile.
Keep refused drafts editable.

[ProfilePicker](../../qml/components/ProfilePicker.qml) serves the profile page
and recipe wizard. Auto-load pins a favorite by filename. An empty pin disables
it. Zero revert minutes disables only idle reversion, leaving startup and wake
triggers enabled.

## Frame generation

- [ProfileGenerator](../../src/profile/profilegenerator.cpp) builds parameter
  editor frames. For a metadata-only change check
  [frameAffectingFieldsEqual](../../src/profile/profileparams.cpp) before
  regenerating. Preserving existing frames avoids changing a shot on rename.
- D-Flow and A-Flow plugins patch frames. Decenza regenerates and restores fields
  the plugin leaves alone. Check `restoreFieldsThePluginNeverWrites` for layout
  differences, especially legacy six-frame and newer nine-frame A-Flow.
  A zero-duration soak still has a frame.
- Simple profiles regenerate preinfusion counts from their scalars. Advanced
  profiles preserve the stored count. It affects machine control independently
  of where a graph labels extraction.
- Apply the default pressure-step flow limit when a profile becomes current via
  `setCurrentProfile`. Keep parsing and historical comparisons lossless. Loading
  a profile leaves its file untouched. See [app-path tests](../../tests/tst_profileeditorapppath.cpp).

## Exit conditions

Pressure and flow comparisons are machine-side. A frame’s weight exit is
independent of `exit_if`. A frame may have either, both or neither. Final shot
weight and volume stops are separate. See [stop conditions](TESTING.md#stop-conditions).

`SkipToNext` advances **whatever frame the machine is on when it arrives**.
Racing a firmware exit can skip two frames. On mixed frames
[StepExitArbiter](../../src/machine/stepexitarbiter.cpp) can defer a weight skip
near an approaching machine threshold. Discard deferral on frame advance.
Exercise both orders in [WeightProcessor tests](../../tests/tst_weightprocessor.cpp).

## Serialization and import

`Profile::toJsonObject` owns disk, export, share and upload profile JSON.
Use [ProfileJson](../../src/profile/profilejson.h) for precision. Preserve
materialized steps, required compatibility fields and omission of zero weight
exits. Validate compatibility with `decaidReadabilityErrors`.

The first step supplies the brew temperature when steps exist. A temperature
edit with unchanged steps shifts them. Legacy scalar input still matters when
generating steps. Saved profiles omit `espresso_temperature`. Upload **settings**
are a separate object. See [recipes](RECIPES.md) for per-drink offsets.

[De1AppTcl](../../src/profile/de1apptclfields.cpp) owns key selection and absent-key
defaults. Simple Tcl profiles regenerate from plain fields despite stale
`advanced_shot` data. Advanced profiles use their advanced values. Missing,
zero and the C++ constructor default can differ, especially for limiters.
Only a positive profile dose enables the recommendation. Keep bare multiword
prose intact. The slow-start pause is a deliberate [compatibility difference](https://github.com/Kulitorum/Decenza/issues/1635).

## Profile Comparison / Sync Tools

[profile_sync](../../tools/profile_sync.cpp) compares de1app’s `de1plus/profiles`
with [the bundled profiles](../../resources/profiles/). Inspect the report,
including refused inputs and scalar differences. An exit code alone cannot
establish parity. `--sync` writes content changes, `--force` broadens replacement,
and `--rewrite-format` is a separate serializer-only pass. Review the resulting
diff for unintended changes.

When replacing a built-in under a new filename, update `kSuccessor` in
[`ProfileManager::refreshProfiles`](../../src/controllers/profilemanager.cpp)
to preserve favorites, current selection and auto-load.

For a worked pair compare [Classic Italian espresso](../../tests/data/de1app_profiles/Classic%20Italian%20espresso.tcl)
with [its JSON](../../resources/profiles/classic_italian_espresso.json).
Use [Tcl import tests](../../tests/tst_tclimport.cpp), the
[de1app oracle](../../tools/de1app_oracle/README.md) and the
[editor parity gate](TESTING.md#profile-editor-parity-gate--tst_profileeditorparity).
Check the actual plugin revision. A de1app submodule and a plugin’s own stock
profiles can represent different layouts.
