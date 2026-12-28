## REMOVED Requirements

### Requirement: The brew temperature follows the plugin's rule
**Reason**: The brew temperature is always the first step's, so no editor rule sets it.
**Migration**: None; the field is no longer written.

### Requirement: A stored brew temperature is authoritative
**Reason**: A stored number could differ from what every step brews.
**Migration**: None; the stored number is ignored on read.

## MODIFIED Requirements

### Requirement: An edit keeps everything the plugin does not write
A D-Flow or A-Flow edit SHALL keep each step's name, popup message, exit condition, pump, transition, sensor and limiter range, and every other field the plugin's `update_*` does not assign. The parity suite SHALL compare every step field that is brewed or shown, on customised profiles as well as stock ones.

#### Scenario: Customised fill step
- **WHEN** a D-Flow profile's fill step was renamed and its exit condition turned off, and its pour flow is then changed
- **THEN** the fill step keeps its name and still has no exit condition

#### Scenario: Popup messages on a stock A-Flow profile
- **WHEN** any value of A-Flow / default-medium is changed
- **THEN** its steps keep the popup messages it shipped with

## ADDED Requirements

### Requirement: A profile's brew temperature is its first step's
A profile's brew temperature SHALL be its first step's temperature wherever it is shown, dialed from, or sent to the machine as the temperature to hold between shots. A brew temperature stored in a file SHALL be used only to generate the steps of a Pressure or Flow profile. A saved profile SHALL NOT carry a separate brew temperature.

#### Scenario: A file whose stored temperature matches no step
- **WHEN** a profile storing 88 with every step at 94 is loaded
- **THEN** its brew temperature is 94

#### Scenario: Editing a D-Flow profile's fill temperature
- **WHEN** the fill temperature of D-Flow / default is changed from 88 to 90
- **THEN** its brew temperature is 90
