## ADDED Requirements

### Requirement: A recipe that stays active keeps its temperature and yield
When a bag switch, or a reload or edit of the recipe's own profile, leaves the recipe active, the brew temperature SHALL be the profile's temperature plus the recipe's `tempOffsetC`, as at activation, and the target SHALL be the recipe's saved yield when it has one. A temperature the user saves into the profile on its own SHALL be brewed as saved until the next such event.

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

### Requirement: A recipe with no profile leaves the loaded one alone
A recipe that names no profile SHALL NOT change the loaded profile's temperature or yield, and Brew Settings SHALL NOT offer to save either to it.

#### Scenario: A hot water recipe that once had a profile
- **WHEN** a recipe with a saved yield and offset is changed to hot water only and is active
- **THEN** the loaded profile keeps its own temperature, and its target is the active bag's saved yield or else its own

### Requirement: A running shot keeps its stop targets through a profile edit
While a shot runs, loading, editing or saving a profile SHALL NOT change the weight or volume that shot stops at, including a weight the user raised during the shot. The new targets SHALL apply once the shot ends.

#### Scenario: Editing the profile during a pour
- **WHEN** a shot is running to 36 g and an MCP client sets the profile's target weight to 20 g
- **THEN** the shot still stops at 36 g and the next one stops at 20 g

### Requirement: A changed brew temperature reaches the machine
When a bag switch, a recipe activation, a recipe edit, or a reload or edit of the profile changes the brew temperature, the profile SHALL be uploaded again.

#### Scenario: Activating a recipe after a cleaning run
- **WHEN** a temperature override of 87 is standing on an 84° profile, the user runs a cleaning profile and then activates a recipe on that 84° profile with no offset and no yield
- **THEN** the brew temperature is 84 and the machine receives it

#### Scenario: Switching beans with no recipe
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects another bag
- **THEN** the brew temperature is 84 and the machine receives it
