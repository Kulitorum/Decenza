# Spec Delta

## ADDED Requirements

### Requirement: A bag remembers its Beanconqueror origin
A bag created or matched by a Beanconqueror import SHALL carry `beanconquerorId` in its `beanBaseData` blob: the Beanconqueror record id, or the frozen-group id for a collapsed group. The key SHALL NOT be shown to the user, SHALL NOT be sent to Visualizer, SHALL NOT affect `isLinked`, and SHALL survive every bag edit.

#### Scenario: Import id survives an edit
- **GIVEN** a bag carrying `beanconquerorId`
- **WHEN** the user edits the bag's details and saves
- **THEN** the bag SHALL still carry the same `beanconquerorId`

#### Scenario: Import id does not link the bag
- **WHEN** a bag carries `beanconquerorId` and no canonical `id`
- **THEN** the bag SHALL be unlinked
