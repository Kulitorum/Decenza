# Spec Delta

## MODIFIED Requirements

### Requirement: coffee_bags database table
The system SHALL store bags in a `coffee_bags` SQLite table created by migration 19 in `src/history/shothistorystorage.cpp` (current schema version is 18). The table SHALL include every CoffeeBag field except the shot-visible values, which live in the bag's current `bean_values` row (`bean-values`). All lifecycle fields SHALL be nullable. DB access SHALL follow the `withTempDb()` background-thread pattern.

#### Scenario: Migration from presets
- **WHEN** the app launches after upgrade and the `bean/presets` QSettings key is present
- **THEN** each preset SHALL be converted to a bag row with `inInventory = true` and lifecycle fields null, mapping `brand` → `roasterName`, `type` → `coffeeName`, and `roastDate`/`roastLevel`/`beanBaseId`/`beanBaseData` directly into the bag's current bean values row; legacy grind and equipment are not stored on bags
- **AND** the preset's `name` SHALL be stored in the bag's `notes` when it differs from "{brand} {type}"; `barista` and `showOnIdle` are intentionally dropped (barista is per-shot and already snapshot on every shot; idle visibility is now "in inventory")
- **AND** `bean/selectedPreset` (index) SHALL map to `activeBagId` (the DB id of the corresponding converted row)
- **AND** the `bean/presets` and `bean/selectedPreset` QSettings keys SHALL be removed only after the DB transaction commits successfully

#### Scenario: Migration failure
- **WHEN** the DB transaction fails during preset migration
- **THEN** the app SHALL log the error and leave QSettings intact
- **AND** the app SHALL start with an empty bag inventory rather than crashing

#### Scenario: Presets reappear after migration (device transfer / backup restore)
- **WHEN** the `bean/presets` QSettings key is present AND the `coffee_bags` table is non-empty
- **THEN** presets that do not match an existing bag (case-insensitive `roasterName` + `coffeeName` + `roastDate`) SHALL be imported as new bags; matching presets SHALL be skipped
- **AND** the merge outcome SHALL be logged and the QSettings keys cleared after commit
- **AND** the import SHALL never be skipped wholesale merely because bags already exist

### Requirement: Bags survive restore and transfer with remapped ids
The DB import path (`ShotHistoryStorage::importDatabaseStatic`) SHALL migrate `coffee_bags` and `bean_values` rows and remap `bean_values.bag_id`, `coffee_bags.current_values_id` and `shots.bean_values_id` to the new row ids (`bean-values`). `dye/activeBagId` SHALL be excluded from settings export/import.

#### Scenario: Restoring a backup with bags
- **WHEN** a backup containing a `coffee_bags` table is restored
- **THEN** all bags SHALL be imported with new row ids
- **AND** imported shots SHALL point at the corresponding imported bean values rows, and through them at the imported bags

### Requirement: Selecting an active bag
The system SHALL maintain a single global `activeBagId` in `SettingsDye`, replacing the `bean/selectedPreset` index. The next shot SHALL record the active bag's current bean values (`bean-values`).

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

### Requirement: A linked blob carries a pristine canonical snapshot
A linked `beanBaseData` blob SHALL additionally carry a `canonical` sub-object, the pristine entry snapshot used for revert. Consumers of the flat working keys SHALL ignore it, and bean values rows SHALL carry it unchanged.

#### Scenario: Revert restores the canonical snapshot
- **WHEN** the user reverts a linked bag
- **THEN** the working keys are restored from the `canonical` sub-object

## ADDED Requirements

### Requirement: The Bean Base unlink leaves saved shots and queues bean repair
Dropping a bag's borrowed Bean Base link SHALL be a bag edit under `bean-values`, so saved shots keep the record they were pulled with locally. Uploaded shots of that bag SHALL be flagged for Visualizer bean repair, which works exactly as today, including writing nothing for a shot linked to a Visualizer coffee bag (`visualizer-coffee-management` "What the repair may write to a shot").

#### Scenario: Unlink on a bag with uploaded shots
- **WHEN** a bag with uploaded shots loses a borrowed Bean Base link
- **THEN** its saved shots are unchanged in Decenza, and those shots are flagged for repair

## REMOVED Requirements

### Requirement: The unlink propagates to each bag's shots
**Reason**: Saved shots never change (`bean-values`); the unlink is a bag edit, and the uploads of affected shots are corrected by the repair queue instead.
**Migration**: Replaced by "The Bean Base unlink leaves saved shots and queues bean repair".

### Requirement: Shot snapshot includes bag lifecycle fields
**Reason**: Shots no longer copy bag values; they link the bean values row that holds them (`bean-values`).
**Migration**: The upgrade links each shot to a row holding the lifecycle values it recorded, then drops the shot columns.

### Requirement: Shot snapshots are stored on the shot, not referenced
**Reason**: Replaced by `bean-values`: a shot references a row that is never edited once a shot links it, so a saved shot still never changes.
**Migration**: See `bean-values`, "Existing shots keep the bean they recorded".

### Requirement: shots table gains beanbase_id column for history search
**Reason**: The Bean Base id is read from the shot's bean values row.
**Migration**: The upgrade drops `shots.beanbase_id`, `shots.beanbase_json` and `idx_shots_beanbase_id` after linking every shot.

### Requirement: shots table gains storage_hint and opened_date columns
**Reason**: Shots no longer carry bag lifecycle values.
**Migration**: Dropped with the other shot bean columns.

### Requirement: Every freeze-column path carries the new columns
**Reason**: No shot path reads or writes freeze columns any more.
**Migration**: None beyond the column drop.

### Requirement: coffee_bags table gains storage_hint and opened_date columns
**Reason**: Storage hint and opened date are shot-visible values and live in `bean_values` (`bean-values`).
**Migration**: The upgrade moves each bag's values, including these two, into its current bean values row and drops the bag columns; transfer carries them with `bean_values`.
