# Spec Delta

## MODIFIED Requirements

### Requirement: Shot History can be filtered to an exact coffee bag

Shot History SHALL support filtering to a single coffee bag by the bag's id, matching
shots that link that bag or any of its versions (`bag-versioning`). The filter SHALL be reachable through the same `initialFilter`
channel the recipe tap-through and the Auto-Favorites "Show" button use, so the filter
banner and its Clear control apply unchanged.

A bag filter SHALL be narrower than a bean filter: shots from a different bag of the same
coffee SHALL be excluded.

#### Scenario: Only that bag's shots are listed

- **WHEN** Shot History is filtered to a bag id
- **THEN** only shots linking that bag or one of its versions are listed

#### Scenario: Shots from before a rename stay in the bag's history

- **WHEN** a bag with shots was renamed, creating a version, and Shot History is filtered to the bag
- **THEN** shots from before and after the rename are both listed

#### Scenario: Same coffee, different bag, excluded

- **WHEN** two bags share a roaster and coffee name and Shot History is filtered to one of them
- **THEN** shots recorded against the other bag are absent from the results

#### Scenario: Pre-bag shots are excluded

- **WHEN** the history contains shots recorded before bags existed, carrying no bag id, and a bag filter is active
- **THEN** those shots are absent rather than matching every bag

#### Scenario: Filter banner names the bag

- **WHEN** a bag filter is active
- **THEN** the filter banner shows the bag's label — its coffee name, or its roaster name when the coffee name is empty — with the Clear control that removes the filter

