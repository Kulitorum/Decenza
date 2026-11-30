# Spec Delta

## MODIFIED Requirements

### Requirement: A shot stamps the current portion's opened date
When a shot is saved with an active bag whose current portion has no opened date, the system SHALL set the bag's `openedDate` to the shot's local date before the shot links the bag, so the shot shows it. On a bag with shots this creates a version (`bag-versioning`), and the shot links the new version. The rule SHALL be defined once in C++ (`CoffeeBag::openedDateForShot`). The date SHALL remain editable in the Change Beans dialog.

#### Scenario: First shot from a never-frozen bag
- **WHEN** a shot is saved and the active bag has no `frozenDate` and no `openedDate`
- **THEN** the bag's `openedDate` SHALL be set to the shot's date
- **AND** the shot SHALL show that `openedDate`

#### Scenario: Later shots leave the date alone
- **WHEN** a shot is saved and the active bag's `openedDate` is on or after its `defrostDate` (or it has no `defrostDate`)
- **THEN** `openedDate` SHALL NOT change

#### Scenario: First shot from a newly thawed portion
- **WHEN** a shot is saved and the active bag's `openedDate` is earlier than its `defrostDate`
- **THEN** `openedDate` SHALL be set to the shot's date

#### Scenario: Frozen bag with no thaw recorded
- **WHEN** a shot is saved and the active bag has `frozenDate` set and `defrostDate` null
- **THEN** `openedDate` SHALL NOT be set — the shot is taken as one serving out of the freezer with the rest put back

## REMOVED Requirements

### Requirement: Freeze fields captured in shot snapshot
**Reason**: A shot no longer copies the bag's freeze, defrost, opened and storage values; it links the bag version that holds them, and any change to them on a bag with shots creates a version (`bag-versioning`).
**Migration**: The schema migration links each shot to a bag version holding the values it recorded, then drops the shot columns.
