# Spec Delta

## ADDED Requirements

### Requirement: An imported bag remembers its Beanconqueror records
A bag created by a Beanconqueror import SHALL carry `beanconquerorIds`, the Beanconqueror record and frozen-group ids it was made from. It SHALL be a bag marker under bean-values "Bag markers are not part of the bean values": kept on the bag, merged into its blob on read, never in a shot's values. It SHALL NOT be shown, sent to Visualizer or affect `isLinked`, and SHALL survive every bag edit.

#### Scenario: Import ids survive an edit
- **GIVEN** a bag carrying `beanconquerorIds`
- **WHEN** the user edits the bag's details and saves
- **THEN** the bag SHALL still carry the same `beanconquerorIds`

#### Scenario: Import ids do not link the bag
- **WHEN** a bag carries `beanconquerorIds` and no canonical `id`
- **THEN** the bag SHALL be unlinked
