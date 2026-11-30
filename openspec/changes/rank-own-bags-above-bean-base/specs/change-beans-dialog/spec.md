## REMOVED Requirements

### Requirement: Quality-ranked search results
**Reason**: Ranked Bean Base-only results above the user's own past coffees, so a coffee the user named themselves sank below every database match (#1993).
**Migration**: Replaced by "Search results ranked by quality, the user's own coffees first", which keeps every other scenario.

## ADDED Requirements

### Requirement: Search results ranked by quality, the user's own coffees first
Results SHALL be ranked by data quality and recency in six tiers: 0, bags in inventory (`inInventory = true`), labelled "In inventory"; 1, in both shot history and Bean Base canonical (matched on `beanBaseId` or case-insensitive roaster and name), with both labels; 2, shot history with a `beanBaseId` not in current results; 3, shot history with no canonical link; 4, Bean Base canonical only; 5, manual entry. A coffee the user has brewed SHALL rank above one they have not.

#### Scenario: Switching to a bag already in inventory (non-inventory contexts)
- **WHEN** the dialog is opened from brew settings, the idle page, post-shot review, or a historical shot, and the user picks a Tier 0 inventory bag
- **THEN** that existing bag SHALL be selected per the context's semantics immediately, with no details form and no new bag created

#### Scenario: Another bag of the same coffee (Add New Bag)
- **WHEN** the dialog is opened from the Beans window's Add New Bag action and the user picks a Tier 0 inventory bag
- **THEN** the creation form SHALL open pre-filled from that bag (identity, canonical link, dose, notes) with the roast date blank and identity editable
- **AND** confirming SHALL create a SEPARATE new bag — two bags of the same coffee, each with its own roast date / freeze state, is supported

#### Scenario: Inventory bag absorbs its own history/canonical match
- **WHEN** a search query matches both an inventory bag and that same coffee's history or canonical entry
- **THEN** exactly one Tier 0 result SHALL be shown for it

#### Scenario: Same coffee in both sources
- **WHEN** a coffee matches both a history entry and a Bean Base entry on `beanBaseId` or roaster+name
- **THEN** exactly ONE merged result SHALL appear at Tier 1 with labels for both sources

#### Scenario: Manual entry position
- **WHEN** a query is typed
- **THEN** manual entry SHALL be the last result
- **AND** while the query is empty it SHALL head the list

#### Scenario: The user's own coffee ranks above Bean Base-only results
- **WHEN** search returns a shot-history entry with no canonical link (a coffee the user named themselves) and a Bean Base entry that is in no history
- **THEN** the history entry SHALL rank above the Bean Base entry

#### Scenario: Two near-identical entries separated by link state
- **WHEN** two Bean Base entries for the same coffee are in the same tier, one with a live product
  URL and one whose URL is dead with an archive snapshot
- **THEN** the live-link entry SHALL be ordered above the archived-link entry

#### Scenario: Dead link with no snapshot ranks last within its tier
- **WHEN** an entry's URL is dead and the Internet Archive has no snapshot of it
- **THEN** it SHALL be ordered below every live- and archived-link entry in the same tier

#### Scenario: Results are not delayed by probing
- **WHEN** a search returns results whose link states are not yet known
- **THEN** the results SHALL be displayed immediately in tier-and-recency order
- **AND** SHALL re-order as each link state resolves
