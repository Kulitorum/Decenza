# Documentation audit follow-ups

The four open tasks each need a separate PR. Check it off and link the merged PR when the verification below passes.

## Android release metadata

- [ ] Protect published notes, assets and build numbers in [release.yml](../../.github/workflows/release.yml).

The Android job treats a failed notes read as an empty body and can overwrite the description. Exhausting counter push retries only warns. A retry from an older run can replace the APK and regress the counter.

Fail on a failed read or exhausted push. Verify the tag still resolves to the run commit and the build has not been superseded before replacing assets or writing metadata. Protect concurrent updates to `main`.

Verify with mocked release and Git operations. Cover empty notes, preserved existing notes, a failed read, a moved tag, a newer counter, a concurrent update and rejected pushes. Failed reads must leave notes intact and stale runs must leave newer releases untouched.

## Advisor and MCP tasting feedback

- [ ] Share the [advisor’s feedback builder](../../src/ai/shotsummarizer.cpp) with [dialing context](../../src/mcp/mcptools_dialing.cpp).

The MCP response builds its own flags, omits taste axes and misses extraction yield without TDS. Derive both structured blocks from the same shot summary while preserving each surface’s other fields. Avoid a second analysis pass.

Compare the actual MCP response with the advisor payload for the same stored shot. Cover taps alone, extraction yield alone, notes, scores and absent feedback. Assert the expected fields as well as equality. No provider call is needed.

## Emoji asset replacement

- [ ] Make [emoji regeneration](../../scripts/download_emoji.py) preserve the installed set on failure.

Keep curated experiments separate from shipping assets. Stage the full download and resource manifest, validate distinct filenames against [the shipped asset contract](../../tests/tst_emojiassets.cpp), then replace the set together with recovery on write failure.

Use temporary fixtures for failed downloads, duplicate names, truncated archives and interrupted replacement. Verify a nonzero exit and unchanged originals on failure, and matching SVGs and resource entries on success.

## Compiled layout tiles

- [ ] Remove the separate type list in [LayoutItemDelegate](../../qml/components/layout/LayoutItemDelegate.qml).

Use the result of [LayoutActions.compiledTile](../../qml/components/layout/LayoutActions.qml) for both renderer selection and data binding. Preserve compact rendering, fallback behavior, zone styling and stored gesture overrides.

Verify a supported tile and an unsupported type in the library and idle page. Check compact and large sizes, changes after loading, and gesture overrides on native and Wasm. A new compiled type should need only one definition.

## Prior review decisions

These items had no reproducible field failure at review. They are historical
context if matching evidence arrives, outside the four changes above.

- WiFi scale. Reusing a driver after cancelling Add WiFi Scale might retain
  a deferred save handler and save a different device under the cancelled ID.
  This had not been reproduced.
- Shot saving (#2494). A disconnect or setup change during extraction, a flush
  ending during settling and a missing-scale abort were considered in December.
  The December 28 review found no relevant disconnect or abort in the device
  log. Recipe switches in 844 shot logs appeared only in simulation. Missing
  rows cannot rule out a lost shot. Bag changes may lack a log entry. See
  [the disconnect report](https://github.com/Kulitorum/Decenza/issues/2369).

## Separate pending work

The [Pocket remote access change](../../openspec/changes/pocket-tailscale-remote/tasks.md)
was paused on December 8 pending the Pocket maintainer’s response on
[Decenza #2324](https://github.com/Kulitorum/Decenza/pull/2324) and
[Pocket #4](https://github.com/Kulitorum/DecenzaPocket/pull/4). Recheck both
before relying on that status. The handoff flagged enabling fork CI, signing
the Pocket widget extension, updating the pairing manual and completing
[review and merge](../../CONTRIBUTING.md#review-and-merge) for Decenza.
Routing the remaining sleep entry points through
`sleepMachine()` was deferred separately.
