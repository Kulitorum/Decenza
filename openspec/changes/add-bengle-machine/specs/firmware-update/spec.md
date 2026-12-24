# Spec Delta

## ADDED Requirements

### Requirement: Bundled firmware is only for the machine family it was built for

The system SHALL offer or start a bundled firmware update only when the connected machine has reported its model and belongs to the family named in the bundled firmware's manifest. For any other machine `firmwareUpdater.updateAvailable` SHALL be `false`, no banner SHALL appear, and no action that flashes, reflashes or downgrades firmware SHALL be offered.

#### Scenario: Bengle connected

- **GIVEN** the bundled firmware is for the DE1 family
- **WHEN** a Bengle reporting build 420 is connected and the availability check runs
- **THEN** `firmwareUpdater.updateAvailable` is `false` and the home-screen banner does not appear
- **AND** the Firmware tab shows the installed build and says that updates for this machine are not available in Decenza

#### Scenario: Model not yet known

- **WHEN** a connected machine has not answered the model read
- **THEN** no firmware update is offered

#### Scenario: Retrying an update already under way

- **GIVEN** an update was started on a DE1 in this app run and failed
- **WHEN** the machine reconnects without answering the model read
- **THEN** the retry offered by the failure recovery stays available
