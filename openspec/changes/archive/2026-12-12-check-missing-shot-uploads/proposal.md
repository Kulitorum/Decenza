## Why

In #2388 Decenza offered thousands of historical shots for upload. A missing local Visualizer ID does not establish absence on the server. Reconstructing a DE1 file can change the telemetry hash that Visualizer uses for deduplication.

## What Changes

- Check Visualizer history before bulk first uploads and show skipped shots.
- Skip ambiguous local copies and recheck whether a first upload is still needed on both destinations.

## Capabilities

### Modified Capabilities

- `shot-uploads` adds safeguards to background batches.

## Impact

Shared dispatcher, Visualizer list reader, destination adapters and upload settings. No schema change or automatic changes to existing links.
