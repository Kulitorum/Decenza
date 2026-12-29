# Tasks

## 1. Settings and telemetry

- [x] 1.1 Add independent opt-in switches to the shared settings service and UI. Test persistence, defaults and permissions.
- [x] 1.2 Measure baseline, filter idle ticks and verify active cadence, transitions and recovery at all intervals.

## 2. Controls

- [x] 2.1 Add controlled topic subscriptions and a discovered tare button. Test duplicate, retained, stale, disconnected and active cases with a mock scale.
- [x] 2.2 Add revision-checked feedback to the history worker. Test concurrent edits, deletion, partial edits and local commit with sync pending.
- [x] 2.3 Publish permitted targets, validate commands and acknowledge results. Test malformed input, duplicate delivery, cleanup and privacy.

## 3. Delivery

- [x] 3.1 Document controls and examples, validate OpenSpec, build and verify the change with Qt Creator.

- [x] 3.2 Remove password re-entry for app, web and MCP broker edits. Verify saved password reuse, certificate validation and backup protection.
