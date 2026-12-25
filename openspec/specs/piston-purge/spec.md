# piston-purge Specification

## Purpose

Defines how the app tells the user that the machine requires a piston purge, and guides one, on a machine that supports it. A machine that requires one refuses to make drinks until it is done.

## Requirements

### Requirement: Offered only when the machine reports support

The system SHALL ask the machine on every connection whether it supports a piston purge, and SHALL offer the Maintenance entry only when it does. Support SHALL NOT be assumed from the model, the firmware build or an earlier connection.

#### Scenario: Supported

- **WHEN** a connected machine reports support
- **THEN** the Maintenance card lists Piston Purge

#### Scenario: Not supported, or no answer

- **WHEN** a connected machine reports no support or does not answer
- **THEN** Piston Purge is not listed and nothing else changes

### Requirement: The user is told when a purge is required

When the machine reports that a purge is required, the system SHALL show a notice that drinks and cleaning are unavailable until it is done, with a way to open the guided page. The notice SHALL go only when the machine reports that no purge is required.

#### Scenario: After transport

- **WHEN** a machine connects and reports that a purge is required after transport
- **THEN** the notice is shown with that reason

#### Scenario: Status cannot be read

- **GIVEN** the notice is shown
- **WHEN** a later status read fails
- **THEN** the notice stays

### Requirement: Only the user starts a purge

The system SHALL start a purge only when the user presses Start on the guided page and the machine is idle. It SHALL NOT start, repeat or resume one after a failure, a timeout or a reconnection.

#### Scenario: Reconnecting during a purge

- **WHEN** the connection drops during a purge and returns
- **THEN** the page shows what the machine is doing and sends no start

#### Scenario: Machine not idle

- **WHEN** the machine is heating, asleep or making a drink
- **THEN** Start is unavailable and the page says why

### Requirement: The page follows the purge

While a purge runs, the page SHALL show the current stage in words and a Stop button, without a percentage. The app SHALL NOT put the machine to sleep while a purge runs.

#### Scenario: Stopping

- **WHEN** the user presses Stop
- **THEN** the machine is returned to idle and the page says that the purge was stopped

### Requirement: The outcome comes from the machine

After a purge the page SHALL show the result the machine reports, with what to do for each failure, and SHALL call it complete only when the machine reports that no purge is required. A result the app does not know SHALL be shown as unknown.

#### Scenario: Success

- **WHEN** the purge ends and the machine reports that none is required
- **THEN** the page says that the machine is ready

#### Scenario: Tank too low

- **WHEN** the purge ends because of low water
- **THEN** the page asks the user to fill the tank and start again
- **AND** the notice stays
