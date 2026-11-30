# Spec Delta

## MODIFIED Requirements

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
