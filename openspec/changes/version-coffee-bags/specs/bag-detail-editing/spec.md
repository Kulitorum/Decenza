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
