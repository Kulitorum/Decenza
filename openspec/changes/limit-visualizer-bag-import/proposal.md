# Proposal

## Why

The first bag sync imports every active Visualizer bag into the inventory. Visualizer makes a bag for each roast in an uploaded shot and never archives one by itself, so "active" there says nothing about what is in the cupboard. One tablet went from 2 bags to 86, with 82 of them never used on it. Deleting one does not help: the next pass imports it again.

## What Changes

- The first bag sync of an account links the bags that match one here and leaves the rest on Visualizer.
- Later passes import a bag only when it is newly active on Visualizer. A shot here assigned to a bag still imports it at any time.
- **Narrowed:** a bag already open on Visualizer before the first sync does not appear in Beans until a shot here uses it.
- A bag deleted here stays deleted.
- A one-time migration removes the bags the old rule imported and nobody used, if there are at least ten. Nothing changes on Visualizer.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `visualizer-edit-pull`: which personal bags are discovered, and the cleanup of earlier imports.

## Impact

VisualizerShotSync, CoffeeBagStorage's bag resolve, shot database schema 57, sync and migration tests, VISUALIZER.md.
