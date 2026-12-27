## ADDED Requirements

### Requirement: Earlier Shot Behind The Live Graph

While the Earlier Shot option is not off, the live graph SHALL draw the measured pressure, flow and weight of the chosen earlier shot behind the current shot's curves.

#### Scenario: How it looks

- **WHEN** an earlier shot is drawn
- **THEN** its curves SHALL have the live curves' colors, wider and fainter, and SHALL NOT change while the shot runs

#### Scenario: Changed during a shot

- **WHEN** the option is changed while a shot is running
- **THEN** the curves drawn so far SHALL go, and the newly chosen shot SHALL appear without waiting for the next one

#### Scenario: The time axis covers both shots

- **WHEN** an earlier shot is drawn
- **THEN** the time axis SHALL reach at least to its end
- **AND** it SHALL keep growing if the current shot runs longer

#### Scenario: A curve hidden in the legend

- **WHEN** pressure, flow or weight is hidden in the legend
- **THEN** the earlier shot's curve of the same kind SHALL be hidden too

#### Scenario: The history read never holds up the shot

- **WHEN** a shot starts with the option on
- **THEN** the earlier shot SHALL be read off the main thread
- **AND** a missing or failed read SHALL leave the live graph working without it

### Requirement: Which Earlier Shot The Live Graph Uses

The earlier shot SHALL be one saved before this shot started, on the same profile. It SHALL come from the active recipe, or from the same roaster and coffee when the recipe gives none. Previous Shot SHALL be the latest of these, and Best Prior Shot the one Genius Grind's starting-shot rule picks from them.

#### Scenario: A shot starts on a recipe used before

- **WHEN** a shot starts and the active recipe has earlier shots on this profile
- **THEN** the earlier shot SHALL come from that recipe, even if a later or better one with the same beans does not

#### Scenario: No recipe, or a recipe with nothing to offer

- **WHEN** a shot starts and the active recipe gives no shot
- **THEN** the earlier shot SHALL come from shots on the same profile and beans, whatever their recipe or bag

#### Scenario: The best of several

- **WHEN** some of the shots are rated 75 or higher
- **THEN** the best prior shot SHALL be the highest rated, the newest on a tie
- **AND** otherwise it SHALL be the least criticised one that hit its target and is not rated below 50, the newest on a tie

#### Scenario: Nothing good enough

- **WHEN** no earlier shot matches, or none is good enough to be the best
- **THEN** the live graph SHALL look as it does with the option off
