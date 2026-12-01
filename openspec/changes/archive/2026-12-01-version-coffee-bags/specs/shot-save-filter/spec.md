# Spec Delta

## MODIFIED Requirements

### Requirement: Active bag fields written to shot snapshot
Shot save SHALL record the active bag's current bean values (`bean-values`) and SHALL NOT copy any bean field onto the shot.

#### Scenario: Shot saved with frozen bag active
- **WHEN** a shot ends and the active bag has `frozenDate` and `defrostDate` set
- **THEN** the shot records that bag's values and shows its `frozenDate` and `defrostDate`

#### Scenario: Shot saved with no active bag
- **WHEN** a shot ends and `activeBagId` is null
- **THEN** the shot has no bag and shows no storage dates, unless a bean was typed (`bean-values`)

