# Spec Delta

## ADDED Requirements

### Requirement: A bag remembers its Beanconqueror origin as a marker
A bag created or matched by a Beanconqueror import SHALL carry `beanconquerorId`: the Beanconqueror record id, or the frozen-group id for a collapsed group. It SHALL be a bag marker under bean-values "Bag markers are not part of the bean values": kept on the bag, merged into its blob on read, never in a shot's values. It SHALL NOT be shown, sent to Visualizer or affect `isLinked`, and SHALL survive every bag edit.

#### Scenario: Import id survives an edit
- **GIVEN** a bag carrying `beanconquerorId`
- **WHEN** the user edits the bag's details and saves
- **THEN** the bag SHALL still carry the same `beanconquerorId`

#### Scenario: Import id does not link the bag
- **WHEN** a bag carries `beanconquerorId` and no canonical `id`
- **THEN** the bag SHALL be unlinked

#### Scenario: Stamping the id creates no bean values row
- **GIVEN** a hand-entered bag whose current bean values row a shot links
- **WHEN** an import matches the bag and stamps `beanconquerorId` without filling any other field
- **THEN** no bean values row SHALL be created
- **AND** shots saved afterwards SHALL NOT record `beanconquerorId`
