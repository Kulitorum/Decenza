## ADDED Requirements

### Requirement: One temperature range
Every control and tool that sets a brew or step temperature SHALL accept 1 to 105 °C, de1app's step editor range, whatever profile is loaded. Brew Settings SHALL also accept the loaded profile's own temperature, which is 0 for a steam-only profile.

#### Scenario: Tea at 60 °C
- **WHEN** the loaded profile brews at 60 °C and the user changes only the dose and taps OK
- **THEN** the settings are applied

#### Scenario: Outside the range
- **WHEN** a temperature of 106 °C is submitted
- **THEN** it is refused and nothing changes

### Requirement: Tapping the profile field keeps the session
Naming the profile that is already loaded in Brew Settings' Profile field SHALL NOT load it again, so its unsaved edits and the dialed temperature and yield stay. Leaving the Profile or Recipe field unchanged SHALL NOT load what it names, even when another device has loaded something else since.

#### Scenario: Focus and leave the field
- **WHEN** the user taps the Profile field and then another control, without choosing a profile
- **THEN** the loaded profile keeps its unsaved edits and the dialed temperature stays

### Requirement: A new or tried profile replaces the session like a load
Creating a profile, or saving or trying one from an editor that is not the loaded one, SHALL reset the dialed temperature and yield as loading that profile does: a ratio carries only within a beverage group.

#### Scenario: New espresso profile after a filter one
- **WHEN** a ratio is dialed on a filter profile and an espresso profile is created
- **THEN** the ratio is cleared, and a ratio dialed afterwards survives loading another espresso profile
