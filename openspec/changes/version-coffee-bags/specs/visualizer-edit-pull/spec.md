# Spec Delta

## MODIFIED Requirements

### Requirement: Other coffee bag state on Visualizer is pulled into Decenza

Each Visualizer bag named by a bag's current bean values row SHALL be read in the same pass (`GET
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
bag list. When it differs from the known value, an archive SHALL mark finished the local
bag whose current row names that Visualizer bag, a restore SHALL return it to inventory, and the new value SHALL be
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

### Requirement: A pulled change is a bag edit
A change pulled from a Visualizer bag SHALL apply to the bag whose current bean values row names that Visualizer bag, as a bag edit under `bean-values`: a shot-visible change creates a new current row that keeps the Visualizer bag id, and saved shots keep the values they recorded. Visualizer may already have rewritten its own copies of those shots; that difference is accepted.

#### Scenario: Roast date changed on Visualizer for a bag with shots
- **WHEN** a pass pulls a new roast date for the Visualizer bag of a bag's current row, and that row has shots
- **THEN** the bag gets a new current row with the new roast date and the same Visualizer bag id, and earlier shots in Decenza keep the old date
