# Spec Delta

## MODIFIED Requirements

### Requirement: Roll-on-finish relinks recipes to the successor bag
When a bag is marked finished and a newer open bag of the same bean exists (`sameBean`, below), the system SHALL relink the finished bag's recipes to the open bag `sameBean` prefers (the newest with the same Bean Base id, else the newest matching by name), except any whose relink would duplicate a recipe on the target (same profile and drink type). Skipped recipes SHALL stay on the finished bag. The relink SHALL be silent and announced by a toast giving the count.

#### Scenario: Single successor bag
- **WHEN** a bag with two linked recipes is marked finished and one newer open bag of the same bean exists
- **THEN** both recipes relink to the newer bag and a toast reports the move

#### Scenario: Dup-guard protects a comparison pair
- **WHEN** two recipes with the same profile and drink type link two different bags of the same bean, and one bag is finished
- **THEN** the finished bag's recipe is NOT relinked (it would duplicate the survivor) and shows the bag-finished state

#### Scenario: Different drinks are not duplicates
- **WHEN** a finished bag's latte recipe would roll onto a bag that already has an espresso recipe with the same profile
- **THEN** the latte relinks — same profile with a different drink type is not a duplicate

#### Scenario: No successor
- **WHEN** a bag is finished and no other open bag of that bean exists
- **THEN** its recipes keep the finished bag link and show the bag-finished state

### Requirement: Wake-on-restock relinks stale recipes to the new bag
When a new bag is added — or an existing bag returns to inventory — the system SHALL automatically relink stale recipes (recipes whose linked bag is no longer in inventory) whose linked bag holds the same bean (`sameBean`), applying the same dup-guard. When multiple stale twins (same profile and drink type) match, they SHALL wake one at a time in most-recently-used order — the first relinks, the rest stay stale. The relink SHALL be silent and announced with a toast.

#### Scenario: Restock wakes a sleeping recipe
- **WHEN** the user adds a new bag of a bean whose only recipe is stale
- **THEN** the recipe relinks to the new bag and a toast reports it

#### Scenario: Stale twins wake one at a time
- **WHEN** two stale recipes with the same profile and drink type match a newly added bag
- **THEN** only the most recently used one relinks; the other remains stale

#### Scenario: A renamed finished bag still wakes its recipes
- **WHEN** a finished bag is renamed and the user then adds a new bag with the new name
- **THEN** the recipes linked to the finished bag relink to the new bag

#### Scenario: Either identity matches, same kind only
- **WHEN** a stale recipe's bag and a restocked bag are the same kind and share a Bean Base id, or, when either lacks one, share roaster and coffee ignoring case
- **THEN** the recipe is a candidate for the restocked bag; a bag of the other kind never is

#### Scenario: Different Bean Base ids with the same names
- **WHEN** a stale recipe's bag and a restocked bag carry different Bean Base ids but the same roaster and coffee names
- **THEN** they are not the same bean and the recipe is not relinked

## ADDED Requirements

### Requirement: One same-bean rule
Two bags SHALL hold the same bean (`sameBean`) when they are the same kind and have the same Bean Base id when both have one, else the same roaster and coffee ignoring case, at least one of them non-blank. Where several bags qualify, one with the same Bean Base id SHALL be preferred over one matching by names. Roll-on-finish, wake-on-restock and the active bag's successor SHALL all use this rule.

#### Scenario: Blank names never match
- **WHEN** two bags have no Bean Base id and blank roaster and coffee
- **THEN** they do not hold the same bean

### Requirement: Deleting a bag unlinks its recipes
Deleting a bag SHALL clear the bag link on every recipe linked to it in the same write, leaving those recipes bean-less, and recipe views SHALL refresh. Bag deletion rules are otherwise unchanged.

#### Scenario: Recipe on a deleted bag becomes bean-less
- **WHEN** the user deletes a bag that has no shots and one linked recipe
- **THEN** the recipe has no bag, shows no bean and no bag-finished state, and activates as a bean-less recipe
