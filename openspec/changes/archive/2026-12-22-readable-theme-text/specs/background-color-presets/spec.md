## ADDED Requirements

### Requirement: Text reads on the fill behind it
Text and icons on a coloured fill SHALL use the theme's content colour for that fill where it measures at least 3:1 against it, and black or white, whichever contrasts more, otherwise. This SHALL hold with or without glass chrome or a background preset. Error, warning, success and badge fills have no content colour of their own and SHALL start from Primary Contrast.

#### Scenario: Error fill in the default light theme
- **WHEN** a STOP button or the "Scale not found" warning is shown in the default light theme
- **THEN** its text SHALL be white, not the theme's blue

#### Scenario: A button whose fill changes
- **WHEN** the STOP button turns into Purge and its fill changes from Error to Primary
- **THEN** its text SHALL be chosen for Primary

#### Scenario: A readable theme colour is kept
- **WHEN** the theme's content colour measures at least 3:1 on the fill
- **THEN** it SHALL be used as set

### Requirement: Primary used as text is readable
Primary used as text, an icon or a link SHALL be drawn in Primary where it measures at least 3:1 against Surface, and in Primary Contrast otherwise, subject to the same 3:1 rule.

#### Scenario: Pale Primary
- **WHEN** the default light theme is active, whose Primary is a pale tile fill
- **THEN** links and values SHALL use its blue Primary Contrast

#### Scenario: Default dark theme
- **WHEN** the default dark theme is active
- **THEN** links and values SHALL stay in Primary

### Requirement: Theme colours are named by what they affect
The theme editor SHALL label each colour by what it affects and SHALL NOT show internal colour keys. It SHALL explain what the selected colour affects. Every colour offered SHALL affect something in the app.

#### Scenario: Selecting a colour
- **WHEN** the user selects the colour stored as `primaryColor`
- **THEN** the editor SHALL be headed with its label, "Buttons & Selection", and say which parts of the app use it

#### Scenario: A saved theme with a removed colour
- **WHEN** a saved theme still carries `actionButtonContentColor` or `successButtonColor`
- **THEN** it SHALL load with its other colours intact, and the removed ones SHALL have no effect
