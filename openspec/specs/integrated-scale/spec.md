# integrated-scale Specification

## Purpose

Defines how the app uses a scale built into the espresso machine: when it is the active scale, how it is tared, and how the machine itself ends a shot at the target weight.

## Requirements

### Requirement: The built-in scale is the preferred scale

The first time a machine with a built-in scale connects, the system SHALL select the built-in scale, in place of any scale selected before, and SHALL keep the other scales in the list. While the built-in scale is selected, it SHALL be in use whenever that machine is connected, for every feature that uses a connected scale. When the machine disconnects, the built-in scale SHALL be shown as disconnected.

#### Scenario: First connection

- **GIVEN** a saved Bluetooth scale
- **WHEN** a machine with a built-in scale connects for the first time
- **THEN** the built-in scale is selected and the weight readout shows its weight
- **AND** the Bluetooth scale is still listed

#### Scenario: Machine disconnects

- **WHEN** that machine disconnects
- **THEN** the built-in scale is no longer shown as connected

### Requirement: Another scale can be selected

The system SHALL list the built-in scale with the other scales while its machine is connected, and SHALL let the user select any of them. The selection SHALL be kept across disconnections and restarts until the user selects another scale. While the selected scale is not connected, the system SHALL use the built-in scale rather than estimate weight from flow.

#### Scenario: Selecting an external scale

- **WHEN** the user selects an external scale while the built-in scale is in use
- **THEN** the external scale connects and becomes the active scale

#### Scenario: The selection is kept

- **GIVEN** the user selected an external scale on a machine with a built-in scale
- **WHEN** the app restarts and both are available
- **THEN** the external scale becomes the active scale

#### Scenario: The external scale goes away

- **WHEN** the selected external scale disconnects while the machine is still connected
- **THEN** the built-in scale becomes the active scale until the external scale returns

#### Scenario: Selecting the built-in scale again

- **WHEN** the user selects the built-in scale while an external scale is in use
- **THEN** the external scale is disconnected and the built-in scale becomes the active scale

### Requirement: Taring the built-in scale

Every action that tares the active scale SHALL tare the built-in scale when it is the active one.

#### Scenario: Tare from the app

- **WHEN** the user tares while the built-in scale is active
- **THEN** the machine is told to zero its scale and the readout returns to zero

### Requirement: Weight flow comes from the machine

While the built-in scale is active, the system SHALL use the weight flow the machine reports rather than deriving it from successive weights.

#### Scenario: The machine zeroes its scale as the pour starts

- **WHEN** the machine zeroes its own scale at the end of preinfusion
- **THEN** the weight flow shown and recorded does not turn negative because of the step in weight

### Requirement: The machine ends the shot at the target weight

While the built-in scale is active, the system SHALL give the machine the current target weight and SHALL leave ending the shot at that weight to the machine. The system SHALL NOT also send its own stop for that target.

#### Scenario: Target reached

- **WHEN** a shot with a 36 g target runs with the built-in scale active
- **THEN** the machine ends the shot and the app sends no stop for the target weight

#### Scenario: Target changed

- **WHEN** the target weight changes, by profile, recipe or adjustment, including during a shot
- **THEN** the machine is given the new target

### Requirement: A stop weight never outlives its purpose

The machine keeps its stop weight across power cycles. The system SHALL therefore set it on every connection, and SHALL clear it whenever there is no target weight or an external scale is the active scale.

#### Scenario: Value left by another app

- **WHEN** a machine connects holding a stop weight of 40 g and the current profile has no target weight
- **THEN** the stop weight is cleared before a shot can be started from the app

#### Scenario: External scale in use

- **WHEN** an external scale becomes the active scale
- **THEN** the machine's stop weight is cleared
- **AND** the app stops shots at the target weight itself, as on a DE1

#### Scenario: External scale connects during a shot

- **GIVEN** a shot that started with the built-in scale active
- **WHEN** an external scale connects before the shot ends
- **THEN** the machine keeps its stop weight and ends the shot
- **AND** the stop weight is cleared once the shot is over

### Requirement: Steps that advance by weight stay with the app

The system SHALL advance profile steps that end at a weight from the built-in scale's readings, as it does with an external scale.

#### Scenario: Step with an exit weight

- **WHEN** a profile step has an exit weight of 4 g and the built-in scale reaches it
- **THEN** the app advances the machine to the next step

### Requirement: The built-in scale counts as a scale for volume stops

Wherever a volume stop is skipped because a scale is configured, the system SHALL treat the built-in scale as a configured scale.

#### Scenario: Volume ignored with a scale

- **WHEN** the setting to ignore volume with a scale is on and only the built-in scale is present
- **THEN** the shot is not stopped by volume

### Requirement: A machine stop at the target is recorded as a weight stop

When the machine ends a shot with the built-in scale active, and the cup is within the expected drip of the target weight, the system SHALL record the shot as stopped by weight. A manual or volume stop SHALL keep its own reason.

#### Scenario: Machine ends the shot at the target

- **WHEN** the machine ends a shot at 35 g flowing at 2 g/s with a 36 g target
- **THEN** the shot is recorded as stopped by weight

#### Scenario: Profile ends early

- **WHEN** the profile finishes at 20 g with a 36 g target
- **THEN** the shot is recorded as ended by the profile
