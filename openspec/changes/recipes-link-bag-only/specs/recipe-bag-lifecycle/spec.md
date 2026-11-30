# Spec Delta

## MODIFIED Requirements

### Requirement: Wake-on-restock relinks stale recipes to the new bag
When a new bag is added — or an existing bag returns to inventory — the system SHALL automatically relink stale recipes (recipes whose linked bag is no longer in inventory) whose linked bag has that bag's bean identity, applying the same dup-guard. When multiple stale twins (same profile and drink type) match, they SHALL wake one at a time in most-recently-used order — the first relinks, the rest stay stale. The relink SHALL be silent and announced with a toast.

#### Scenario: Restock wakes a sleeping recipe
- **WHEN** the user adds a new bag of a bean whose only recipe is stale
- **THEN** the recipe relinks to the new bag and a toast reports it

#### Scenario: Stale twins wake one at a time
- **WHEN** two stale recipes with the same profile and drink type match a newly added bag
- **THEN** only the most recently used one relinks; the other remains stale

#### Scenario: A renamed finished bag still wakes its recipes
- **WHEN** a finished bag is renamed and the user then adds a new bag with the new name
- **THEN** the recipes linked to the finished bag relink to the new bag

#### Scenario: Either identity matches
- **WHEN** a stale recipe's bag and a restocked bag share a Bean Base id, or share roaster and coffee ignoring case
- **THEN** the recipe is a candidate for the restocked bag

## ADDED Requirements

### Requirement: Deleting a bag unlinks its recipes
Deleting a bag SHALL clear the bag link on every recipe linked to it in the same write, leaving those recipes bean-less. Bag deletion rules are otherwise unchanged.

#### Scenario: Recipe on a deleted bag becomes bean-less
- **WHEN** the user deletes a bag that has no shots and one linked recipe
- **THEN** the recipe has no bag, shows no bean and no bag-finished state, and activates as a bean-less recipe
