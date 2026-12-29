# Tasks

## 1. Recent brews

- [x] 1.1 Add the bounded worker snapshot and verify history fixtures with over 20 brews, tied timestamps, maintenance records, legacy imports, missing weights and empty history.
- [x] 1.2 Wire request-scoped refreshes to saves, edits, imports, deletions and recovery. Test stale replies, read failures and overlapping updates against the existing last-shot summary.
- [x] 1.3 Publish recent_brews and discover the count and shots attribute. Extend tst_mqttclient to verify field precision, omissions, list order, empty state and absence of notes and curves.
- [x] 1.4 Add the topic contract, privacy guidance, recorder exclusion and dashboard table to docs/HOME_AUTOMATION.md. Check the example against populated and empty fixtures.

## 2. Visualizer links

- [x] 2.1 Map saved links to the latest shot and recent entries. Test delayed A after B, malformed URLs, unlinking, deletion and a new shot with no link.
- [x] 2.2 Publish the independent link sensor and event. Verify one notification per new association, none on duplicate confirmation, import or recovery, and unchanged lifecycle event counts.
- [x] 2.3 Document link timing and add a notification example. Check the example uses the event's own ID and URL when an older shot uploads late.

## 3. Battery diagnostics

- [x] 3.1 Connect measured tablet values and discover percentage and charging entities. Test real zero, charging off, first sample, unsupported platforms and DE1 disconnect.
- [x] 3.2 Bind scale battery to the active scale. Test disconnection, stale callbacks, replacement, missing reports and FlowScale availability.
- [x] 3.3 Document the three readings and a low-battery alert. Check the alert ignores unknown and unavailable values.

## 4. Current coffee

- [x] 4.1 Publish the current coffee snapshot and discover its fields. Verify recipe switches, manual edits, cleared fields, nonnumeric grind settings and unchanged history.
- [x] 4.2 Document the coffee payload and reuse of target_weight. Check discovery tests show one yield target and distinguish setup from saved shot values.

## 5. First delivery review

- [x] 5.1 Through Qt Creator run the affected history and MQTT tests. Verify discovery identity, cleanup, broker reconnect and HA restart with retention on and off, plus state publication without discovery.
- [x] 5.2 Prepare a review example from simulated data showing all four features together. Verify no new command subscriptions, unchanged active and idle publish timing and no history reads on periodic telemetry ticks.

## 6. Phase 1 publishing choices

- [x] 6.1 Persist and validate the shared category selection and verify defaults, invalid inputs and backup round trips.
- [x] 6.2 Add the shared checkbox dialog, translated labels and documentation. Verify draft actions, Save and Cancel behavior and settings search indexing.
- [x] 6.3 Filter MQTT state, events and discovery together. Test retained cleanup, offline changes, shared URL removal, availability and re-enabling without replay.

## Workflow follow-up

- Stop after presenting the first deliverable. Review the three options in design.md with the user. Only open a follow-up for selected work after explicit direction.
