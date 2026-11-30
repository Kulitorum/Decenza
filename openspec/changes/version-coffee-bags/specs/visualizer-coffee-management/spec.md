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
A bag edit SHALL NOT push its roaster, name, roast date or roast level to a Visualizer bag that has uploaded shots, because Visualizer rewrites every linked shot from those four fields. The next upload of a shot with the new values SHALL be filed by Visualizer under a bag matching them. Other mapped fields SHALL push as before.

#### Scenario: Renaming a synced bag with uploaded shots
- **WHEN** the user renames a synced bag whose shots are on visualizer.coffee
- **THEN** no name is pushed, the earlier shots there keep the old name, and the next uploaded shot shows the new one

#### Scenario: Tasting notes still push
- **WHEN** the user edits the tasting notes of a synced bag with uploaded shots
- **THEN** the notes reach its Visualizer bag

