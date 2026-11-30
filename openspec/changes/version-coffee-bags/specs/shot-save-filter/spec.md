# Spec Delta

## MODIFIED Requirements

### Requirement: Active bag fields written to shot snapshot
Shot save SHALL link the active bag (`bagId`) and SHALL NOT copy any bean field onto the shot; the shot shows its bean, Bean Base link and lifecycle dates through that bag (`bag-versioning`).

#### Scenario: Shot saved with frozen bag active
- **WHEN** a shot ends and the active bag has `frozenDate` and `defrostDate` set
- **THEN** the shot links that bag and shows its `frozenDate` and `defrostDate`

#### Scenario: Shot saved with no active bag
- **WHEN** a shot ends and `activeBagId` is null
- **THEN** the shot has no bag and shows no bean or storage dates, unless a bean was typed (`bag-versioning`, a shot saved with a typed bean gets a bag)
