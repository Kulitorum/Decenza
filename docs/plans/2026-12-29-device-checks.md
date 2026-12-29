# Device checks carried into the next beta

These checks were open at handoff. Record the build and result when confirmed.
Follow [live testing permissions](../../CLAUDE.md#safety-and-authorization) and
the private device and account guidance. This checklist grants no permissions.

## Android and iOS

- [ ] Check [Home Screen widget freshness](../CLAUDE_MD/WIDGET_SNAPSHOT.md#verification)
  on Android and iOS at the smallest supported size and after resizing.
- [ ] On native and Wasm, save Steam and Clock to the library. Check both
  thumbnail sizes, then change the idle zone color and verify saved gestures.
- [ ] Android file picker (#2314, #2316). A saved log has content. A failed
  save leaves no empty document. iOS picker behavior remains unverified.
- [ ] Custom widget (#2475). Select a PNG, save it and drag the widget to
  another zone by touch. Confirm the image remains visible.
- [ ] iOS focus (#2496). While composing text, repeatedly use clear and
  hide-keyboard controls on a page and in a dialog. Check for a crash in
  `QIOSTapRecognizer touchesEnded`.
- [ ] Shot Review (#2458). With no puck prep in the equipment package,
  carry a grind change into the next shot and check the saved value.
- [ ] AI advice (#2492, #2493). Check the [reminder and group-head case](../../openspec/changes/archive/2026-12-27-apply-ai-advice-to-next-shot/tasks.md),
  Undo and a saved chat after a grind edit. Matching settings should be recognized.
- [ ] MCP and profiles (#2498). Refresh the client’s tools. Compare the group
  target between shots and the uploaded temperature with the first step of a
  profile whose old scalar differed. Other unverified paths include machine
  commands, quitting during update work and restoring cup and flush selections.

## Machine and accessories

- [ ] Verify model detection on a fresh USB connection and after switching
  from BLE. USB opens before the device attaches its connection handler.
- [ ] Review [Bengle hardware and release notes](../../openspec/changes/archive/2026-12-24-add-bengle-machine/tasks.md)
  and [controls](../../openspec/changes/archive/2026-12-25-add-bengle-controls/tasks.md).
  For USB regression comparison, Android
  build 3710 passed HDS plug-in after the DE1 probe and USB/Bluetooth switching
  without replugging (#2445). Disabling scanning while attached and deferred
  connection during a DE1 probe were unverified.
- [ ] Warm-up (#2491, #2497). After one full cold warm-up on the newer build,
  check the next cold start, a partly warm start, wake on app open and TalkBack.
- [ ] Graphs (#2487, #2490). On a previously used recipe check Best Prior Shot,
  smooth live curves, step endings in review and a changed stop weight. Check
  volume completion and the light-theme steam graph and bean dropdown.
- [ ] [Refractometer during steaming](../../openspec/changes/archive/2026-12-25-keep-refractometer-while-steaming/tasks.md)
  (#2482). Verify the result stays on the intended shot when review is covered.
- [ ] Skale (#2462). Reporter confirmation was pending. A tablet check with a
  different scale verified the dose cup controls and Brew Settings save. On build
  3718, one reading fell about 1 g after a brief lift. The empty interval was
  shorter than the one-second zero window. The cause remains unconfirmed.

## Uploads

- [ ] Check the [outstanding upload cases](../../openspec/changes/archive/2026-10-05-add-decent-shot-upload/tasks.md)
  and pacing after HTTP 429 (#2001). Check the two destinations independently.
- [ ] Check [bag identity after a rename or thaw](../../openspec/changes/archive/2026-12-01-version-coffee-bags/tasks.md)
  and the [Visualizer inventory filter](../../openspec/changes/archive/2026-12-26-limit-visualizer-bag-import/tasks.md).
