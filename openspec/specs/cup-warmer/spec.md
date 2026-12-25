# cup-warmer Specification

## Purpose

Defines how the user heats cups on a machine with a cup warmer, by hand and ahead of a scheduled wake, and what the app shows about it.

## Requirements

### Requirement: The user controls the cup warmer

When the connected machine has a cup warmer, Settings -> Machine SHALL offer a Cup Warmer card with an on/off switch and a temperature from 20 to 80 C, shown in the user's temperature unit. The card SHALL show the machine's own values, read on connection, and SHALL propose 70 C when the machine holds none.

#### Scenario: Switching on

- **WHEN** the user switches the cup warmer on with a temperature of 60 C
- **THEN** the machine receives the temperature and then the switch

#### Scenario: Machine without a cup warmer

- **WHEN** a DE1 is connected
- **THEN** the card is not shown

### Requirement: The cup warmer is never switched on by the app alone

The machine turns the cup warmer off at every power cycle. The system SHALL NOT switch it back on when connecting, and SHALL show the state the machine reports.

#### Scenario: After a power cycle

- **GIVEN** the cup warmer was on before the machine was powered off
- **WHEN** the machine reconnects
- **THEN** the switch is off and the temperature the user chose is kept

### Requirement: The card shows what the cup warmer is doing

While the card is visible, it SHALL show the current plate temperature, or that it is unknown when the machine has no reading. It SHALL say that heating waits for the machine to be awake and idle, and SHALL show a sensor fault the machine reports.

#### Scenario: No reading

- **WHEN** the machine reports no plate temperature
- **THEN** the card shows it as unknown, not as zero

#### Scenario: Sensor fault

- **WHEN** the machine reports a fault of the plate's temperature sensor
- **THEN** the card says the sensor has failed and that the cup warmer cannot heat

### Requirement: Cups can be warm at a scheduled wake

The card SHALL offer to warm cups before a scheduled wake, with a lead time from 0 to 120 minutes. When no Auto-Wake day is enabled, the card SHALL say that this needs one.

#### Scenario: Warming ahead

- **WHEN** warming is on with a lead of 30 minutes and Auto-Wake is set for 7:00
- **THEN** the machine starts heating the plate at 6:30, with or without the tablet

#### Scenario: Warming ahead before a temperature was ever set

- **GIVEN** the machine holds no temperature and the card proposes 70 C
- **WHEN** the user turns warming on
- **THEN** the machine receives 70 C before it is told to warm ahead

#### Scenario: No schedule

- **WHEN** warming is on and no Auto-Wake day is enabled
- **THEN** the card says that warming needs an Auto-Wake day

### Requirement: Cup warmer over MCP

The MCP machine state SHALL include the cup warmer's switch, target, current temperature and reported fault when the machine has one, with how long ago the temperature was read and nothing in place of a value the machine does not hold or has not reported. A tool action SHALL change the switch and target, and SHALL ask the user first when every control action needs confirmation.

#### Scenario: Reading the state

- **WHEN** a client reads the machine state on a machine with a cup warmer
- **THEN** the temperatures carry their unit in the field name
