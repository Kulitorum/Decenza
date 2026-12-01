# Spec Delta

## MODIFIED Requirements

### Requirement: Keyless canonical identity round-trips to Visualizer
The search path SHALL remain keyless. An entry's `id` and `visualizerCanonicalId` SHALL be the Visualizer canonical UUID that Decenza stores locally and sends on shot upload as `shot[canonical_coffee_bag_id]`, so both systems link the same bean.

#### Scenario: Canonical UUID is the stored and uploaded identity

- **WHEN** a user links a bean from a canonical search entry
- **THEN** the bag's stored `id`/`visualizerCanonicalId` equals the API's `id`
- **AND** that id is sent on shot upload as `shot[canonical_coffee_bag_id]`

#### Scenario: A borrowed record is never stored as a link

- **WHEN** a bag is saved whose roaster or coffee names a different coffee than the record it points at — whether by picking a near-match and typing over the prefilled roaster, or by renaming a bag that was already linked
- **THEN** the canonical id SHALL NOT be stored
- **AND** the descriptive values and product URL from that record SHALL be kept as the user's own data

#### Scenario: A borrowed id already in a shot snapshot is withheld from export

- **WHEN** a shot whose bean values carry a canonical id is uploaded or its metadata is updated, and that record names a different coffee than the values' own roaster and coffee
- **THEN** `canonical_coffee_bag_id` SHALL be omitted from the payload, or sent as null when the update unlinks the shot
- **AND** the shot's bean values SHALL be left unchanged

#### Scenario: An unverifiable snapshot is treated as borrowed

- **WHEN** the stored record cannot be parsed
- **THEN** the link SHALL be treated as conflicted and withheld, because the permissive answer exports an unverified identity claim into the user's cloud history

### Requirement: Export withholds a borrowed id
A shot's bean values are historical and SHALL NOT be rewritten. The export path SHALL apply the same check independently and SHALL withhold a borrowed id at upload time; an update that unlinks a shot sends it as null instead (`visualizer-coffee-management` "How an unlink is sent").

#### Scenario: Snapshot is left unchanged but its id is withheld

- **WHEN** a shot's bean values hold a borrowed canonical id
- **THEN** the values are not rewritten, and the id is withheld from the upload

