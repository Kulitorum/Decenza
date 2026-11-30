# Spec Delta

## MODIFIED Requirements

### Requirement: Visualizer bag creation at upload time (CM active only)
When CM state is `COFFEE_MANAGEMENT_ACTIVE` and a shot is uploaded with a linked local bag that has no `visualizerBagId`, the system SHALL find-or-create the remote roaster and bag, then link the shot.

#### Scenario: Roaster resolution order
- **WHEN** a remote bag must be created
- **THEN** the roaster SHALL be resolved: `beanBaseData.canonicalRoasterId` passed as `canonical_roaster_id` on creation when present; an existing roaster matched by name via GET /api/roasters; else POST /api/roasters `{name}` — storing the id in `bag.visualizerRoasterId`

#### Scenario: Bag find-or-create
- **WHEN** the roaster id is known
- **THEN** the system SHALL first look for an existing remote bag whose every mapped field equals the local version's, and that no other local bag links, in `GET /api/coffee_bags?roaster_id=<id>` (the server's own CM-enable job dedupes on roaster+name+roast_date; the API create endpoint does not)
- **AND** only POST a new bag when no match exists, with the verified field names: `name`, `roaster_id`, `roast_date`, `roast_level`, `country`, `region`, `farm`, `farmer` (our producer), `variety`, `processing`, `harvest_time`, `quality_score`, `place_of_purchase`, `tasting_notes`, `elevation`, `url` (our link), `frozen_date`, `defrosted_date` (server name for our defrostDate), `notes`, `canonical_coffee_bag_id`
- **AND** store the returned UUID in `bag.visualizerBagId`
- **AND** `startWeightG` SHALL NOT be sent (no server field; the server's free-form `metadata` belongs to the user)

#### Scenario: Shot link via post-upload PATCH
- **WHEN** the upload POST succeeds and CM is active with a known `visualizerBagId`
- **THEN** the system SHALL PATCH the shot with `coffee_bag_id` (and `canonical_coffee_bag_id` when linked — always accepted) using `Accept: application/json` and the `{"shot": {...}}` body — the upload POST itself ignores `coffee_bag_id` (verified)

### Requirement: Bag sync is idempotent across upload cycles
Once `visualizerBagId` is stored locally, no upload cycle SHALL POST another remote bag
for that bag version; the find-before-create lookup additionally protects against
duplicates when local state was lost (e.g. restored backup).

#### Scenario: Next upload cycle after partial failure
- **WHEN** a remote bag was created but the shot PATCH failed
- **THEN** the next upload cycle SHALL reuse the stored `visualizerBagId` and only retry the PATCH

### Requirement: Bag edits auto-push to the linked Visualizer bag

A bag save changing a mapped field SHALL send `PATCH
/api/coffee_bags/{visualizerBagId}` when the bag has a `visualizerBagId` and
Visualizer credentials exist. The PATCH SHALL carry only mapped fields whose
local value differs from the value last seen on Visualizer
(`coffee_bags.visualizer_seen`). After a 200, the sent values SHALL be recorded
as seen. With nothing to send, including no roaster or archive change, no PATCH
SHALL be sent.

#### Scenario: Successful push on edit
- **WHEN** the user edits a linked bag's notes and URL in the bag editor and saves, and the PATCH returns 200
- **THEN** the PATCH carries those two fields only, the Visualizer bag carries the new values
- **AND** `visualizerSyncPending` SHALL be false

#### Scenario: Local clear reaches Visualizer
- **GIVEN** a bag whose notes Visualizer was last seen to hold
- **WHEN** the user clears the notes in Decenza
- **THEN** the PATCH sends `notes: null`, and a later pull does not restore them

#### Scenario: An unpulled Visualizer edit survives
- **GIVEN** the user changed the bag's region on Visualizer since the last pull
- **WHEN** the user edits its notes in Decenza
- **THEN** the PATCH carries the notes and not the region

#### Scenario: Bag without a remote id
- **WHEN** a bag with no `visualizerBagId` is edited
- **THEN** no PATCH SHALL be sent — the existing upload-time find-or-create covers it on the next shot upload

#### Scenario: Dose or grind write-through does not push
- **WHEN** the user adjusts dose or grind setting (bean setters writing through to the bag row)
- **THEN** no Visualizer PATCH SHALL be sent

### Requirement: A bag edit is pushed without waiting for a shot upload

A bag edit that changes a Visualizer-mapped field, from the bag editor, an AI
fill or MCP `bag_update`, SHALL be pushed to the linked Visualizer bag at once,
unless Coffee Management is known to be off. It SHALL NOT wait for a shot upload
to confirm Coffee Management.

#### Scenario: AI fill on a device that does not upload shots
- **GIVEN** the desktop app, with no shot uploaded this session
- **WHEN** the user changes a synced bag's notes and product link and saves
- **THEN** those fields reach Visualizer without any shot being uploaded

## ADDED Requirements

### Requirement: Each bag version has its own Visualizer bag
Each bag version SHALL have its own Visualizer bag holding exactly the values its shots show, because Visualizer rewrites a linked shot's bean fields from its bag. A version SHALL NOT inherit its predecessor's `visualizerBagId`, and the upload-time find-or-create SHALL adopt an existing remote bag only when every field it maps equals the version's and no other local bag links it; otherwise it creates one.

#### Scenario: A renamed bag's shots keep their names on Visualizer
- **WHEN** a synced bag with uploaded shots is renamed, creating a version, and a shot from the new version is uploaded
- **THEN** that shot links a new Visualizer bag with the new name, and the earlier shots on visualizer.coffee still show the old name

#### Scenario: A thawed portion does not reuse the frozen portion's remote bag
- **WHEN** a version created by a thaw has the same name and roast date as its predecessor's Visualizer bag
- **THEN** its first upload creates a new Visualizer bag rather than linking the predecessor's

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot that is on Visualizer is re-pointed to another bag, its update SHALL link the Visualizer shot to the remote bag of its new bag version, creating that remote bag when needed; when the shot's bag is cleared, the update SHALL unlink it from its coffee bag. Either way the shot on visualizer.coffee shows what the shot shows.

#### Scenario: Fixing the wrong bag on an uploaded shot
- **WHEN** the user changes an uploaded shot from bag A to bag B with Coffee Management on
- **THEN** the shot on visualizer.coffee links bag B's remote bag and shows bag B's roaster, coffee and roast date

#### Scenario: Clearing an uploaded shot's bag
- **WHEN** the user clears the bag of a shot that is on Visualizer and linked to a coffee bag there
- **THEN** the update unlinks the shot from that coffee bag, so visualizer.coffee no longer shows the old bean

### Requirement: Only an in-place bag edit is pushed
A bag edit that creates a version SHALL push nothing: the old version's Visualizer bag keeps what its shots show, and the new version gets its own Visualizer bag at its first upload. An edit made in place pushes as before.

#### Scenario: Renaming a synced bag with shots
- **WHEN** the user renames a synced bag that has uploaded shots
- **THEN** no PATCH is sent to its Visualizer bag

