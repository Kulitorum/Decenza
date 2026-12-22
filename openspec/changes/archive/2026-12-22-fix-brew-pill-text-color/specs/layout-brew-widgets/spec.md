## MODIFIED Requirements

### Requirement: Ratio quick-select widget

The layout palette SHALL provide a `ratioQuickSelect` widget showing the current ratio as a `1:X.X` pill, which opens the ratio chooser (`RatioPresetDialog`) when tapped. Selecting a preset SHALL apply it live: record `Settings.brew.lastUsedRatio` and set the stop-at-weight target to `dose × ratio` using the measured dose, so the scale, Brew Settings and machine target reflect it at once. The pill SHALL take its colours from the "Brew quick-select pill colours" requirement.

#### Scenario: Displays the current ratio

- **WHEN** the widget is rendered
- **THEN** it SHALL display `1:` followed by the current `lastUsedRatio` to one decimal place

#### Scenario: Tap opens the ratio chooser

- **WHEN** the user taps the widget
- **THEN** the ratio chooser SHALL open with the editable Ristretto / Normale / Lungo presets

#### Scenario: Selecting a preset applies the ratio live

- **WHEN** the user picks a ratio preset
- **THEN** `Settings.brew.lastUsedRatio` SHALL be updated
- **AND** the stop-at-weight target SHALL be recomputed as `dose × ratio` (using the measured dose, defaulting to 18 g when none is recorded)
- **AND** the new ratio SHALL be reflected in the scale widget, Brew Settings, and the machine target weight

#### Scenario: Transparent over a background image

- **GIVEN** a background image is configured
- **WHEN** the Ratio pill is rendered
- **THEN** the pill SHALL use the translucent glass fill and its value text SHALL read against it

#### Scenario: Accessible as a button

- **WHEN** a screen reader inspects the widget
- **THEN** it SHALL expose a button role, a name conveying the current ratio, and a "tap to change" hint

## REMOVED Requirements

### Requirement: Brew quick-select pills render transparently over a background image

**Reason**: The pills have used the glass fill, not a transparent one, since #1554, and the accent value text is unreadable in the default light theme.
**Migration**: Replaced by "Brew quick-select pill colours".

## ADDED Requirements

### Requirement: Brew quick-select pill colours

The Grind, Ratio and Temp quick-select pills SHALL always render as a visible chip. With glass chrome active the value SHALL use the zone text colour; otherwise it SHALL use the theme's text colour, except in an Accent bar zone, where it SHALL use the primary colour. An override highlight on the value SHALL take precedence.

#### Scenario: Glass chrome active

- **GIVEN** a background image is configured, or the glass option is on
- **WHEN** a pill is rendered
- **THEN** the pill SHALL use the glass fill and its value SHALL use the zone text colour

#### Scenario: Default light theme with glass off

- **GIVEN** the default light theme, glass off, and a pill in a Standard zone
- **WHEN** the pill is rendered
- **THEN** its value SHALL use the theme's text colour, not the pale primary colour

#### Scenario: Accent bar zone with glass off

- **GIVEN** glass off and a pill in an Accent bar zone
- **WHEN** the pill is rendered
- **THEN** its value SHALL use the primary colour, not the colour the chip is filled with

#### Scenario: Overridden value

- **WHEN** the Ratio or Temp value is overridden
- **THEN** the value SHALL use the highlight colour whether glass is on or off
