# Design

## Context

MainController already requests the latest saved shot asynchronously. MqttClient converts it into an always-retained last_shot summary and advertises fields through discoveryEntries(). The broker contract normally makes retention configurable. Adding URLs to that special summary would force retention even for users who disable it.

## Goals / Non-Goals

Keep the first release additive, bounded and usable by ordinary MQTT subscribers. Reuse existing identity, availability, recovery and discovery cleanup. Keep machine commands, existing connection settings, telemetry timing and upload policy unchanged. No external integration or new timer is needed.

## Decisions

### Select publishing categories in Phase 1

Store one validated selection in SettingsMqtt. The shared settings dialog edits a draft and submits a single service preference. Stable category keys survive backup and restore. The broker topic map determines both outgoing state and discovery membership. Availability inputs always reach the broker. Machine status controls their display and the power and steam switches. Stop and command subscriptions remain independent. The Profiles and recipes group controls current selections and options. Shot summaries and events retain their own historical profile names. Target weight stays with live telemetry for compatibility.

When settings change, clear deselected retained state with zero-length retained QoS 1 messages, reconcile discovery using component removal, and replay enabled state. Repeat cleanup of excluded state on connection so changes made offline and interrupted clears converge without a retry timer. Each publisher must own a distinct base topic. Never clear command, event or availability topics. Removing Visualizer access also clears and rebuilds any retained recent list without URLs. Already recorded subscriber history is outside MQTT's control.

### Read one consistent history snapshot

Use ShotHistoryStorage's worker and a request-scoped reply. Read the existing latest-shot selection and the newest eligible beverages consistently. Share the result with the current last-shot path to keep link and summary aligned. Filter by stored beverage classification before limiting, include legacy unclassified brews, and order by timestamp then local ID descending. Fetch summary columns only. Loading 20 full ShotProjection objects would unnecessarily decode curves. Reuse lastShotSummary for shared precision, ratio and missing fields.

Refresh on connect, HA birth and committed history changes. Cover historyDataChanged, visualizerInfoUpdated and link removal or sync paths that bypass those notifications. Coalesce bursts with one pending refresh while a read runs. Discard superseded results and replies from older sessions. Distinguish query failure from successful empty history. Preserve good state on failure and retry on the next trigger. Publish changed snapshots only, forcing publication on recovery.

### Keep dashboard state separate from events

Use the configured base topic and normal QoS 0 state publishing. Keep last_shot intact. Use the following payloads.

| Topic | Payload and discovery |
| --- | --- |
| recent_brews | JSON object with shots array. Derive sensor count from its length and expose the array as an attribute. |
| last_shot_visualizer | JSON with shot_id and optional visualizer_url. Show URL as sensor value, unknown when absent. |
| event/visualizer | Separate non-retained event entity with event_type, shot_id and visualizer_url. |
| coffee | One JSON object with bean, roaster, roast_date, roast_level, grinder_brand, grinder_model, grinder_setting and dose_g. Discover individual sensors. |
| tablet/battery, tablet/charging, scale/battery | Percent and boolean values with battery and charging device classes. |

Each shots entry uses shot_id (local ID as text), started_at (ISO 8601 with offset), beverage_type, profile, duration_s, dose_g, yield_g, ratio, enjoyment (0–100) and visualizer_url where known. Allow only canonical HTTPS Visualizer shot links without credentials, query or fragment. Never forward arbitrary imported URLs. Use the existing saved association, avoiding remote searches.

Generate events from successful live link transitions, keyed by shot and link. Capture the committed transition separately from snapshot refresh so coalescing cannot hide a link or mistake an import for an upload. Resolve eligibility against the recent list. Seed silently on recovery. Suppress duplicate confirmations and clear association on unlink. Keep event delivery independent of the existing shot event stream.

### Use live sources

Bind SettingsDye change signals to a shared current setup snapshot. Use the entered bean weight for dose and preserve text settings. Use the existing target_weight source for effective yield. Avoid reading the last brew as a proxy for the next one.

Use BatteryManager OS reports on supported tablets. Distinguish a real first sample from startup defaults and desktop USB commands. Follow the active physical ScaleDevice, detach old signals and reset on replacement. Treat -1 and FlowScale as unknown. Use explicit unknown templates for missing JSON fields and unsupported battery data, including transitions from known values. Reuse app and scale availability rules.

## Risks / Trade-offs

- Broker and recorder exposure → limit history to summary fields, document broker access, retention, HA recorder exclusions and cleanup of previously retained topics. Discovery off still permits MQTT publication.
- Stale links and extra database work → test overlapping saves, delayed updates, deletion and reconnect. Keep history work outside telemetry ticks.
- Unsupported hardware → test missing readings separately from real zero and false.

## Migration Plan

Ship the four read-only additions and publishing dialog together. Verify an existing dashboard and a clean discovery setup with retention on and off. Rollback uses the previous client and its discovery cleanup. Check for leftover retained data on the affected base topic and document targeted removal. No schema migration.

## Review after delivery

Review the dashboard with the user. Check whether a low battery is visible, whether the displayed coffee matches the tablet, whether two successive brews and their delayed links are easy to compare, and whether idle recorder traffic or missing controls cause a real problem. Stop here. Each option below needs an explicit decision before a separate implementation change. Choosing none completes the roadmap.

| Optional follow-up | Proposed work | Acceptance check |
| --- | --- | --- |
| Scale tare | Add an opt-in discovered button. Route a fresh request through the existing tare action only with a connected physical scale and idle machine. Reject retained replays and duplicate requests. | Simulate idle, extracting, disconnected, scale swap and reconnect. Only a fresh eligible press tares once. |
| Less idle traffic | Measure message and recorder writes first. Offer opt-in idle filtering on existing publish ticks. Suppress unchanged readings and small idle weight fluctuations, preserving active rates, state transitions and forced refreshes. | Compare idle traces and replay a shot at every supported interval. Require fewer idle writes and unchanged active timing, recovery and stop behavior. |
| Rating and tasting notes | Add opt-in feedback via MQTT with explicit shot UUID, request ID, optional integer enjoyment 0–100 and bounded notes. Expose UUID for targeting when enabled. Validate permissions, reject retained or stale edits, use existing metadata update and sync rules, acknowledge results without echoing notes. | Test dashboard submission, duplicate delivery, deletion, concurrent edits, invalid input and sync failure. Only the intended fields and shot change once. |
