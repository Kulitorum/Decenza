## ADDED Requirements

### Requirement: A recipe that stays active keeps its temperature
When a bag switch, or a reload or edit of the recipe's own profile, leaves the recipe active, the brew temperature SHALL be the profile's temperature plus the recipe's `tempOffsetC`, as at activation. A temperature the user saves into the profile on its own SHALL be brewed as saved until the next such event. A recipe that names no profile SHALL NOT change the loaded profile's temperature.

#### Scenario: The active recipe moves to the next bag
- **WHEN** a recipe with offset +3 is active on an 84° profile and its bag is finished with another open bag of the same bean
- **THEN** the recipe stays active on the next bag and the brew temperature is 87

#### Scenario: Reloading the recipe's own profile
- **WHEN** that recipe is active and the user loads its profile again
- **THEN** the brew temperature is 87

#### Scenario: Saving an edit to the recipe's own profile
- **WHEN** that recipe is active and the user changes a preinfusion time in the profile editor and saves it under the same title
- **THEN** the brew temperature is 87 and the recipe's saved yield is still the target

#### Scenario: Replaying a shot pulled at the profile's temperature
- **WHEN** a shot with no temperature override is loaded while such a recipe stays active
- **THEN** no temperature override is armed

### Requirement: A changed brew temperature reaches the machine
When a bag switch, a recipe activation, a recipe edit, or a reload or edit of the profile changes the brew temperature, the profile SHALL be uploaded again.

#### Scenario: Activating a recipe after a cleaning run
- **WHEN** a temperature override of 87 is standing on an 84° profile, the user runs a cleaning profile and then activates a recipe on that 84° profile with no offset and no yield
- **THEN** the brew temperature is 84 and the machine receives it

#### Scenario: Switching beans with no recipe
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects another bag
- **THEN** the brew temperature is 84 and the machine receives it
