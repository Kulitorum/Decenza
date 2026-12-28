## ADDED Requirements

### Requirement: Brew Settings work with a low-temperature profile
Brew Settings SHALL accept temperatures from 70 to 100 °C, reaching down to the loaded profile's own temperature when that is lower.

#### Scenario: Tea at 60 °C
- **WHEN** the loaded profile brews at 60 °C and the user changes only the dose and taps OK
- **THEN** the settings are applied

#### Scenario: Below the profile
- **WHEN** a temperature of 59 °C is submitted for that profile
- **THEN** it is refused and nothing changes

### Requirement: Tapping the profile field keeps the session
Naming the profile that is already loaded in Brew Settings' Profile field SHALL NOT load it again, so its unsaved edits and the dialed temperature and yield stay.

#### Scenario: Focus and leave the field
- **WHEN** the user taps the Profile field and then another control, without choosing a profile
- **THEN** the loaded profile keeps its unsaved edits and the dialed temperature stays
