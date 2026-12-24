# Spec Delta

## ADDED Requirements

### Requirement: A saved external scale is not pursued while the built-in scale serves

While a machine with a built-in scale is connected, the system SHALL NOT scan for or connect to a saved external scale on its own. A connect the user asks for SHALL still go ahead. The saved scale SHALL be kept, and pursuit SHALL resume when a machine without a built-in scale connects.

#### Scenario: Bengle connects with a saved scale

- **GIVEN** a saved Bluetooth scale that is advertising
- **WHEN** a machine with a built-in scale is connected
- **THEN** the system does not connect to the saved scale
- **AND** the saved scale is still listed

#### Scenario: Saved scale connected first

- **GIVEN** the saved scale connected before the machine was identified
- **WHEN** the machine turns out to have a built-in scale
- **THEN** the system disconnects a scale it had connected on its own and uses the built-in scale

#### Scenario: Back to a DE1

- **WHEN** a DE1 connects after a machine with a built-in scale was in use
- **THEN** the system pursues the saved scale as before
