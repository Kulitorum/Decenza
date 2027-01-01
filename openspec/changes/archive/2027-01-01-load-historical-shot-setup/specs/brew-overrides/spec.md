# Historical shot loading

## ADDED Requirements

### Requirement: Load the historical profile before restoring shot parameters

History and Auto-Favorites SHALL use the selected shot’s valid saved profile as the basis for Shot History Parameter Retrieval, ahead of any same-title installed profile. Loading SHALL require no extra confirmation and preserve installed versions. If the copy is missing or unusable, the app SHALL try the matching installed profile. If neither is usable it SHALL report failure without changing the current setup.

#### Scenario: Profile edited under its original title
- **WHEN** a user loads a shot saved with a five-second preinfusion and the installed profile now specifies eight seconds
- **THEN** the active brew plan uses the historical five seconds and restores that shot’s recorded settings relative to its historical defaults
- **AND** selecting the installed profile later still gives eight seconds

#### Scenario: Profile renamed or removed
- **WHEN** a shot has a valid saved profile and its former title is absent from the library
- **THEN** Load restores the saved version without overwriting a renamed profile

#### Scenario: No ratings filter in History
- **WHEN** the user explicitly loads a low-rated shot in History
- **THEN** that exact shot is loaded regardless of the best shot in its group

#### Scenario: Older or imported shot lacks a usable copy
- **WHEN** the snapshot is absent or invalid and a matching installed profile is usable
- **THEN** the installed profile supplies defaults for the existing shot settings restoration

#### Scenario: Neither source is usable
- **WHEN** the snapshot cannot be used and no matching profile can be loaded
- **THEN** the load fails and the active profile, bag, equipment and brew settings stay unchanged
