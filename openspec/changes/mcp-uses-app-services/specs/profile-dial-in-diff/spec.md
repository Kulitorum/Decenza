## MODIFIED Requirements

### Requirement: The dial-in difference block SHALL be gated on shape equality, not on how the knowledge entry was reached

Where the app shows a profile's knowledge entry, it SHALL also show a dial-in difference block naming the bundled profile the entry was authored against and listing the user's differing dial-in values. The block SHALL be shown only when the user's profile and that bundled profile are the same shape, as defined by the profile-shape-equivalence capability. The route by which the entry was reached SHALL NOT affect this gate.

#### Scenario: A title-resolved in-place edit shows its differences

- **GIVEN** a user profile that resolves to a knowledge entry through a title step
- **AND** it is the same shape as the bundled profile that entry was authored against
- **AND** its first step's temperature differs from that bundled profile's
- **WHEN** the user opens its knowledge entry
- **THEN** the block SHALL be shown, naming that bundled profile
- **AND** the temperature difference SHALL be listed

#### Scenario: A title-resolved profile of a different shape shows no block

- **GIVEN** a user profile that resolves to a knowledge entry through a title step
- **AND** its frame structure differs from that of every bundled profile carrying that entry
- **WHEN** the user opens its knowledge entry
- **THEN** no block SHALL be shown
- **AND** the knowledge entry SHALL be presented exactly as it is without this capability

#### Scenario: A bundled profile compared with itself shows no block

- **GIVEN** a bundled profile
- **WHEN** the user opens its knowledge entry
- **THEN** no block SHALL be shown

### Requirement: The block SHALL compare only the values a user changes while dialling in

The block SHALL compare exactly the dial-in fields the shape ignores: at profile level, target weight, target volume, maximum and minimum pressure, maximum flow, tank preheat temperature and recommended dose; and per frame in order, its temperature, active setpoint, active exit threshold, exit weight, volume cap, limiter value and display name. No other field SHALL be compared.

#### Scenario: The inactive setpoint is not reported

- **GIVEN** two same-shape profiles whose first frame is pressure-driven
- **AND** their first frames carry different flow setpoint values and equal pressure setpoint values
- **WHEN** the block is produced
- **THEN** that frame SHALL contribute nothing to the block

#### Scenario: Only the matching exit threshold is reported

- **GIVEN** two same-shape profiles whose second frame exits on pressure over a threshold
- **AND** those frames carry different pressure-over thresholds and different flow-under thresholds
- **WHEN** the block is produced
- **THEN** the pressure-over difference SHALL be listed
- **AND** the flow-under difference SHALL NOT be listed

#### Scenario: A change repeated on every frame is reported once

- **GIVEN** two same-shape profiles whose every frame temperature differs by the same amount from the same
  starting value
- **WHEN** the block is produced
- **THEN** one temperature difference SHALL be listed, carrying no frame number

#### Scenario: A renamed frame is reported

- **GIVEN** two same-shape profiles differing only in the display name of one frame
- **WHEN** the block is produced
- **THEN** that rename SHALL be listed
