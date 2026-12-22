## MODIFIED Requirements

### Requirement: Brew quick-select pill colours

The Grind, Ratio and Temp quick-select pills SHALL always render as a visible chip. With glass chrome active the value SHALL use the zone text colour; otherwise it SHALL use the theme's text colour, except in an Accent bar zone, where it SHALL use the primary colour. An override highlight on the value SHALL take precedence. With glass chrome off the highlight SHALL be adjusted until it reads on the pill.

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
- **THEN** the value SHALL use the highlight colour, as set under glass and adjusted to read on the pill otherwise
