# machine-wake-schedule Specification

## Purpose

Defines how the app's Auto-Wake and Auto-Sleep settings are kept on a machine that has its own clock and schedule, so that they work while the tablet is off or away.

## Requirements

### Requirement: The machine carries the app's schedule

When the connected machine has its own schedule, the system SHALL store every enabled Auto-Wake day on it, replacing what it held. The system SHALL do this on connection and whenever a wake or sleep setting changes. The settings SHALL stay where they are, with no second schedule to edit.

#### Scenario: Tablet is off

- **GIVEN** Auto-Wake is set for Monday 7:00 and the machine has connected since
- **WHEN** Monday 7:00 comes and the tablet is off
- **THEN** the machine wakes

#### Scenario: Last day disabled

- **WHEN** the user disables the last enabled Auto-Wake day
- **THEN** the machine holds no wake times

### Requirement: The machine stays awake as long as the app would keep it

The machine's wake period SHALL last for the Stay awake time when that is on, and otherwise for the Auto-Sleep time. With Auto-Sleep set to Never and Stay awake off, it SHALL last 240 minutes.

#### Scenario: Stay awake on

- **WHEN** Auto-Wake is 7:00 with Stay awake for 2 hours
- **THEN** the machine's period runs from 7:00 to 9:00

#### Scenario: Stay awake off

- **WHEN** Auto-Wake is 7:00, Stay awake is off and Auto-Sleep is 60 minutes
- **THEN** the machine's period runs from 7:00 to 8:00

#### Scenario: Period across midnight

- **WHEN** Saturday's Auto-Wake is 23:00 with Stay awake for 3 hours
- **THEN** the machine's period runs from Saturday 23:00 to Sunday 2:00

### Requirement: The machine sleeps by itself when unattended

The system SHALL store the Auto-Sleep time on the machine, and SHALL store "never" when Auto-Sleep is Never. While the app is connected, the app SHALL keep deciding when the machine sleeps, as it does today.

#### Scenario: Tablet battery runs out

- **GIVEN** Auto-Sleep is 60 minutes
- **WHEN** the tablet switches off while the machine is awake and idle
- **THEN** the machine goes to sleep by itself about 60 minutes later

### Requirement: A wake does nothing to an awake machine

On any connected machine, the app SHALL send a wake, scheduled or asked for, only when the machine is asleep or has just been sent to sleep.

#### Scenario: Machine already awake

- **GIVEN** Auto-Wake is 7:00
- **WHEN** 7:00 comes and the machine is awake
- **THEN** the app sends the machine nothing

#### Scenario: Woken again at once

- **WHEN** the user puts the machine to sleep and touches the screen before the machine reports that it sleeps
- **THEN** the machine wakes

### Requirement: The machine's clock is set to local time

The system SHALL set the machine's clock to the tablet's local time before storing the schedule, and again each time the app puts the machine to sleep.

#### Scenario: Clocks change

- **GIVEN** the machine has been connected since before a daylight saving change
- **WHEN** the app puts the machine to sleep the evening after the change
- **THEN** the next wake is at the right local time

#### Scenario: Power cut

- **WHEN** the machine lost power and then reconnects
- **THEN** its clock and schedule are set again
