# Spec Delta

## ADDED Requirements

### Requirement: Independent optional MQTT behavior
The shared settings SHALL default quiet idle telemetry, remote tare and feedback to off and keep each independently selectable. Selecting all published data SHALL NOT grant write access.

#### Scenario: Upgrade
- **WHEN** the user has no saved choices for these three options
- **THEN** existing telemetry and subscriptions SHALL remain unchanged

#### Scenario: Revoke a control
- **WHEN** the user revokes a write permission
- **THEN** Decenza SHALL stop accepting that command and remove the associated discovery component and retained token or target list on the next broker connection

### Requirement: Manual discovery lifetime
With automatic discovery off, a manual announcement SHALL keep controls, selectors and publishing choices current for the active MQTT session only.

#### Scenario: Manual discovery and reconnect
- **WHEN** a user manually publishes discovery and presses the tare button
- **THEN** Decenza SHALL announce the replacement button payload and keep automatic discovery off
- **AND** the next connection SHALL retract the previous announcement unless automatic discovery was enabled

### Requirement: Quiet idle telemetry
With filtering enabled, Decenza SHALL suppress repeated idle readings and idle weight changes smaller than 0.5 g since the last sent value. Active operations SHALL retain the configured interval.

#### Scenario: Idle to pouring
- **WHEN** a stationary scale drifts by 0.1 g and extraction starts
- **THEN** idle jitter SHALL be suppressed and every active tick SHALL publish selected readings

#### Scenario: Recovery
- **WHEN** the broker reconnects or discovery recovers
- **THEN** selected values SHALL be sent even when unchanged

### Requirement: Remote scale tare
An opt-in Home Assistant button SHALL route a fresh, single-use request to the active physical scale only with a connected idle or ready machine. Retained deliveries and duplicates SHALL be ignored.

#### Scenario: Stale button press
- **WHEN** the scale changes, extraction starts, or the connection restarts
- **THEN** a previous tare payload SHALL have no effect

### Requirement: Targeted shot feedback
When authorized, Decenza SHALL accept an explicit listed shot UUID, revision and request ID with enjoyment from 0 to 100 and/or notes up to 1024 UTF-8 bytes. It SHALL acknowledge the local result without notes, protect concurrent edits, and use existing metadata and upload rules.

#### Scenario: Narrow published history
- **WHEN** the user hides Recent brews and Last shot
- **THEN** Decenza SHALL clear the retained feedback targets and reject feedback until a published shot is eligible again

#### Scenario: Duplicate or stale edit
- **WHEN** a request is replayed or the saved feedback changed or disappeared
- **THEN** the request SHALL NOT overwrite history

#### Scenario: Local edit succeeds
- **WHEN** an authorized current request changes only enjoyment and external synchronization is unavailable
- **THEN** the rating SHALL be saved locally, notes preserved and local success reported

### Requirement: Broker edits reuse stored credentials
The app, web settings and authorized MCP writes SHALL allow valid changes to broker host, port, TLS and CA certificate without re-entering the stored password. The shared settings page SHALL warn when TLS is off. Backup imports without a password SHALL retain protection against redirecting saved credentials.

#### Scenario: Edit with a saved password
- **WHEN** an authorized user changes broker settings through the app, web or MCP
- **THEN** the saved password SHALL be retained and SHALL NOT appear in the settings snapshot

#### Scenario: Invalid CA
- **WHEN** an authorized writer submits an invalid nonempty CA certificate
- **THEN** the existing certificate SHALL remain unchanged

## REMOVED Requirements

### Requirement: Changes That Would Expose The Stored Password Need It Again
**Reason** Authorized settings writers may choose the broker and transport without a separate password challenge.
**Migration** Use the existing MQTT settings actions without a password confirmation argument.
