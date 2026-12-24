# milk-temperature-stop Specification

## Purpose

Defines how the app shows the milk temperature when a probe is present, and how steam ends at a chosen milk temperature. A probe is optional on every machine, and steam works by the pitcher's time without one.

## Requirements

### Requirement: Steam without a probe is unchanged

Whenever no probe is present, on any machine, the pitcher's time SHALL end the steam, and the Steam page, coaching and progress SHALL be as they were before this feature. The system SHALL NOT mention a probe or say that one is missing.

#### Scenario: Bengle without a probe

- **WHEN** a Bengle without a probe steams with a pitcher set to 30 seconds
- **THEN** the steam ends after 30 seconds
- **AND** the Steam page shows no milk temperature, no target and no message about a probe

### Requirement: A probe is recognised by its reading, not by the machine's model

The system SHALL offer the milk temperature features because a probe is reporting, and SHALL NOT decide it from the machine's model.

#### Scenario: Probe plugged in between two drinks

- **WHEN** a probe is plugged in while the Steam page is open
- **THEN** the milk temperature and the target appear without a restart or a reconnection

### Requirement: The milk temperature is shown while a probe is attached

While a probe is present, the Steam page SHALL show the milk temperature in the user's temperature unit.

#### Scenario: Probe attached

- **WHEN** a probe is attached and reads 42 C
- **THEN** the Steam page shows a milk temperature of 42 C, or 108 F for a user of Fahrenheit

#### Scenario: Probe unplugged

- **WHEN** the probe is unplugged
- **THEN** the milk temperature and its target are no longer shown

### Requirement: The user chooses a target milk temperature

While a probe is attached, the Steam page SHALL offer one target milk temperature for all pitchers, from 30 to 85 C or off. It SHALL start at 60 C and SHALL be remembered.

#### Scenario: First use

- **WHEN** a probe is attached for the first time
- **THEN** the target is 60 C

#### Scenario: Remembered

- **WHEN** the user sets the target to 65 C and restarts the app
- **THEN** the target is still 65 C

### Requirement: The machine stops steam at the target

While a probe is attached and the target is not off, the system SHALL give the machine the target, and the machine ends the steam. Otherwise the system SHALL clear the machine's target. The system SHALL update the machine on connection and whenever the target or the probe changes.

#### Scenario: Milk reaches the target

- **WHEN** steam runs with a probe attached and a 60 C target
- **THEN** the machine stops the steam and the app shows it as finished

#### Scenario: Target turned off

- **WHEN** the user turns the target off
- **THEN** the machine's target is cleared and the pitcher's steam time ends the steam again

### Requirement: Temperature replaces the pitcher's time

While the temperature stop is active, the system SHALL set the machine's steam time to 120 seconds as a safety limit, and SHALL leave the time saved with each pitcher unchanged. The Steam page SHALL show progress towards the temperature instead of the time.

#### Scenario: Pitcher time shorter than the milk needs

- **WHEN** the selected pitcher is set to 30 seconds and the milk needs 38 seconds to reach the target
- **THEN** steam continues past 30 seconds and stops at the target

#### Scenario: Probe not in the milk

- **WHEN** the probe never reaches the target
- **THEN** the machine ends the steam after 120 seconds

### Requirement: Steam coaching does not count down to a time that will not end the steam

While the temperature stop is active, the system SHALL give the stretching cue as for steam without a time, and SHALL NOT announce that steam is almost done or done on the basis of the pitcher's time.

#### Scenario: Coaching with a probe

- **WHEN** steam runs with the temperature stop active and coaching on
- **THEN** the stretching cue is given and no cue is timed from the pitcher's steam time

### Requirement: Milk temperature is available to every client

The milk temperature, whether a probe is attached, and the target SHALL be available in the web client's Steam page and through the MCP tools, and the target SHALL be changeable from both.

#### Scenario: No probe

- **WHEN** a client reads the machine state while no probe is present
- **THEN** the reply says that no probe is present and gives no milk temperature

#### Scenario: An AI assistant asks for the machine's state

- **WHEN** a client reads the machine state while a probe is attached
- **THEN** the reply includes the milk temperature with its unit in the field name
