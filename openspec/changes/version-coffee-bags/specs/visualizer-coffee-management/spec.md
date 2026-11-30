# Spec Delta

## ADDED Requirements

### Requirement: Each bag version has its own Visualizer bag
Each bag version SHALL have its own Visualizer bag holding exactly the values its shots show, because Visualizer rewrites a linked shot's bean fields from its bag. A version SHALL NOT inherit its predecessor's `visualizerBagId`, and the upload-time find-or-create SHALL NOT adopt a remote bag already linked to another local bag.

#### Scenario: A renamed bag's shots keep their names on Visualizer
- **WHEN** a synced bag with uploaded shots is renamed, creating a version, and a shot from the new version is uploaded
- **THEN** that shot links a new Visualizer bag with the new name, and the earlier shots on visualizer.coffee still show the old name

#### Scenario: A thawed portion does not reuse the frozen portion's remote bag
- **WHEN** a version created by a thaw has the same name and roast date as its predecessor's Visualizer bag
- **THEN** its first upload creates a new Visualizer bag rather than linking the predecessor's

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot that is on Visualizer is re-pointed to another bag, its update SHALL link the Visualizer shot to the remote bag of its new bag version, creating that remote bag when needed, so the shot on visualizer.coffee shows the new bag's values.

#### Scenario: Fixing the wrong bag on an uploaded shot
- **WHEN** the user changes an uploaded shot from bag A to bag B with Coffee Management on
- **THEN** the shot on visualizer.coffee links bag B's remote bag and shows bag B's roaster, coffee and roast date

