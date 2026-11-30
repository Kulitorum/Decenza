# Spec Delta

## MODIFIED Requirements

### Requirement: Coffee Management capability detection via probe PATCH
The system SHALL detect the CM state from the upload read-back, with no probe PATCH:
a just-uploaded shot that Visualizer linked to a coffee bag caches `COFFEE_MANAGEMENT_ACTIVE`;
a 403 from a bag or roaster request caches `NO_COFFEE_MANAGEMENT`; anything else leaves
the state `UNKNOWN`, re-evaluated on a later upload.

#### Scenario: Probe outcomes
- **WHEN** the read-back of a just-uploaded shot shows a `coffee_bag_id`
- **THEN** CM state SHALL be cached as `COFFEE_MANAGEMENT_ACTIVE`
- **WHEN** the read-back shows no coffee bag, fails, or returns 401, 429, a 5xx or a network error
- **THEN** CM state SHALL remain `UNKNOWN` and be re-evaluated on a later upload; transient failures never cache a negative state

#### Scenario: Probe bag id source
- **WHEN** CM state is being detected
- **THEN** no bag or other object is created on Visualizer for detection; only the read-back of a real upload is used

#### Scenario: CM state re-evaluated on connection test
- **WHEN** the user runs a connection test in credentials settings
- **THEN** the cached CM state SHALL be reset to `UNKNOWN` and re-detected on the next upload cycle

### Requirement: Visualizer bag creation at upload time (CM active only)
When CM state is `COFFEE_MANAGEMENT_ACTIVE`, Visualizer's upload parser SHALL find or create the coffee bag for an uploaded shot from its roaster, name and roast date. After the upload the system SHALL read back the linked bag, store its id on the uploaded shot's bean values row, and enrich the remote bag with the row's details and its roaster's canonical id.

#### Scenario: Roaster resolution order
- **WHEN** Visualizer's parser created the coffee bag and its roaster for an upload
- **THEN** the read-back enrichment sets the roaster's `canonical_roaster_id` from the row's `beanBaseData.canonicalRoasterId` when present; Decenza creates no roaster itself

#### Scenario: Bag find-or-create
- **WHEN** a shot is uploaded with CM active
- **THEN** Visualizer's parser links it to the bag matching its roaster, name and roast date, creating one if none exists
- **AND** the system stores that bag's id on the shot's bean values row, resetting the row's seen state if the id changed

#### Scenario: Shot link via post-upload PATCH
- **WHEN** the upload POST succeeds and CM is active
- **THEN** the system reads back the shot's `coffee_bag_id` instead of sending one; `coffee_bag_id` is PATCHed only when a saved shot is pointed at another bag

### Requirement: Bag edits auto-push to the linked Visualizer bag

A bag save changing a mapped field no shot shows (notes, archive state) SHALL send
`PATCH /api/coffee_bags/{id}` to each Visualizer bag its rows name, when credentials exist. The PATCH SHALL carry only mapped fields whose
local value differs from the value last seen on Visualizer
(`coffee_bags.visualizer_seen`). After a 200, the sent values SHALL be recorded
as seen. With nothing to send, including no roaster or archive change, no PATCH
SHALL be sent.

#### Scenario: Successful push on edit
- **WHEN** the user edits a linked bag's notes in the bag editor and saves, and the PATCH returns 200
- **THEN** the PATCH carries the notes only, the Visualizer bag carries the new values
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
- **WHEN** the user changes a synced bag's notes and saves
- **THEN** the notes reach Visualizer without any shot being uploaded

### Requirement: Bag field mapping for identity and dates

The identity and date fields SHALL map as below, and SHALL be sent only by the read-back enrichment of a remote bag a row was just linked to, never by an edit push: `coffeeName` to `name`, `roastDate`
to `roast_date`, `roastLevel` to `roast_level`, `frozenDate` to `frozen_date`,
`defrostDate` to `defrosted_date`, `notes` to `notes` (as HTML), and
`beanBaseId` to `canonical_coffee_bag_id`.

#### Scenario: Identity and date fields reach Visualizer
- **WHEN** a shot is uploaded from a bean values row with frozen and defrost dates and Visualizer links a bag that lacks them
- **THEN** the enrichment PATCH carries `frozen_date` and `defrosted_date`

