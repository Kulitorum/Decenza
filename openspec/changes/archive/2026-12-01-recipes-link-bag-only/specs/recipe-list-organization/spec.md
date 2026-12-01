# Spec Delta

## MODIFIED Requirements

### Requirement: Recipe search
The recipes page SHALL provide a search field filtering recipe cards by name, coffee (the linked bag's roaster or coffee name), profile title and drink-type label. A recipe SHALL match only when every whitespace token is a case-insensitive substring of the combined searchable text; tokens MAY match different fields. `-`, `/` and `.` SHALL be ignored on both sides. A clear control SHALL restore the full list. This SHALL apply to active and archived grids.

#### Scenario: Filtering by recipe name
- **WHEN** the user types text that appears in a recipe's name
- **THEN** that recipe's card remains visible and cards not matching the text (by name, coffee/bean, or profile) are hidden

#### Scenario: Filtering by coffee or profile
- **WHEN** the user types text matching the roaster name or coffee name of a recipe's linked bag, or its profile title
- **THEN** that recipe's card remains visible even if the text does not appear in its name

#### Scenario: Search follows a bag rename
- **WHEN** a bag is renamed and the user searches the recipes page for the new name
- **THEN** the recipes linked to that bag match, and a search for the old name matches them only through text still in another field, such as a recipe name that contains it

#### Scenario: Filtering by drink type
- **WHEN** the user types a drink-type word (for example `latte` or `tea`)
- **THEN** recipes of that drink type remain visible and recipes of other drink types are hidden

#### Scenario: Multi-token query spanning coffee and profile
- **WHEN** the user types a query with two tokens where one token matches the recipe's coffee/bean identity and the other matches its profile title (for example `Yirg Df` against a Yirgacheffe recipe on a `D-Flow / Q` profile)
- **THEN** that recipe's card remains visible, because every token is found across the recipe's combined searchable text

#### Scenario: Abbreviation across a punctuation boundary
- **WHEN** the user types a token that only matches once punctuation is removed (for example `df` against a `D-Flow / Q` profile title, where `D-Flow` collapses to `dflow`)
- **THEN** that recipe's card remains visible, because `-`, `/`, and `.` are removed from both the query and the searchable text before matching

#### Scenario: All tokens required
- **WHEN** the user types a multi-token query where at least one token matches no field of a recipe
- **THEN** that recipe's card is hidden, because every token must be found for the recipe to match

#### Scenario: Case-insensitive matching
- **WHEN** the user types text in any letter case
- **THEN** matching ignores case differences between the query and the recipe fields

#### Scenario: Clearing the search
- **WHEN** the user activates the clear control
- **THEN** the search text is emptied and every recipe card (subject to the active/archived section) is shown again

#### Scenario: No matches
- **WHEN** the search text matches no recipe card, active or archived
- **THEN** the page shows a "no matches" empty state instead of an empty grid

#### Scenario: Matches only among archived recipes
- **WHEN** the search text matches only archived recipes
- **THEN** the page does not say nothing matches, and "Show archived (N)" counts the matches

#### Scenario: Search updates during IME composition
- **WHEN** the user types into the search field while the input method still holds an uncommitted word
- **THEN** the list SHALL filter on every edit, including the in-progress word
