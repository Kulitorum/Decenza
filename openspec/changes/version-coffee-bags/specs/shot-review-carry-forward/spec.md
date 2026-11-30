# Spec Delta

## MODIFIED Requirements

### Requirement: Shot review saves without changing the next shot
Edits in shot review SHALL save to the completed shot without changing the next-shot setup, active bag or recipe, or their stored dial-in values. The system SHALL apply eligible corrections to the next shot only after explicit acceptance of the carry-forward offer.

#### Scenario: Correcting the most recent shot's beans
- **WHEN** the user selects different beans in the latest shot's review
- **THEN** the shot links the selected bag
- **AND** the next-shot bag, recipe, dose, grind, equipment, temperature and yield remain unchanged

#### Scenario: Correcting grind before leaving
- **WHEN** the user corrects grind in the latest shot's review
- **THEN** the correction is saved to that shot
- **AND** the next-shot grind, active bag and recipe are unchanged until the offer is accepted

## ADDED Requirements

### Requirement: The shot's own save does not change its bag
A bag version created by saving the shot itself (its opened-date stamp) SHALL count as the same bag for the carry-forward comparison. Any other version of the bag created since shot start SHALL count as a bag change.

#### Scenario: First shot of a bag
- **WHEN** the first shot from a bag stamps its opened date, creating a version, and the user corrects that shot in review
- **THEN** the offer is not suppressed by the version

#### Scenario: Bag thawed during review
- **WHEN** the user thaws the active bag, creating a version, while the latest shot's review is open
- **THEN** the offer is suppressed, as for any bag change

