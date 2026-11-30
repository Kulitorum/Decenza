# Spec Delta

## MODIFIED Requirements

### Requirement: Shot review saves without changing the next shot
Edits in shot review SHALL save to the completed shot without changing the next-shot setup, active bag or recipe, or their stored dial-in values. The system SHALL apply eligible corrections to the next shot only after explicit acceptance of the carry-forward offer.

#### Scenario: Correcting the most recent shot's beans
- **WHEN** the user selects different beans in the latest shot's review
- **THEN** the shot records the selected bag's values
- **AND** the next-shot bag, recipe, dose, grind, equipment, temperature and yield remain unchanged

#### Scenario: Correcting grind before leaving
- **WHEN** the user corrects grind in the latest shot's review
- **THEN** the correction is saved to that shot
- **AND** the next-shot grind, active bag and recipe are unchanged until the offer is accepted

