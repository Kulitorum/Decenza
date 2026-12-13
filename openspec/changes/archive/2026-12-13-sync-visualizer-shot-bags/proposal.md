# Proposal

## Why

In #2417 a Visualizer user corrected several historical shots, but Decenza kept their previous beans. Two-way sync should follow a change to the assigned bag while keeping a shot's recorded details stable when only the bag description changes.

## What Changes

- Follow explicit Visualizer bag assignments during scheduled and on-demand shot refresh.
- Import an unknown referenced bag once and make it available in inventory or under Show finished.
- Import active personal bags and sync coffee name edits with conflict protection. Keep diagnostics bounded.
- Preserve local corrections, other shots and the next brew. Document the remaining sync exceptions.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `visualizer-edit-pull` follows the shot's coffee bag ID independently of derived bean fields.

## Impact

VisualizerShotSync, shot and bag storage, history and review consumers, sync tests and the manual. Uses existing Visualizer endpoints and the current automatic update switch.
