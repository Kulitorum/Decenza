# Spec Delta

## MODIFIED Requirements

### Requirement: Visualizer bag creation at upload time (CM active only)
When CM state is `COFFEE_MANAGEMENT_ACTIVE` and a shot is uploaded with a linked local bag that has no `visualizerBagId`, the system SHALL find-or-create the remote roaster and bag, then link the shot. All versions of a bag SHALL share one Visualizer bag: a new version SHALL inherit its predecessor's `visualizerBagId`, and no version SHALL create a second remote bag.

#### Scenario: A renamed bag keeps its Visualizer bag
- **WHEN** a synced bag with shots is renamed, creating a version, and a shot from the new version is uploaded
- **THEN** that shot links the same Visualizer bag as the earlier shots, and no remote bag is created

#### Scenario: Roaster resolution order
- **WHEN** a remote bag must be created
- **THEN** the roaster SHALL be resolved: `beanBaseData.canonicalRoasterId` passed as `canonical_roaster_id` on creation when present; an existing roaster matched by name via GET /api/roasters; else POST /api/roasters `{name}` — storing the id in `bag.visualizerRoasterId`

#### Scenario: Bag find-or-create
- **WHEN** the roaster id is known
- **THEN** the system SHALL first look for an existing remote bag matching name + roast_date in `GET /api/coffee_bags?roaster_id=<id>` (the server's own CM-enable job dedupes on roaster+name+roast_date; the API create endpoint does not)
- **AND** only POST a new bag when no match exists, with the verified field names: `name`, `roaster_id`, `roast_date`, `roast_level`, `country`, `region`, `farm`, `farmer` (our producer), `variety`, `processing`, `harvest_time`, `quality_score`, `place_of_purchase`, `tasting_notes`, `elevation`, `url` (our link), `frozen_date`, `defrosted_date` (server name for our defrostDate), `notes`, `canonical_coffee_bag_id`
- **AND** store the returned UUID in `bag.visualizerBagId`
- **AND** `startWeightG` SHALL NOT be sent (no server field; the server's free-form `metadata` belongs to the user)

#### Scenario: Shot link via post-upload PATCH
- **WHEN** the upload POST succeeds and CM is active with a known `visualizerBagId`
- **THEN** the system SHALL PATCH the shot with `coffee_bag_id` (and `canonical_coffee_bag_id` when linked — always accepted) using `Accept: application/json` and the `{"shot": {...}}` body — the upload POST itself ignores `coffee_bag_id` (verified)

## ADDED Requirements

### Requirement: A versioned edit pushes to the shared Visualizer bag
An edit that creates a version (`bag-versioning`) SHALL push to the Visualizer bag the version inherited, comparing against the `visualizer_seen` values it inherited, by the same rules as any bag edit.

#### Scenario: A version's edit reaches the shared Visualizer bag
- **WHEN** the user renames a synced bag that has shots, creating a version
- **THEN** the PATCH goes to the bag's existing Visualizer bag and carries the new name
