## ADDED Requirements

### Requirement: Offer to finish an open bag of the same coffee

After saving a genuinely new, non-frozen coffee bag in Change Beans for inventory or brewing, the app SHALL offer to finish one other in-inventory bag only if it has an opened date, is not frozen and matches the same coffee under the recipe bag rule. A name match SHALL require a coffee name. Only an explicit choice SHALL finish the identified bag using ordinary bag-finished behavior.

#### Scenario: Rotating coffees
- **WHEN** two open bags match the new bag and a third holds another coffee
- **THEN** the user can finish either match by date or keep all bags
- **AND** dismissal keeps all bags

#### Scenario: Replacing a bag with an active recipe
- **WHEN** finishing the old bag moves its active recipe to the new bag
- **THEN** the app SHALL update the active recipe link before activating the new bag

#### Scenario: No eligible replacement
- **WHEN** a roast is reused, a bag is edited, or the only matches are unopened, finished or frozen
- **THEN** the app skips the offer

### Requirement: Bag cards open exact History

Every inventory and finished bag card SHALL open History filtered to its physical bag without activating it.

#### Scenario: Two roast dates
- **WHEN** the user taps History on the finished bag
- **THEN** shots of the current bag with the same name are excluded
