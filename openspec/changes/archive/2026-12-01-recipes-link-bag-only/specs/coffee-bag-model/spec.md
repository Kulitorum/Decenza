# Spec Delta

## MODIFIED Requirements

### Requirement: The active bag moves when it is finished
When the active bag is finished, the active selection SHALL move to the newest other in-inventory bag of the same coffee (`sameBean`, as `recipe-bag-lifecycle` defines it, including the same kind; a bag with the same Bean Base id preferred over one matching by names; the same lookup recipes roll to), and SHALL be cleared when there is none, so later shots are never recorded against a finished bag.

#### Scenario: Finishing a bag with a restock waiting
- **GIVEN** the active bag and a newer in-inventory bag of the same coffee
- **WHEN** the active bag is marked finished
- **THEN** the newer bag SHALL become active and recipes using the finished bag SHALL point at it

#### Scenario: Finishing the last bag of a coffee
- **WHEN** the active bag is finished and no other bag of that coffee is in inventory
- **THEN** no bag SHALL be active