### Requirement: Edit-push failure handling

A retryable push failure (network error, 429, 5xx) SHALL set the bag's
`visualizerSyncPending` flag. The bag SHALL be re-pushed after the next shot
upload and at the end of each edit-pull pass, sending only the fields that still
differ, and the flag SHALL be cleared on success. Retries are event-driven, with
no timer.

#### Scenario: Offline edit retried at next upload
- **WHEN** a bag edit's PATCH fails with a network error and a shot is later uploaded
- **THEN** the upload cycle SHALL re-send the bag PATCH and clear `visualizerSyncPending` on 200

#### Scenario: Offline edit retried without a shot upload
- **WHEN** a bag edit's PATCH fails with a network error and an edit-pull pass later completes
- **THEN** the bag PATCH is re-sent and `visualizerSyncPending` cleared on 200

#### Scenario: Rename collides with an existing remote bag
- **WHEN** a push returns 422
- **THEN** the local edit SHALL be kept, the flag cleared, and the user notified once — no repeated retries

#### Scenario: Premium lapsed
- **WHEN** the push returns 403
- **THEN** the flag SHALL be cleared and CM state cached as `NO_COFFEE_MANAGEMENT`, suppressing further edit-time pushes until a connection test resets the state

### Requirement: Roaster rename and dose or grind writes

A roaster name change SHALL NOT be pushed to a Visualizer bag; Visualizer's parser files the next uploaded shot under the new roaster. Dose and grind write-throughs SHALL NOT trigger a push, because
they are not Visualizer-stored fields (the shipped `touchesVisualizerFields`
gate).

#### Scenario: Roaster rename re-points the roaster

- **WHEN** the roaster name of a linked bag changes
- **THEN** no Visualizer bag's roaster is changed, and the next uploaded shot is filed under the new roaster

## ADDED Requirements

### Requirement: Visualizer bags are recorded per bean values row
The Visualizer bag id and its seen state SHALL be stored on a bean values row, set from the read-back of a shot uploaded with that row. Rows of one bag MAY name different Visualizer bags, and rows that Visualizer files together (same roaster, name and roast date) MAY name the same one.

#### Scenario: Uploading an older shot after a rename
- **WHEN** a shot pulled before its bag was renamed is uploaded afterwards
- **THEN** its Visualizer bag id is stored on its own row, and the bag's current row keeps its own link

### Requirement: Identity fields are never pushed to a Visualizer bag
No push to a Visualizer bag (an edit, a retry or a pending push) SHALL carry roaster, name, roast date or roast level, because Visualizer rewrites every linked shot from those fields.

#### Scenario: Renaming a synced bag
- **WHEN** the user renames a synced bag whose shots are on visualizer.coffee
- **THEN** no name is pushed, the earlier shots there keep the old name, and the next uploaded shot is filed under a bag with the new name

#### Scenario: A roast-level change is an accepted gap
- **WHEN** only a synced bag's roast level changes and a shot is then uploaded
- **THEN** Visualizer files the shot under the same Visualizer bag (it matches on roaster, name and roast date) and shows that bag's original roast level, while Decenza shows the new one; this difference is accepted

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot on Visualizer is pointed at another bag, its update SHALL PATCH `coffee_bag_id` to the Visualizer bag named by the shot's new bean values row, or, when that row names none, unlink the shot from its coffee bag and send its bean fields, so Visualizer's bag cannot overwrite the corrected bean.

#### Scenario: Re-pointing to a synced bag
- **WHEN** the user changes an uploaded shot from bag A to bag B whose current row names a Visualizer bag
- **THEN** the shot on visualizer.coffee links that bag and shows bag B's roaster, coffee and roast date

#### Scenario: Re-pointing to a bag never uploaded
- **WHEN** the user changes an uploaded shot to a bag whose current row names no Visualizer bag
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows bag B's bean

## REMOVED Requirements

### Requirement: Bag sync is idempotent across upload cycles
**Reason**: Decenza never POSTs a coffee bag; Visualizer's upload parser finds or creates it and Decenza reads the link back ("Visualizer bag creation at upload time").
**Migration**: None; there is no client-side bag creation to make idempotent.
