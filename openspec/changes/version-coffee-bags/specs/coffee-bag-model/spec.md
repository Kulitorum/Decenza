# Spec Delta

## MODIFIED Requirements

### Requirement: A linked blob carries a pristine canonical snapshot
A linked `beanBaseData` blob SHALL additionally carry a `canonical` sub-object, the pristine entry snapshot used for revert. Consumers of the flat working keys SHALL ignore it, and a bag version SHALL carry it unchanged, so a shot reads it through its bag.

#### Scenario: Revert restores the canonical snapshot
- **WHEN** the user reverts a linked bag
- **THEN** the working keys are restored from the `canonical` sub-object

### Requirement: Selecting an active bag
The system SHALL maintain a single global `activeBagId` in `SettingsDye`, replacing the `bean/selectedPreset` index. The next shot SHALL link the active bag, and the active bag's fields SHALL be the bean that shot shows. When a bag edit creates a version of the active bag, the new version SHALL become the active bag.

#### Scenario: Bag selection applies bean fields and keeps equipment and grind
- **WHEN** the user selects a bag
- **THEN** the bag supplies its bean fields and the current equipment, grind and RPM remain unchanged

#### Scenario: Bag selection applies dose and yield spec to the machine
- **WHEN** a bag with a stored `doseWeightG` and a yield spec whose mode is not `none` is selected, and no recipe is active
- **THEN** the dose SHALL drive the next shot's dose (`dyeBeanWeight`)
- **AND** switching the bean SHALL first reset the brew overrides to the active profile's defaults, then re-apply the bag's yield spec to the session anchor — so the next shot's target is the bean's own, and a bag without an anchor stays at the profile default
- **AND** the bag's yield spec is NOT routed through `dyeDrinkWeight` (which remains plain DYE drink-weight metadata)

#### Scenario: Recipe-driven bag selection does not overwrite the recipe's dose
- **WHEN** a bag with a stored `doseWeightG` is selected while a recipe supplying a dose is active
- **THEN** the next shot's dose SHALL remain the recipe's
- **AND** the bag's dose SHALL NOT be written to `dyeBeanWeight`

#### Scenario: A bag's own anchor is a baseline, not an override
- **WHEN** a bag holding `{42.0, absolute}` is active, no recipe is active, and the profile's `target_weight` is 36 g
- **THEN** every surface SHALL render 42 g as the BASELINE — un-highlighted, with no `36.0 → 42.0g` arrow on the Shot Plan — because the bean's yield is its design, not a deviation from the profile (the `yield-anchor` ladder resolves the baseline; a bag's anchor is button-protected and therefore always deliberate)
- **AND** only a per-brew deviation FROM 42 g SHALL highlight, arrowing against the bean's 42 g rather than the profile's 36 g
- **AND** pressing "Update Bag" on a deviation SHALL make the shown value the bean's stored spec, clearing the highlight on every surface

#### Scenario: Recipe-driven bag selection does not overwrite the recipe's anchor
- **WHEN** a recipe holding `{2.0, ratio}` is activated and activation selects the recipe's own linked bag, which holds `{40.0, absolute}`
- **THEN** the session anchor is `{2.0, ratio}`
- **AND** the bag's yield spec is not applied

#### Scenario: A manual bean switch still hands the brew to the bag
- **WHEN** a recipe is active and the user manually changes the active bean
- **THEN** the recipe deactivates (`recipe-activation`), so no recipe is active and the newly selected bag's yield spec applies normally

#### Scenario: New bag with no dose or yield spec yet
- **WHEN** a bag with a null/0 `doseWeightG` and a yield mode of `none` is selected
- **THEN** the current global dose SHALL remain in effect and the brew yield SHALL follow the profile default
- **AND** the bag SHALL adopt the dose on the first edit or shot save, and its yield spec only when the user presses "Update Bag" in brew settings

#### Scenario: A bag's dose is not known until its row arrives
- **WHEN** a bag is selected and a profile carrying a recommended dose is loaded before that bag's row has been read
- **THEN** the profile's dose SHALL NOT be applied
- **AND** the bag's stored `doseWeightG` SHALL be unchanged

The row load is asynchronous, so between the selection and its arrival the bag is indistinguishable
from one holding no dose. Reading it as empty would let the profile's dose through — and because
that write travels back to the bag, it would replace the dose the bean actually remembered
(`dose-source-precedence`).

#### Scenario: No active bag
- **WHEN** no bag is selected (`activeBagId` is null or references a deleted bag)
- **THEN** the bean summary SHALL display "No beans selected" and prompt the user to select a bag

### Requirement: The unlink propagates to each bag's shots
The unlink SHALL be a bag edit under `bag-versioning`: on a bag with shots it creates a version without the borrowed link, and the saved shots keep the record they were pulled with. Uploaded shots of those bags SHALL additionally be flagged for repair, so their uploads match the shots.

#### Scenario: Uploaded shots are queued for repair
- **WHEN** an unlinked bag has shots that were already uploaded
- **THEN** those shots are flagged for repair

#### Scenario: Unlink leaves saved shots as they were
- **WHEN** a bag with shots loses a borrowed Bean Base link that named another coffee
- **THEN** a new version has no link, and the saved shots are unchanged

## ADDED Requirements

### Requirement: coffee_bags records supersession
A schema migration SHALL add a nullable `superseded_by` column to `coffee_bags`, set only on a retired version and naming the bag that replaced it, and the `CoffeeBag` value type SHALL carry it.

#### Scenario: A rename records the replacement
- **WHEN** a bag with shots is renamed
- **THEN** the old row's `superseded_by` names the new version, and the new version's is empty

## REMOVED Requirements

### Requirement: Shot snapshot includes bag lifecycle fields
**Reason**: Shots no longer copy bag values; a freeze, defrost, opened or storage change on a bag with shots creates a bag version instead (`bag-versioning`).
**Migration**: The schema migration links each shot to a bag version holding the lifecycle values it recorded, then drops `frozen_date`, `defrost_date`, `storage_hint` and `opened_date` from `shots`.

### Requirement: Shot snapshots are stored on the shot, not referenced
**Reason**: Replaced by versioned bags: a shot references a bag version, and an edit that would change what a shot shows creates a new version, so a saved shot still never changes.
**Migration**: See `bag-versioning`, "Existing shots keep the bean they recorded".

### Requirement: shots table gains beanbase_id column for history search
**Reason**: The Bean Base id is read from the shot's bag; history search on it joins `coffee_bags`.
**Migration**: The schema migration drops `shots.beanbase_id`, `shots.beanbase_json` and `idx_shots_beanbase_id` after linking every shot to a bag.

### Requirement: shots table gains storage_hint and opened_date columns
**Reason**: Shots no longer carry bag lifecycle values.
**Migration**: Dropped with the other shot bean columns; device transfer from an older source maps those values to a bag version on import.

### Requirement: Every freeze-column path carries the new columns
**Reason**: No shot path reads or writes freeze columns any more.
**Migration**: None beyond the column drop.
