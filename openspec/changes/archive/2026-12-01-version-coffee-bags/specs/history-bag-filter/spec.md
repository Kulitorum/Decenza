# Spec Delta

## MODIFIED Requirements

### Requirement: A `bag:` search keyword scopes a search to bags
The Shot History search field SHALL accept a `bag:` keyword that restricts results to shots whose bag matches the term. It SHALL take a single unquoted token, or a quoted phrase such as `bag:"blue bottle"` whose unterminated quote runs to the end of the string. The match SHALL be a case-insensitive substring of the coffee name, roaster name or roast date the shot recorded (its own bean values row, `bean-values`). The keyword SHALL be strippable from the free text exactly as `recipe:` is.

#### Scenario: Keyword narrows by coffee name

- **WHEN** a user searches `bag:ethiopia`
- **THEN** only shots whose recorded coffee name, roaster name or roast date contains "ethiopia" are listed

#### Scenario: Quoted multi-word term

- **WHEN** a user searches `bag:"blue bottle"`
- **THEN** the whole quoted phrase is the search term, not just the first word

#### Scenario: Roast date is matchable

- **WHEN** a user searches `bag:2026-07`
- **THEN** shots from bags whose roast date contains "2026-07" are listed

#### Scenario: Bare keyword falls through to free text

- **WHEN** a user searches `bag: ethiopia` with a space after the colon
- **THEN** the search behaves as a free-text search for "ethiopia" and returns results, rather than matching nothing

#### Scenario: Explicitly empty term matches nothing

- **WHEN** a user searches `bag:""`
- **THEN** no shots are listed

#### Scenario: Keyword term does not leak into free text

- **WHEN** a user searches `bag:ethiopia channeling:yes`
- **THEN** the bag term is consumed by the keyword and the remaining free text is empty, so results are the channeling-flagged shots from matching bags

#### Scenario: Keyword matches what each shot recorded
- **WHEN** a bag was renamed from "Peru Honey" to "Peru Honey V2" and a user searches `bag:"peru honey v2"`
- **THEN** only the shots pulled after the rename are listed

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

- **WHEN** the history contains shots that recorded no bean, and so belong to no bag, and a bag filter is active
- **THEN** those shots are absent rather than matching every bag

#### Scenario: Filter banner names the bag

- **WHEN** a bag filter is active
- **THEN** the filter banner shows the bag's label — its coffee name, or its roaster name when the coffee name is empty — with the Clear control that removes the filter

## REMOVED Requirements

### Requirement: Bag filtering adds no schema change
**Reason**: A shot's bag now comes from its bean values row (`bean-values`); `shots.bag_id` is replaced by the upgrade that introduces those rows.
**Migration**: The bag filter matches shots through their bean values row; no separate migration is needed for the filter.
