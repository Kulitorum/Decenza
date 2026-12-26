# Spec Delta

## MODIFIED Requirements

### Requirement: Personal bags and coffee names synchronize
With automatic update enabled and Coffee Management available, the application SHALL discover personal bags that become active on Visualizer by remote ID, even without local shots. A nonempty coffee name changed remotely SHALL follow the same seen-value conflict rules as other bag fields. Changing the name on an existing bag SHALL preserve recorded shot snapshots and recipe names.

#### Scenario: Active bag without shots
- **GIVEN** an account whose first bag sync has completed
- **WHEN** a new active bag on Visualizer appears in successive inventory passes
- **THEN** it appears once in Beans without selecting it or changing a recipe

#### Scenario: Remote rename
- **WHEN** a linked bag is renamed remotely and the name is unchanged locally since last sync
- **THEN** the current bag takes the new name while a previous shot keeps its original name

## ADDED Requirements

### Requirement: Bags already on Visualizer are not discovered
Discovery SHALL NOT import a bag that was active on Visualizer at the account's first bag sync, or that a completed bag sync has already seen. It SHALL still link such a bag to an unlinked local bag of the same roast. A shot assigned to such a bag SHALL still import it.

#### Scenario: First sync of an account with old bags
- **GIVEN** an account with active bags on Visualizer that no local bag matches
- **WHEN** its first bag sync completes
- **THEN** none of them appears in Beans

#### Scenario: Interrupted first sync
- **WHEN** the first bag sync of an account ends on a failure
- **THEN** the next one still imports none of the bags that were already there

#### Scenario: Imported bag deleted here
- **WHEN** the user deletes an imported bag that is still active on Visualizer and the next bag sync runs
- **THEN** the bag does not come back

### Requirement: Unused bags from the first import are removed once
On upgrade the application SHALL remove, once, the bags left unused from the first import: those linked to Visualizer and in inventory that were never used, edited or given a shot or recipe, and that arrived within three days of the earliest of them. It SHALL remove none when there are fewer than ten. It SHALL NOT change any on Visualizer.

#### Scenario: Untouched import
- **GIVEN** ten bags imported together, in inventory, with no shots, recipe, use or edit
- **WHEN** the upgraded application starts
- **THEN** they are gone from Beans and unchanged on Visualizer

#### Scenario: Bag added later
- **GIVEN** a first import whose bags have all been used, and an unused bag imported weeks later
- **WHEN** the upgraded application starts
- **THEN** the later bag is unchanged

#### Scenario: Bag in use
- **GIVEN** an imported bag that has a shot, a recipe, a selection or an edit
- **WHEN** the upgraded application starts
- **THEN** the bag is unchanged
