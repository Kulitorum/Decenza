## REMOVED Requirements

### Requirement: A stored block is removed on sight

**Reason**: Rewriting a user's file because it was loaded is hard to control and has carried unrelated changes into it.
**Migration**: None. Loading ignores the block and keeps its dose; the file is updated when the user saves the profile.

## ADDED Requirements

### Requirement: A stored block leaves the file when the user saves

A profile that still carries a `recipe` block SHALL load without it, with its dose promoted, and the block SHALL be absent from everything the profile produces. Loading a profile SHALL NOT write its file, for this or any other correction.

#### Scenario: Loading leaves the file alone

- **WHEN** a profile file with a block, an old number encoding or no brew temperature is loaded
- **THEN** the profile in memory has no block and has a brew temperature
- **AND** the file is unchanged byte for byte

#### Scenario: Saving writes the current format

- **WHEN** the user saves that profile
- **THEN** the file holds no block, the promoted dose and the current encoding

## MODIFIED Requirements

### Requirement: Removing the block is not a parity loss

The lossless-conversion check behind the profile-sync audit SHALL treat the removal of `recipe` as deliberate rather than as a lost key.

#### Scenario: A profile with a block is still eligible for repair

- **WHEN** a profile carrying a block is checked for lossless conversion against its stripped form
- **THEN** no error is reported

#### Scenario: Other lost keys are still reported

- **WHEN** a conversion drops any key other than `recipe`
- **THEN** that key is still reported as lost
