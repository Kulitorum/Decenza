# Spec Delta

## ADDED Requirements

### Requirement: Only the selected scale is pursued when a machine has its own

While the built-in scale is the selected scale, the system SHALL NOT scan for or connect to an external scale on its own. While an external scale is selected, the system SHALL pursue it as on a machine without a built-in scale.

#### Scenario: Built-in scale selected

- **GIVEN** the built-in scale is selected and a known Bluetooth scale is advertising
- **WHEN** the machine is connected
- **THEN** the system does not connect to the Bluetooth scale

#### Scenario: External scale selected

- **GIVEN** the user selected a Bluetooth scale over the built-in scale
- **WHEN** the Bluetooth scale starts advertising
- **THEN** the system connects to it

#### Scenario: Saved scale connected first

- **GIVEN** a saved scale connected before the machine was identified for the first time
- **WHEN** the machine turns out to have a built-in scale
- **THEN** the system disconnects the saved scale and uses the built-in scale
