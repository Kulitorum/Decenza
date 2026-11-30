# Spec Delta

## MODIFIED Requirements

### Requirement: Shot History can be filtered to an exact coffee bag

Shot History SHALL support filtering to a single coffee bag by the bag's id, matching
shots whose bean values belong to that bag (`bean-values`). The filter SHALL be reachable through the same `initialFilter`
channel the recipe tap-through and the Auto-Favorites "Show" button use, so the filter
banner and its Clear control apply unchanged.

A bag filter SHALL be narrower than a bean filter: shots from a different bag of the same
coffee SHALL be excluded.

#### Scenario: Only that bag's shots are listed

- **WHEN** Shot History is filtered to a bag id
- **THEN** only shots whose bean values row belongs to that bag (`bean_values.bag_id` through the shot's `bean_values_id`) are listed

#### Scenario: Same coffee, different bag, excluded

- **WHEN** two bags share a roaster and coffee name and Shot History is filtered to one of them
- **THEN** shots recorded against the other bag are absent from the results

#### Scenario: Pre-bag shots are excluded

- **WHEN** the history contains shots recorded before bags existed, carrying no bag id, and a bag filter is active
- **THEN** those shots are absent rather than matching every bag

#### Scenario: Filter banner names the bag

- **WHEN** a bag filter is active
- **THEN** the filter banner shows the bag's label — its coffee name, or its roaster name when the coffee name is empty — with the Clear control that removes the filter

## REMOVED Requirements

### Requirement: Bag filtering adds no schema change
**Reason**: A shot's bag now comes from its bean values row (`bean-values`); `shots.bag_id` is replaced by the upgrade that introduces those rows.
**Migration**: The bag filter matches shots through their bean values row; no separate migration is needed for the filter.
