## ADDED Requirements

### Requirement: The brew temperature follows the plugin's rule
An editor edit that rebuilds the frames SHALL set a D-Flow profile's brew temperature to its fill temperature, as `update_D-Flow` does, and SHALL leave an A-Flow profile's brew temperature unchanged, as `update_A-Flow` does.

#### Scenario: Editing the flow of D-Flow / default
- **WHEN** the pour flow of D-Flow / default is changed, whose brew temperature is 86 and fill temperature 88
- **THEN** its brew temperature is 88

#### Scenario: Editing the fill temperature of A-Flow / default-medium
- **WHEN** the fill temperature of A-Flow / default-medium is changed from 93 to 90
- **THEN** its brew temperature is still 95

#### Scenario: Editing a step of an advanced profile
- **WHEN** any step of a profile is changed, in the step editor or by an AI client
- **THEN** the profile's brew temperature is its first step's, as in de1app's step editor

### Requirement: An edit keeps everything the plugin does not write
A D-Flow or A-Flow edit SHALL keep each step's name, popup message, exit condition, pump, transition, sensor and limiter range, and every other field the plugin's `update_*` does not assign. The parity suite SHALL compare every step field that is brewed or shown, and the brew temperature, on customised profiles as well as stock ones.

#### Scenario: Customised fill step
- **WHEN** a D-Flow profile's fill step was renamed and its exit condition turned off, and its pour flow is then changed
- **THEN** the fill step keeps its name and still has no exit condition

#### Scenario: Popup messages on a stock A-Flow profile
- **WHEN** any value of A-Flow / default-medium is changed
- **THEN** its steps keep the popup messages it shipped with

### Requirement: A step's exit condition can be switched on
Switching on "Move on if" for a step without an exit condition SHALL give it a pressure exit at 4 bar. Choosing a flow exit without a value SHALL start it at 6 mL/s, so an "over" exit never starts at zero.

#### Scenario: A step added in the editor
- **WHEN** the user adds a step and switches on "Move on if"
- **THEN** the switch stays on and the step moves on when pressure is over 4 bar

### Requirement: A stored brew temperature is authoritative
Loading SHALL keep a profile's stored brew temperature even when it lies outside its steps' temperatures. Only a profile that stores none SHALL take its first step's.

#### Scenario: Stored 93 with cooler steps
- **WHEN** a profile storing a brew temperature of 93 with every step at 88 is loaded
- **THEN** its brew temperature is 93

#### Scenario: Visualizer download
- **WHEN** a profile without a brew temperature is loaded
- **THEN** its brew temperature is its first step's

### Requirement: The Pressure and Flow editors keep temperature steps as de1app does
The Steps window SHALL have a switch that turns temperature steps on or off and sets all four temperatures to the Start temperature. No other edit SHALL turn them off, including one that leaves all four temperatures equal. The profile temperature SHALL be the Start temperature, and changing it SHALL move every step by the same amount.

#### Scenario: Stop weight of E61 espresso machine
- **WHEN** the user changes only the stop weight
- **THEN** the profile keeps its 2 second first step

#### Scenario: Profile temperature with cooler later steps
- **WHEN** the steps are 90, 88, 88 and 88 °C and the profile temperature is set to 92 °C
- **THEN** the steps are 92, 90, 90 and 90 °C

#### Scenario: Turning temperature steps off
- **WHEN** the steps are 92, 90, 90 and 90 °C and the user turns the switch off
- **THEN** every step is 92 °C and the profile has no 2 second first step

### Requirement: One layout action opens the profile's own editor
The layout editors SHALL offer one profile editor action, which opens the editor for the loaded profile's type. A saved D-Flow editor action SHALL do the same. An editor SHALL NOT replace a profile of another type with its own defaults.

#### Scenario: The old D-Flow action with an A-Flow profile loaded
- **WHEN** a widget saved with the D-Flow editor action is tapped
- **THEN** the A-Flow editor opens on that profile's own steps
