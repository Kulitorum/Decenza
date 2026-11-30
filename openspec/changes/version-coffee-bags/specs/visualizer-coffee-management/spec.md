# Spec Delta

## MODIFIED Requirements

### Requirement: Visualizer bag creation at upload time (CM active only)
When CM state is `COFFEE_MANAGEMENT_ACTIVE`, Visualizer's upload parser SHALL be what finds or creates the remote bag for an uploaded shot, from the shot's roaster, name and roast date. After the upload the system SHALL read back the bag the shot was linked to and store its id on the shot's bag, resetting that bag's seen state whenever the stored id changes.

#### Scenario: Roaster resolution order
- **WHEN** a remote bag must be created
- **THEN** the roaster SHALL be resolved: `beanBaseData.canonicalRoasterId` passed as `canonical_roaster_id` on creation when present; an existing roaster matched by name via GET /api/roasters; else POST /api/roasters `{name}` — storing the id in `bag.visualizerRoasterId`

#### Scenario: Bag find-or-create
- **WHEN** a shot is uploaded with CM active
- **THEN** Visualizer's parser links it to the bag matching its roaster, name and roast date, creating one if none exists
- **AND** the system stores that bag's id on the shot's bag, resetting the bag's seen state if the id changed

#### Scenario: Shot link via post-upload PATCH
- **WHEN** the upload POST succeeds and CM is active
- **THEN** the system reads back the shot's `coffee_bag_id` instead of sending one; it PATCHes `coffee_bag_id` only when a saved shot is pointed at another bag

### Requirement: Roaster rename and dose or grind writes

A roaster name change SHALL NOT be pushed to a linked Visualizer bag; Visualizer's parser files the next uploaded shot under the new roaster (see "Identity fields are never pushed to a linked Visualizer bag"). Dose and grind write-throughs SHALL NOT trigger a push, because
they are not Visualizer-stored fields (the shipped `touchesVisualizerFields`
gate).

#### Scenario: Roaster rename re-points the roaster

- **WHEN** the roaster name of a linked bag changes
- **THEN** the Visualizer bag's roaster is not changed, and the next uploaded shot is filed under the new roaster

## ADDED Requirements

### Requirement: Identity fields are never pushed to a linked Visualizer bag
No push to a Visualizer bag (an edit, a retry or a pending push) SHALL carry roaster, name, roast date or roast level, because Visualizer rewrites every linked shot from those fields; its upload parser sets them from each uploaded shot. Other mapped fields SHALL push as before.

#### Scenario: Renaming a synced bag
- **WHEN** the user renames a synced bag whose shots are on visualizer.coffee
- **THEN** no name is pushed, the earlier shots there keep the old name, and the next uploaded shot is filed by Visualizer under a bag with the new name

#### Scenario: A roast-level change is an accepted gap
- **WHEN** only a synced bag's roast level changes and a shot is then uploaded
- **THEN** Visualizer files the shot under the same Visualizer bag (it matches on roaster, name and roast date) and shows that bag's original roast level on visualizer.coffee, while Decenza shows the new one; this difference is accepted

#### Scenario: A later push after a roast-level edit
- **WHEN** the user edits a synced bag's roast level, a shot is uploaded, and the user then edits its tasting notes
- **THEN** the PATCH carries the tasting notes only

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot that is on Visualizer is pointed at another bag, its update SHALL link the Visualizer shot to the new bag's Visualizer bag (creating that link as an upload would), or unlink it from its coffee bag when the shot no longer has a bag, so Visualizer's bag cannot overwrite the corrected bean.

#### Scenario: Fixing the wrong bag on an uploaded shot
- **WHEN** the user changes an uploaded shot from bag A to bag B with Coffee Management on
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag and shows bag B's roaster, coffee and roast date
