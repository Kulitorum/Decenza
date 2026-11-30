# Spec Delta

## MODIFIED Requirements

### Requirement: One removal action per card, following the bag's life
Each bag card SHALL show exactly ONE removal action, chosen by whether shots reference the bag or any earlier version of it (`shotCount` from the inventory query, counted across the chain): a delete (trash) action while no shot references it (a mistaken creation — removes the row entirely), and "Bag finished" once shots exist (leaves inventory, history kept). Storage SHALL still refuse deleting a referenced bag as a stale-count safety net.

#### Scenario: Deleting a mistakenly created bag
- **WHEN** a bag and every earlier version of it have zero linked shots
- **THEN** the card SHALL show the delete action (and not "Bag finished")
- **AND** activating it SHALL remove the bag row from the database entirely

#### Scenario: First shot converts the action
- **WHEN** the first shot is saved against a bag
- **THEN** the card SHALL show "Bag finished" instead of delete (inventory refreshes via bagsChanged)

### Requirement: "Bag finished" removes bag from inventory
The system SHALL provide a "Bag finished" action on each bag card. Activating it SHALL set `inInventory = false`, removing the bag from the inventory view. Historical shots referencing the bag SHALL be unaffected.

#### Scenario: Bag finished
- **WHEN** the user activates "Bag finished" on a bag
- **THEN** the bag SHALL disappear from the inventory view immediately
- **AND** shots that were made with that bag SHALL keep showing the bean they were made with

#### Scenario: Active bag marked empty
- **WHEN** the user finishes the currently active bag
- **THEN** the active bag SHALL move to that bag's successor as `coffee-bag-model` describes, and SHALL be cleared when there is none
- **AND** when it is cleared, the bean summary in shot contexts SHALL show "No beans selected"

### Requirement: Bags are editable in place
Each bag SHALL be editable from its card via an Edit action, opening the Bag Details form in edit mode. All bag fields are editable (roaster, coffee name, roast date, roast level, notes, startWeightG, freeze dates, canonical link). Saving SHALL follow `bag-versioning`: the card keeps its place and shows the edited values whether the edit changed the bag in place or created a version, and `activeBagId` follows the card.

#### Scenario: Fixing a typo on a bag
- **WHEN** the user edits a bag's coffee name and saves
- **THEN** the card shows the new name
- **AND** shots already pulled from the bag keep showing the name they were pulled with

#### Scenario: Adding a roast date later
- **WHEN** the user edits a bag that was created without a roast date and enters one
- **THEN** the bag SHALL store it and roast-age displays SHALL appear from then on
