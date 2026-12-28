## MODIFIED Requirements

### Requirement: settings_set applies Brew Settings values as brew overrides

`settings_set` SHALL apply Brew Settings fields as Brew Settings OK does, without starting a shot or editing the profile. Sending both `targetWeight` and `yieldRatio` SHALL be rejected, and `0` for either SHALL clear the yield override. `espressoTemperature` SHALL be in the Brew Settings range. A non-numeric or negative value SHALL be rejected with nothing written. The reply SHALL carry a `brew` object read after the change, with a `note` when it differs.

#### Scenario: Dialing a ratio over MCP
- **WHEN** the dose is 18 g and a client calls `settings_set` with `yieldRatio: 2.5`
- **THEN** the session yield anchor is `{2.5, ratio}`, the reply's `brew.targetWeightG` is 45, and the profile's `target_weight` is unchanged

#### Scenario: Both yield keys are rejected
- **WHEN** a client calls `settings_set` with `targetWeight` and `yieldRatio`
- **THEN** the call returns an error and nothing is written

#### Scenario: A value that is not a number is rejected
- **WHEN** a client calls `settings_set` with `targetWeight: "heavy"`
- **THEN** the call returns an error and the yield override is unchanged

#### Scenario: Temperature is an override, not a profile edit
- **WHEN** a client calls `settings_set` with `espressoTemperature: 91` on a 93 °C profile
- **THEN** the temperature override is 91 °C, the profile is uploaded, and the profile is not marked modified

#### Scenario: Clear restores the bean's ratio
- **WHEN** the active bag saves `{2.0, ratio}`, the session anchor is `{40, absolute}`, and a client calls `settings_set` with `clearBrewOverrides: true`
- **THEN** the session anchor is `{2.0, ratio}`

#### Scenario: Target equal to the profile is not an override
- **WHEN** `targetWeight` equals the profile's own target
- **THEN** no yield override is armed

#### Scenario: Temperature equal to the profile clears the override
- **WHEN** `espressoTemperature` equals the profile's temperature
- **THEN** the temperature override is cleared and the profile is re-uploaded

#### Scenario: Clear restores the recipe temperature
- **WHEN** `clearBrewOverrides` is `true` and a recipe is active
- **THEN** the temperature returns to the recipe's (profile temperature plus offset), or the profile's if no recipe is active, and the yield returns to the recipe or bag anchor when it designs one

#### Scenario: Dose applies before the ratio resolves
- **WHEN** `dyeBeanWeight` is written in the same call as `yieldRatio`
- **THEN** the dose applies before the ratio resolves, and `dyeGrinderSetting` and `dyeGrinderRpm` keep their meaning

#### Scenario: Preset and tare settings write
- **WHEN** `ratioPreset1`-`ratioPreset3`, `doseCupTareWeight` or `doseCaptureSoundEnabled` is sent
- **THEN** the setting is written, a non-numeric value or non-boolean `clearBrewOverrides` is rejected, and `clearBrewOverrides` is refused while the active recipe is loading

### Requirement: profiles_edit_params saves a profile temperature like Update Profile

`profiles_edit_params` SHALL accept `espressoTemperature` (the Brew Settings range) on every editor type, sent without other parameters, and apply it through the same path as Brew Settings' Update Profile: shift every frame to the new temperature, clear a temperature override, upload, and save the profile when it has a file. The reply SHALL report `saved` and say why a profile was not saved (read-only built-in, no file); a failed write SHALL be reported as an error.

#### Scenario: Saving a temperature to the profile
- **WHEN** a client calls `profiles_edit_params` with only `espressoTemperature: 92` on a saved, writable 93 °C profile
- **THEN** the profile's `espresso_temperature` is 92 °C, every frame shifts by -1 °C, no temperature override remains, and `saved` is true

#### Scenario: Mixed with other parameters
- **WHEN** a client sends `espressoTemperature` together with `pourFlow`
- **THEN** the call returns an error and the profile is unchanged

## ADDED Requirements

### Requirement: Tool arguments have the type their schema declares
Every tool SHALL accept a number sent as text and text sent as a number, and SHALL refuse any other value that is not of the declared type, including inside an object, with nothing written. A number outside the range the schema declares SHALL be refused the same way; brew, steam and hot water temperatures SHALL declare the ranges the app's own controls offer. A call that needs the user's confirmation SHALL run only when `confirmed` is true.

#### Scenario: An empty dose
- **WHEN** a client calls `recipe_update` with `doseG: null`
- **THEN** the call returns an error naming `doseG` and the recipe keeps its dose

#### Scenario: A grind sent as a number
- **WHEN** a client sends the grind as `8.25` without quotes
- **THEN** the grind is `8.25`

#### Scenario: A steam temperature the app does not offer
- **WHEN** a client sends a pitcher `temperatureC: 255`
- **THEN** the call returns an error naming the 120 to 170 °C range and the pitcher is unchanged

### Requirement: Saving a profile over MCP never replaces another
`profiles_save` SHALL refuse a `filename` that another profile has, and a `title` without a `filename`, with nothing written. `profiles_rename` SHALL need confirmation like the other profile changes.

#### Scenario: Save As under a name in use
- **WHEN** a client sends `filename` and `title` and another profile has that filename
- **THEN** the call returns an error and both profiles are unchanged

#### Scenario: Title alone
- **WHEN** a client sends only `title`
- **THEN** the call returns an error and the loaded profile's file is unchanged

### Requirement: Tea numbers and temperature steps can be cleared over MCP
`bag` SHALL take `0` for `brewTempC` or `leafGramsPer100Ml` as a clear. `profiles_get_params` and `profiles_edit_params` SHALL carry `tempStepsEnabled` for Pressure and Flow profiles, and turning it off SHALL set every step to the Start temperature. Sending a later step's temperature without it SHALL turn the steps on.

#### Scenario: Turning temperature steps off
- **WHEN** a client sends `tempStepsEnabled: false` on a profile with steps at 90, 88, 88 and 88 °C
- **THEN** every step is 90 °C and the profile has no 2 second first step

#### Scenario: A new start temperature with the steps off
- **WHEN** a client sends `tempStepsEnabled: false` and `tempStart: 92` on a profile whose steps are already off
- **THEN** every step is 92 °C and the steps stay off

### Requirement: An equipment edit over MCP reaches the app
`equipment` action `update` SHALL use the app's own package update. When the edit moves the active package to a new id, that package SHALL become the active one.

#### Scenario: New burrs on the active grinder
- **WHEN** a client changes the burrs of the active package, which has shots
- **THEN** the new package is active and the Equipment page shows it
