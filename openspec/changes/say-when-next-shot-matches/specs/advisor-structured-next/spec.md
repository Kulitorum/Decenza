## ADDED Requirements

### Requirement: A value moves from the shot's or from the next shot's settings

The block SHALL include a value when the one recommended differs from the shot's or from `nextShotSetup`, so that it names a change the user has already made and a value to set back to the shot's.

#### Scenario: Setting a value back to the shot's

- **GIVEN** a shot at grind 11 and `nextShotSetup.grinderSetting` of 11.25
- **WHEN** a response recommends keeping the grind at 11
- **THEN** the block contains `grinderSetting: "11"`

#### Scenario: The user has already made the change

- **GIVEN** a shot at grind 11 and `nextShotSetup.grinderSetting` of 11.25
- **WHEN** a response recommends grind 11.25
- **THEN** the block contains `grinderSetting: "11.25"`
