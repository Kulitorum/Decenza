# Proposal

## Why

Phase 1 lets owners choose dashboard data. The approved follow-ups let them reduce idle traffic and explicitly grant two narrow MQTT actions.

## What Changes

Add separate switches for quiet idle telemetry, physical scale tare and editing shot enjoyment and notes. Start with all three off. Keep publication selection and command authorization separate. Reuse saved broker credentials for direct edits in the app, browser and authorized MCP sessions without a second password field.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `mqtt-home-automation` adds optional filtering, a discovered tare button and targeted local feedback with acknowledgements.

## Impact

Shared MQTT settings, Qt MQTT subscriptions, machine and scale eligibility, worker-side history validation, documentation and tests. No new external dependency.
