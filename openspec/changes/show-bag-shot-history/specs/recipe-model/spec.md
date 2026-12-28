## ADDED Requirements

### Requirement: Old invalid water does not block other changes
A recipe whose stored hot-water block is already invalid SHALL still accept a change that leaves its water and profile alone. Water sent with a change SHALL be checked.

#### Scenario: Grind on a recipe from before vessels were required
- **WHEN** a recipe with added water and no vessel is active and the user changes the grind
- **THEN** the recipe stores the new grind

### Requirement: A steam or water value a recipe lacks comes from the live settings
When activation recreates a pitcher, or applies hot water, and the recipe has no usable value for its time, flow or temperature, the current setting SHALL be used, never 0.

#### Scenario: A recipe that only names its pitcher
- **WHEN** a recipe naming a pitcher that does not exist, with no other steam values, is activated
- **THEN** the pitcher is created with the current steam time, flow and temperature
