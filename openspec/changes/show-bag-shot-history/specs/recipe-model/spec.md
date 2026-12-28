## ADDED Requirements

### Requirement: Old invalid water does not block other changes
A recipe whose stored hot-water block is already invalid SHALL still accept a change that leaves its water and profile alone. Water sent with a change SHALL be checked.

#### Scenario: Grind on a recipe from before vessels were required
- **WHEN** a recipe with added water and no vessel is active and the user changes the grind
- **THEN** the recipe stores the new grind

### Requirement: A steam or water value a recipe lacks comes from its vessel or the live settings
When activation recreates a pitcher, or applies hot water, and the recipe has no usable value for its time, flow or temperature, the current setting SHALL be used, never 0. Hot water SHALL first take a missing flow or temperature from the vessel the recipe names, and the recipe editor SHALL show and save the same values.

#### Scenario: A recipe that only names its pitcher
- **WHEN** a recipe naming a pitcher that does not exist, with no other steam values, is activated
- **THEN** the pitcher is created with the current steam time, flow and temperature

#### Scenario: A recipe that gives only a vessel and an amount
- **WHEN** a recipe naming an existing vessel and its own water amount, with no flow or temperature, is activated
- **THEN** the water uses the recipe's amount with the vessel's flow and temperature
