# Documentation audit follow-ups

## Emoji asset replacement

- [ ] Make [emoji regeneration](../../scripts/download_emoji.py) preserve the installed set on failure.

Keep curated experiments separate from shipping assets. Stage the full download and resource manifest, validate distinct filenames against [the shipped asset contract](../../tests/tst_emojiassets.cpp), then replace the set together with recovery on write failure.

Use temporary fixtures for failed downloads, duplicate names, truncated archives and interrupted replacement. Verify a nonzero exit and unchanged originals on failure, and matching SVGs and resource entries on success.

## Prior review decisions

Revisit these items if a field failure can be reproduced.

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

- [ ] Check [widget write ordering](../../src/widget/machinestatussnapshot.cpp) during a
  live disconnect. Delay an older connected write and verify it cannot replace
  the disconnected snapshot. Shutdown already waits for outstanding writes.
- [ ] Preserve the previous APK if a replacement upload fails. The GitHub CLI
  deletes it first with `--clobber`. Test a failed upload without publishing.

The [Pocket remote access change](../../openspec/changes/pocket-tailscale-remote/tasks.md)
was paused on December 8 pending the Pocket maintainer’s response on
[Decenza #2324](https://github.com/Kulitorum/Decenza/pull/2324) and
[Pocket #4](https://github.com/Kulitorum/DecenzaPocket/pull/4). Recheck both
before relying on that status. The handoff flagged enabling fork CI, signing
the Pocket widget extension, updating the pairing manual and completing
[review and merge](../../CONTRIBUTING.md#review-and-merge) for Decenza.
Routing the remaining sleep entry points through
`sleepMachine()` was deferred separately.
