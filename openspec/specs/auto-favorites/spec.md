# auto-favorites Specification

## Purpose

Help people repeat the best available shot from a group while showing exactly which setup will load.

## Requirements

### Requirement: Choose the best shot within each favorite group

Each Auto-Favorites group SHALL use the shared Genius Grind and Best Prior Shot selection rule on its own members. The app and browser SHALL show **Load best** for a qualifying shot, even when it is also the newest. When no shot qualifies they SHALL select the newest group member and show **Load latest**.

#### Scenario: User ratings lead
- **WHEN** a group contains shots rated 90, 80 and a newer unrated shot
- **THEN** Load best selects the 90 even if it has a warning badge
- **AND** equally high ratings favor the newer shot

#### Scenario: No rating reaches 75
- **WHEN** no rating reaches 75 and the group contains eligible shots
- **THEN** Load best selects the least criticised eligible shot, newest on a tie
- **AND** a rating from 1 through 49 excludes a shot from qualifying

#### Scenario: No qualifying shot
- **WHEN** a visible group has only shots rated below 50 and above zero
- **THEN** Load latest loads the newest member without describing it as best

#### Scenario: Group boundaries
- **WHEN** a higher-rated shot belongs to another group under the chosen grouping
- **THEN** it cannot win this group even if it shares a recipe or profile with a member

### Requirement: Preview and load one consistent setup

The card’s individual shot values, Info graph and Load action SHALL refer to the same selected shot. Load SHALL use History’s profile and settings restoration in one tap. Group membership, counts, average rating, recency ordering, filters, Show and group recipe attribution SHALL retain their existing meaning.

#### Scenario: An older shot wins
- **WHEN** the best shot used 18.2 g and the latest used 18.1 g in the same weight bucket
- **THEN** the card shows 18.2 g and Info shows the older shot’s graph
- **AND** Load best restores that shot’s setup while Show includes both shots
- **AND** the latest shot still determines group recency

#### Scenario: Selected shot disappears
- **WHEN** the displayed shot is deleted before Load completes
- **THEN** the app reports that the load failed and leaves the active setup unchanged
- **AND** it does not silently load another shot
