# Design

## Context

Extends the Phase 1 category selector. Existing periodic telemetry publishes eight readings per tick with a machine and state. The current command callback omits MQTT delivery flags.

## Goals / Non-Goals

Keep telemetry cadence during operations. Keep grants independent of Select all and local to the install. Do not start a beverage, change upload settings or send notes in replies.

## Decisions

Use the existing publish tick and compare displayed values while Idle, Ready or Sleep. Compare weight to the last sent sample with a 0.5 g threshold. Clear baselines on phase and source changes and forced refresh.

Use separate broker topics and subscribe only when granted. Handle writes through subscription messages with retain and duplicate flags. Bind tare to a rotating one-use payload for the current eligible scale. Advertise targets for selected shot summaries with their UUID and an opaque revision. Check the saved feedback again inside the same worker transaction that writes through the existing metadata path. Acknowledge local commit independently of upload results. Use bounded request tracking and never log incoming notes.

## Risks / Trade-offs

Controls require trusted broker ACLs. Reconnect on permission changes to refresh subscriptions. Discard old tokens across sessions. Test with mocks and temporary databases. Recorder state-change counts are a proxy for possible recorder writes, since local tests do not run a Home Assistant database.

## Verification

The 60-tick test with eight selected readings and weight cycling from 10.0 to 10.3 g produced 480 publications and 67 initial or changed values before filtering. Filtering produced eight publications and eight initial values. Moving to 10.5 g triggered a new reading. Simulated pouring kept all 480 publications at each configured interval (100, 500, 1000 and 5000 ms). These counts measure publisher output. Live recorder writes and broker delivery remain unmeasured.

## Broker settings

Treat permission to edit MQTT settings as permission to choose the destination of stored credentials. This simplifies local setup and applies equally to paired browsers and authorized MCP writers. A remote writer can redirect credentials to another broker or disable encryption. Restrict those clients to trusted operators. The shared UI warns when TLS is off. Passwords stay out of snapshots and backup imports retain the existing destination checks.
