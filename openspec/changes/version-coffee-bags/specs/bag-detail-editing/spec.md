# Spec Delta

## MODIFIED Requirements

### Requirement: Edited details merge into the beanBaseData blob

Saving the bag editor SHALL merge edited fields into the bag's existing `beanBaseData` blob, preserving untouched keys (`id`, `visualizerCanonicalId`, `canonicalRoasterId`, the `canonical` snapshot, `description`, legacy `image`). Identity edits SHALL also update the blob's working `roasterName` and `roastName`. Cleared fields SHALL be removed from the blob, not stored as empty strings.

#### Scenario: Merge preserves the link and snapshot
- **WHEN** a linked bag's fields are edited and saved
- **THEN** the blob's `id`, `canonicalRoasterId`, and `canonical` snapshot SHALL be unchanged
- **AND** only the edited working keys SHALL differ

#### Scenario: Clearing a field removes the key
- **WHEN** the user clears the region field and saves
- **THEN** the blob SHALL NOT contain a `region` key
- **AND** the details popup SHALL omit the region row (zero footprint per field)

#### Scenario: Downstream consumers see edited data
- **WHEN** a shot is saved after bag details were edited
- **THEN** the shot links the bag holding the edited values (a new version when the bag already had shots, per `bag-versioning`), and the AI advisor bean context and MCP `shots_get_detail` SHALL carry them

#### Scenario: New detail keys are stored

- **WHEN** the user enters a farm, a quality score and a place of purchase and saves
- **THEN** the blob SHALL carry the `farm`, `qualityScore` and `placeOfPurchase` keys

### Requirement: Revert to Bean Base data

When a bag is linked and its working values differ from the `canonical` snapshot, the editor SHALL offer a "Revert to Bean Base data" action. Reverting SHALL restore every canonical-supplied value (identity, roast level, details) over the working keys and remove working detail keys the canonical entry lacked — including a user-added URL — after a confirmation stating that local edits are discarded. A revert is a save: it persists like any edit under `bag-versioning`.

#### Scenario: Revert restores canonical values
- **WHEN** the user edited a linked bag's coffee name and tasting notes, then taps Revert and confirms
- **THEN** the name and tasting notes SHALL return to the canonical entry's values
- **AND** the bag row, blob working keys, and display surfaces SHALL all reflect the canonical values

#### Scenario: Revert removes user additions canonical lacked
- **WHEN** the user added a URL the canonical entry did not carry, then reverts
- **THEN** the `link` key SHALL be removed along with the other local edits

#### Scenario: Revert hidden when nothing differs
- **WHEN** a linked bag's working values equal its `canonical` snapshot
- **THEN** no revert affordance SHALL be shown

#### Scenario: Manual bag has no revert
- **WHEN** the bag has no canonical link
- **THEN** no revert affordance SHALL be shown
