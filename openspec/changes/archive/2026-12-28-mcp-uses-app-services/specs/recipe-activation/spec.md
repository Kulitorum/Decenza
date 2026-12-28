## MODIFIED Requirements

### Requirement: Activation derives the brew temperature from the offset
When a profile-carrying recipe with a non-zero `tempOffsetC` is activated, the brew temperature SHALL be the loaded profile's first step's temperature plus the offset, applied as the per-brew temperature override. A recipe with offset 0 SHALL arm no temperature override. The recipe-baseline accessor `activeBaselineTemperatureC`, used by Brew Settings and the Shot Plan, SHALL return the same offset-derived temperature.

#### Scenario: Offset applies against the current profile temperature
- **WHEN** a recipe with offset −3 on a profile whose first step is 90° is activated
- **THEN** the brew temperature override becomes 87 and the Shot Plan / Brew Settings baseline reads 87

#### Scenario: Recipe follows a profile temperature edit
- **WHEN** that profile's temperature is later saved as 88 and the recipe is activated again
- **THEN** the brew temperature override becomes 85 — the recipe kept its designed −3° relationship, and its editor still shows −3°

#### Scenario: Zero offset arms no override
- **WHEN** a recipe with offset 0 is activated
- **THEN** no temperature override is armed and the machine brews at the profile's own temperature

#### Scenario: Override is uploaded with the profile
- **WHEN** a profile-carrying recipe with a non-zero offset is activated
- **THEN** the profile is uploaded to the machine as today, carrying the derived temperature override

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
- **WHEN** the user has dialed 91 on a D-Flow profile whose first step is 88, then changes its pour flow
- **THEN** the dialed temperature is still 91 and every step brews 3° above its own temperature
