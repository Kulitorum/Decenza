# Spec Delta

## ADDED Requirements

### Requirement: A pulled change reaches only the shots Visualizer changed
A change pulled from a Visualizer bag SHALL reach exactly the local shots confirmed linked to that Visualizer bag (the link to it succeeded), never following supersession. When every shot of the bag version is so confirmed, the version SHALL take the change in place. Otherwise a new version with the change SHALL take the Visualizer link and the confirmed shots, and every other shot SHALL keep the old version. The affected shots SHALL be sent to Decent as edited.

#### Scenario: Roast date changed on Visualizer for a bag with shots
- **WHEN** a pass pulls a new roast date for a synced bag version whose shots are all on Visualizer
- **THEN** that version takes the new roast date in place, its shots show it in Decenza as on visualizer.coffee, and they are sent to Decent as edited shots

#### Scenario: Some shots were never uploaded
- **WHEN** a pulled change arrives for a bag version with some shots confirmed linked to that coffee bag and some never uploaded
- **THEN** the confirmed shots move to a new version with the change, and the never-uploaded shots still show the old values

#### Scenario: An upload whose coffee-bag link failed
- **WHEN** a shot was uploaded but its link to the coffee bag did not succeed, and a change to that coffee bag is pulled
- **THEN** that shot keeps the old values, because Visualizer did not change it

#### Scenario: A pull for a version that was retired meanwhile
- **WHEN** a pull for a Visualizer bag arrives after its local version was superseded by a rename
- **THEN** the pulled change reaches that retired version's uploaded shots, and the current version is unchanged
