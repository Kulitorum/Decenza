## ADDED Requirements

### Requirement: A recipe that stays active keeps its temperature
When a bag switch or a reload of the recipe's own profile leaves the recipe active, the brew temperature SHALL be the profile's temperature plus the recipe's `tempOffsetC`, as at activation. When a bag switch, that reload or a recipe edit changes the brew temperature, the profile SHALL be uploaded again.

#### Scenario: The active recipe moves to the next bag
- **WHEN** a recipe with offset +3 is active on an 84° profile and its bag is finished with another open bag of the same bean
- **THEN** the recipe stays active on the next bag and the brew temperature is 87

#### Scenario: Reloading the recipe's own profile
- **WHEN** that recipe is active and the user loads its profile again
- **THEN** the brew temperature is 87

#### Scenario: Switching beans with no recipe
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects another bag
- **THEN** the brew temperature is 84 and the machine receives it

#### Scenario: Replaying a shot pulled at the profile's temperature
- **WHEN** a shot with no temperature override is loaded while such a recipe stays active
- **THEN** no temperature override is armed
