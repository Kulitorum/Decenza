# Spec Delta

## ADDED Requirements

### Requirement: A bag remembers its Beanconqueror records as a marker
A bag created or matched by a Beanconqueror import SHALL carry `beanconquerorIds`: every Beanconqueror record id and frozen-group id the bag holds. It SHALL be a bag marker under bean-values "Bag markers are not part of the bean values": kept on the bag, merged into its blob on read, never in a shot's values. It SHALL NOT be shown, sent to Visualizer or affect `isLinked`, and SHALL survive every bag edit.

#### Scenario: Import id survives an edit
- **GIVEN** a bag carrying `beanconquerorIds`
- **WHEN** the user edits the bag's details and saves
- **THEN** the bag SHALL still carry the same `beanconquerorIds`

#### Scenario: Import id does not link the bag
- **WHEN** a bag carries `beanconquerorIds` and no canonical `id`
- **THEN** the bag SHALL be unlinked

#### Scenario: Stamping the id creates no bean values row
- **GIVEN** a hand-entered bag whose current bean values row a shot links
- **WHEN** an import matches the bag and stamps `beanconquerorIds` without filling any other field
- **THEN** no bean values row SHALL be created
- **AND** shots saved afterwards SHALL NOT record `beanconquerorIds`
