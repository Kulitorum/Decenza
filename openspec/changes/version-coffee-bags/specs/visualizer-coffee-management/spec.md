# Spec Delta

## MODIFIED Requirements

### Requirement: Roaster rename and dose or grind writes

A roaster name change SHALL re-resolve the roaster and re-point `roaster_id`
when it changed, unless the bag has uploaded shots (see "Identity edits are not pushed once shots are uploaded"). Dose and grind write-throughs SHALL NOT trigger a push, because
they are not Visualizer-stored fields (the shipped `touchesVisualizerFields`
gate).

#### Scenario: Roaster rename re-points the roaster

- **WHEN** the roaster name of a linked bag with no uploaded shots changes
- **THEN** the roaster is re-resolved and `roaster_id` is re-pointed when the roaster changed

## ADDED Requirements

### Requirement: Identity edits are not pushed once shots are uploaded
A bag edit SHALL NOT push its roaster, name, roast date or roast level to a Visualizer bag that has uploaded shots, because Visualizer rewrites every linked shot from those four fields. Such an edit SHALL instead clear the bag's Visualizer link and seen state, so the next upload is linked by Visualizer's own parser to a bag matching the new values and that link is read back. Other mapped fields SHALL push as before.

#### Scenario: Renaming a synced bag with uploaded shots
- **WHEN** the user renames a synced bag whose shots are on visualizer.coffee
- **THEN** no name is pushed, the earlier shots there keep the old name, and the next uploaded shot is linked to a Visualizer bag with the new name, not the old one

#### Scenario: Tasting notes still push
- **WHEN** the user edits the tasting notes of a synced bag with uploaded shots
- **THEN** the notes reach its Visualizer bag

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot that is on Visualizer is pointed at another bag, its update SHALL link the Visualizer shot to the new bag's Visualizer bag (creating that link as an upload would), or unlink it from its coffee bag when the shot no longer has a bag, so Visualizer's bag cannot overwrite the corrected bean.

#### Scenario: Fixing the wrong bag on an uploaded shot
- **WHEN** the user changes an uploaded shot from bag A to bag B with Coffee Management on
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag and shows bag B's roaster, coffee and roast date

