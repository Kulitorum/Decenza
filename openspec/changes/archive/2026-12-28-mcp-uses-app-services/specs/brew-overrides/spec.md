## MODIFIED Requirements

### Requirement: Persistent Brew Overrides
Temperature overrides SHALL be applied as a delta offset relative to the first step's temperature: the delta `override - first step's temperature` SHALL be added to each frame's temperature, preserving relative differences between frames. Every path that applies a temperature override as a delta, including the live-brew upload and the Brew Dialog "Update Profile" path, SHALL use the same anchor.

#### Scenario: User sets temperature override with multi-temp profile
- **WHEN** the profile has frames with temperatures [93, 93, 88, 88]
- **AND** the user sets a brew temperature of 95°C in the BrewDialog
- **THEN** the delta is +2°C (95 - 93)
- **AND** the uploaded profile frames have temperatures [95, 95, 90, 90]
- **AND** the shot plan displays the override using the adaptive multi-temperature notation (see Shot Plan Display)

#### Scenario: User sets temperature override lower than profile default
- **WHEN** the profile has frames with temperatures [90, 90, 85]
- **AND** the user sets a brew temperature of 88°C in the BrewDialog
- **THEN** the delta is -2°C (88 - 90)
- **AND** the uploaded profile frames have temperatures [88, 88, 83]

#### Scenario: Live-brew and save paths use the same anchor
- **WHEN** the user sets a brew temperature override of T°C
- **THEN** the delta applied by the live-brew upload path equals the delta applied by the "Update Profile" save path (both computed as T minus the first step's temperature)
- **AND** the temperatures previewed in the Brew Dialog match the temperatures that are brewed and the temperatures that are saved

### Requirement: Profile Editor Global Temperature Delta
The Profile Editor's global temperature field ("All temps") SHALL apply temperature changes as a delta offset relative to the current first frame temperature, preserving relative differences between frames.

#### Scenario: Changing global temperature with varying frame temps
- **WHEN** the profile has frames with temperatures [93, 93, 88, 88]
- **AND** the user changes the global temperature from 93 to 95
- **THEN** the delta is +2°C
- **AND** the frames become [95, 95, 90, 90]
- **AND** the profile's brew temperature is 95

#### Scenario: Changing global temperature with uniform frame temps
- **WHEN** all frames have the same temperature (e.g., [90, 90, 90])
- **AND** the user changes the global temperature to 92
- **THEN** all frames become [92, 92, 92] (delta and absolute produce same result)
