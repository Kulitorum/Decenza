## ADDED Requirements

### Requirement: A recipe that stays active keeps its temperature and yield
When a bag switch, or a reload or edit of the recipe's own profile, leaves the recipe active, the brew temperature SHALL be the profile's temperature plus the recipe's `tempOffsetC`, as at activation, and the target SHALL be the recipe's saved yield when it has one. A temperature the user saves into the profile on its own SHALL be brewed as saved until the next such event.

#### Scenario: The active recipe moves to the next bag
- **WHEN** a recipe with offset +3 is active on an 84° profile and its bag is finished with another open bag of the same bean
- **THEN** the recipe stays active on the next bag and the brew temperature is 87

#### Scenario: The bag is cleared under a recipe with no bean
- **WHEN** a recipe that names no bean and saves a 42 g yield is active, and the active bag is finished with no other bag to move to
- **THEN** the target stays 42 g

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

### Requirement: Saving to a recipe is not a conflict with itself
When Brew Settings saves a yield or temperature, the host SHALL refuse it if the brew settings changed since the dialog read them, SHALL otherwise save it to the active recipe, bag or profile, and SHALL reply with the resulting settings. The dialog SHALL continue from that reply, keeping the values the user has dialed, and SHALL NOT report its own save, or a dose captured while it is open, as a change made elsewhere.

#### Scenario: Saving a temperature to a recipe that uses its bag's yield
- **WHEN** the active recipe saves no yield, its bag saves 40 g, and the user saves a new temperature to the recipe
- **THEN** Brew Settings shows no conflict and its OK button still works

#### Scenario: The recipe changed on another device
- **WHEN** Brew Settings is open, the active recipe's yield is changed elsewhere, and the user then saves a temperature to the recipe
- **THEN** nothing is saved, the dialog says brew settings changed elsewhere, and the dialed values stay

### Requirement: The brew plan highlights what departs from the baseline
The brew temperature and yield shown outside Brew Settings SHALL be the values the next shot uses, and SHALL be highlighted exactly when they differ from the active recipe's, else the bag's, else the profile's.

#### Scenario: Dialing a recipe back to its profile's temperature
- **WHEN** a recipe with offset +3 is active on an 84° profile and the user sets the brew temperature to 84
- **THEN** the home screen shows 84, highlighted

### Requirement: A cleaning run leaves the brew setup alone
Loading a cleaning, descaling or calibration profile and then the profile from before it SHALL leave the temperature and yield as they were, including when they equal the profile's own.

#### Scenario: Cleaning after dialing back to the profile's temperature
- **WHEN** a recipe with offset +3 is active, the user has set the brew temperature to its profile's 84, runs a cleaning profile and loads that profile again
- **THEN** the brew temperature is 84

### Requirement: A profile that cannot be loaded stops what asked for it
When a recipe activation or a shot replay names a profile that is missing or unreadable, or MQTT names one that does not exist, the current profile and brew setup SHALL stay as they are, and the activation or replay SHALL report failure. A profile restored from a recipe's or shot's stored copy SHALL be installed and SHALL be the loaded profile after a restart.

#### Scenario: An unreadable stored profile
- **WHEN** the user activates a recipe whose profile is not installed and whose stored copy cannot be read
- **THEN** activation fails and the previous profile, dose, grind and recipe stay

#### Scenario: An unknown MQTT profile name
- **WHEN** a message on the profile topic names no installed profile
- **THEN** the loaded profile does not change

### Requirement: A running shot keeps its stop targets through a profile edit
While a shot runs, loading, editing or saving a profile SHALL NOT change the weight or volume that shot stops at, including a weight the user raised during the shot. The new targets SHALL apply once the shot ends.

#### Scenario: Editing the profile during a pour
- **WHEN** a shot is running to 36 g and an MCP client sets the profile's target weight to 20 g
- **THEN** the shot still stops at 36 g and the next one stops at 20 g

### Requirement: A shot is recorded with the profile it ran
The profile, its name, the temperature, the stop verdict and the learning drawn from a shot SHALL be those the shot started with, whatever is loaded or edited before it is saved. A profile edit made over MCP while a shot runs SHALL be reported as waiting for the next shot.

#### Scenario: Editing the profile before the shot is saved
- **WHEN** a shot runs to 60 g on its profile and an MCP client sets that profile's target to 20 g before the shot is saved
- **THEN** the saved shot's profile says 60 g, and the MCP reply says the change applies to the next shot

### Requirement: A changed brew temperature reaches the machine
When a bag switch, a recipe activation, a recipe edit, or a reload or edit of the profile changes the brew temperature, the profile SHALL be uploaded again.

#### Scenario: Activating a recipe after a cleaning run
- **WHEN** a temperature override of 87 is standing on an 84° profile, the user runs a cleaning profile and then activates a recipe on that 84° profile with no offset and no yield
- **THEN** the brew temperature is 84 and the machine receives it

#### Scenario: Switching beans with no recipe
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects another bag
- **THEN** the brew temperature is 84 and the machine receives it
