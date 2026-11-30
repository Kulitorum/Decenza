# Spec Delta

## ADDED Requirements

### Requirement: A pulled change applies to its own version
A change pulled from a Visualizer bag SHALL apply in place to the exact local bag version linked to that Visualizer bag, current or retired, never following supersession and never creating a version. Visualizer has already applied the change to its shots, so the version's shots in Decenza SHALL show it too, and their Decent uploads SHALL be sent as edited shots.

#### Scenario: Roast date changed on Visualizer for a bag with shots
- **WHEN** a pass pulls a new roast date for a synced bag version that has uploaded shots
- **THEN** that version takes the new roast date in place, its shots show it in Decenza as on visualizer.coffee, and they are sent to Decent as edited shots

#### Scenario: A pull for a version that was retired meanwhile
- **WHEN** a pull for a Visualizer bag arrives after its local version was superseded by a rename
- **THEN** the pulled change applies to the retired version it belongs to, and the current version is unchanged
