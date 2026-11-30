# Spec Delta

## MODIFIED Requirements

### Requirement: Other coffee bag state on Visualizer is pulled into Decenza

Each bag version holding a Visualizer link SHALL be read in the same pass (`GET
/api/coffee_bags/:id`). A field (roast date, roast level, frozen and defrosted
dates, notes, descriptive attributes) whose remote value differs from the value
Visualizer was last known to hold SHALL be taken when the local value still
equals that last-known value, and kept if changed locally too. Remote values
SHALL be recorded as seen. Pulled changes SHALL NOT be pushed back.

#### Scenario: Frozen on Visualizer
- **WHEN** the user taps Freeze on a synced bag on visualizer.coffee
- **THEN** the local bag's frozen date becomes that date and its defrost date is cleared

#### Scenario: A local clear is not undone
- **GIVEN** a bag whose tasting notes the user cleared in Decenza
- **WHEN** a pass reads the bag before that clear has reached Visualizer, or after
- **THEN** the local tasting notes stay empty

#### Scenario: Photo only in Decenza
- **WHEN** a synced bag has a photo in Decenza and none on Visualizer
- **THEN** the photo is uploaded to the Visualizer bag

### Requirement: Coffee bag archive state syncs both ways

The application SHALL keep, per synced bag, the `archived_at` visualizer.coffee
was last known to hold. Each pass SHALL read every bag's `archived_at` from the
bag list. When it differs from the known value, an archive SHALL mark the local
bag finished, a restore SHALL return it to inventory unless it is a retired version, and the new value SHALL be
recorded. Pulled changes SHALL NOT be pushed back.

#### Scenario: Archived on Visualizer
- **WHEN** the user archives a synced bag on visualizer.coffee and the next pass runs
- **THEN** the bag is marked finished in Decenza, as if Bag Finished had been tapped

#### Scenario: Finished in Decenza
- **WHEN** the user taps Bag Finished on a synced bag in Decenza
- **THEN** the bag is archived on visualizer.coffee

#### Scenario: First sight is recorded, not acted on
- **GIVEN** a bag archived on Visualizer before this sync existed and still in use in Decenza
- **WHEN** the first pass reads it
- **THEN** the bag stays in inventory in Decenza

#### Scenario: An edit does not undo an unpulled archive
- **GIVEN** a bag archived on Visualizer since the last pass
- **WHEN** the user edits its tasting notes in Decenza before the next pass
- **THEN** the push carries the notes and no `archived_at`, and the bag stays archived there

## ADDED Requirements

### Requirement: A pulled change reaches only the shots Visualizer changed
A pulled change to a shot-visible value (`bag-versioning`) SHALL reach exactly the local shots confirmed linked to that Visualizer bag (the link to it succeeded), never following supersession. When every shot of the bag version is so confirmed, the version SHALL take the change in place. Otherwise a new version with the change SHALL take the Visualizer link and the confirmed shots, and every other shot SHALL keep the old version. The affected shots SHALL be sent to Decent as edited.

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

### Requirement: A pulled value no shot shows applies in place
A pulled change to a value no shot shows (`bag-versioning`), such as the bag's notes, SHALL apply in place to the version linked to that Visualizer bag, without creating a version.

#### Scenario: Notes changed on Visualizer
- **WHEN** a pass pulls new notes for a synced bag version whose shots are only partly uploaded
- **THEN** that version takes the notes in place and no version is created
