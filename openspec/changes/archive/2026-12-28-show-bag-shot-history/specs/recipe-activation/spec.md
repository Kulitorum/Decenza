## ADDED Requirements

### Requirement: A recipe that stays active keeps its temperature and yield
When a switch to another bean or to no bag, or a reload of the recipe's own profile, leaves the recipe active, the brew temperature SHALL be the profile's temperature plus the recipe's `tempOffsetC`, as at activation. After any bag switch or such a reload the target SHALL be the recipe's saved yield when it has one. A temperature the user saves into the profile on its own SHALL be brewed as saved until the next such event.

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

### Requirement: The brew temperature follows the bean
Switching to another bean, or to no bag, SHALL return the brew temperature to the recipe's, or else the profile's. Switching to another bag of the same bean SHALL keep the brew temperature, dialed or set by a recipe that the switch turns off, with the target still following the new bag.

#### Scenario: Another bag of the same bean
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects another bag of the same bean that saves a 42 g yield
- **THEN** the brew temperature is still 90 and the target is 42 g

#### Scenario: Another bag of the bean under a recipe tied to its own bag
- **WHEN** a recipe with offset +3 tied to one bag is active on an 84° profile and the user selects another bag of the same bean
- **THEN** no recipe is active and the brew temperature is still 87

### Requirement: A pick in Brew Settings replaces only what it brings
Picking a bag, profile or equipment package in Brew Settings SHALL replace the values it brings and SHALL keep every other value typed there. Values not typed there SHALL follow the live setup. A bag brings no grind, and a temperature only with another bean.

#### Scenario: The grind changed elsewhere before a bag is picked
- **WHEN** Brew Settings is open with an untouched grind of 12, another device sets 10, and the user picks another bag there
- **THEN** Brew Settings shows 10

#### Scenario: Picking a bag inside Brew Settings
- **WHEN** the user has typed a grind and a temperature in Brew Settings and then picks another bag there
- **THEN** the typed grind stays, and the typed temperature stays only when the bag holds the same bean

#### Scenario: The dose changed elsewhere before equipment is picked
- **WHEN** Brew Settings is open with an untouched dose of 18 g, another device sets 19 g, and the user picks another equipment package there
- **THEN** Brew Settings shows 19 g and the package's grind

### Requirement: An edit applies only what it changed
Editing the active recipe SHALL set the live dose when its dose changed, SHALL return the temperature to the recipe's only when its profile or temperature offset changed, and the yield only when its profile or yield changed. Editing the loaded profile SHALL replace a dialed yield only when the edit changed the target weight, and a dialed temperature only when it changed a step's temperature or the number of steps, and then the recipe's own applies.

#### Scenario: Renaming the active recipe
- **WHEN** the user has dialed 19 g and 45 g out on the active recipe and renames it
- **THEN** the dose is still 19 g and the target 45 g

#### Scenario: Changing the active recipe's dose
- **WHEN** the active recipe's dose is changed from 18 g to 20 g
- **THEN** the live dose is 20 g and a dialed temperature stays

#### Scenario: Changing the active recipe's yield
- **WHEN** the user has dialed 90° on the active recipe, then changes the recipe's yield to 44 g
- **THEN** the target is 44 g and the temperature is still 90°

#### Scenario: Editing only the profile's target weight
- **WHEN** the user has dialed a temperature, then changes the loaded profile's target weight and saves it
- **THEN** the dialed temperature stays

#### Scenario: Editing one step's temperature
- **WHEN** no recipe is active, the user has dialed a temperature, then changes one step's temperature in the loaded profile
- **THEN** the dialed temperature is dropped and the step brews at the temperature entered

#### Scenario: Editing the flow of a D-Flow profile
- **WHEN** the user has dialed 3° above a D-Flow profile whose brew temperature is 86 and fill temperature 88, then changes its pour flow
- **THEN** the profile's brew temperature is 88, the dialed one is 91, and the steps still brew 3° above their own temperatures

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
When a recipe activation or a shot replay names a profile that is missing or unreadable, or MQTT names one that does not exist, the current profile and brew setup SHALL stay as they are, and the activation or replay SHALL report failure where the user can see it. A profile restored from a recipe's or shot's stored copy SHALL be installed and SHALL be the loaded profile after a restart.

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
- **WHEN** no recipe is active, the user has dialed 90 on an 84° profile, and then selects a bag of another bean
- **THEN** the brew temperature is 84 and the machine receives it
