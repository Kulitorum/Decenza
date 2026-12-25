# bengle-machine Specification

## Purpose

Defines how the app recognises a Decent Bengle, which profile format and shot data it uses with one, which firmware rules apply to it, and how one is simulated, without changing what a DE1 receives.

## Requirements

### Requirement: The model number identifies the machine

The system SHALL identify a connected machine by the model number the machine reports: 128 or higher is a Bengle, any lower number is a DE1. The system SHALL NOT decide this from the Bluetooth name, the USB product name or the firmware build.

#### Scenario: A Bengle connects

- **WHEN** a connected machine reports model number 128 or higher
- **THEN** the system treats it as a Bengle for the rest of that connection

#### Scenario: A misleading Bluetooth name

- **WHEN** a machine advertises a name starting with "DE1" and reports model number 128
- **THEN** the system treats it as a Bengle

#### Scenario: A different machine connects next

- **WHEN** a Bengle disconnects and a DE1 connects in the same app run
- **THEN** the system identifies the new machine from its own model number and treats it as a DE1

### Requirement: Settings wait for the model number

After connecting, the system SHALL read the model number before it sends any setting or profile. The request to wake or sleep, and the tablet charger switch, are the same on every machine and SHALL NOT wait. If the read is not answered after its retries, the system SHALL continue as with a DE1 and log a warning.

#### Scenario: The model number is answered

- **WHEN** a machine connects and answers the model read
- **THEN** the first setting and the first profile are sent after the answer, in that machine's format

#### Scenario: The model number is never answered

- **WHEN** a machine connects and leaves the model read unanswered through its retries
- **THEN** the system sends settings and the profile in the DE1 format
- **AND** the log carries a warning that the model is unknown

### Requirement: Profiles use the format of the connected machine

The system SHALL encode a profile for a Bengle with header version 2, and with every pressure and flow value in steps of 0.1, up to 25.5. The profile header's maximum flow SHALL be 12.0. Every other field SHALL be encoded as for a DE1.

#### Scenario: A profile is sent to a Bengle

- **WHEN** a profile with a 9.0 bar step is sent to a Bengle
- **THEN** the header carries version 2 and a maximum flow of 12.0
- **AND** the step's pressure byte is 90

#### Scenario: A limit is sent to a Bengle

- **WHEN** a profile step has a flow limit of 8.0 mL/s with a range of 0.6
- **THEN** the limit bytes sent to a Bengle are 80 and 6

### Requirement: A DE1 receives the same profile as before

For the same profile, the system SHALL send a DE1 exactly the bytes it sent before Bengle support was added.

#### Scenario: Every built-in profile

- **WHEN** each built-in profile is encoded for a DE1
- **THEN** the bytes equal those recorded before this change

### Requirement: Shot data comes from the Bengle's detailed samples

On a Bengle the system SHALL take pressure, flow, temperatures, targets, step number, steam temperature, weight, weight flow and milk temperature from the machine's high-resolution samples, and SHALL NOT also use its DE1-format samples. A sample shorter than 28 bytes SHALL be ignored.

#### Scenario: Both sample kinds arrive

- **WHEN** a Bengle sends a DE1-format sample and a high-resolution sample for the same moment
- **THEN** the graph and the shot record gain one point, from the high-resolution sample

#### Scenario: A short sample

- **WHEN** a high-resolution sample of fewer than 28 bytes arrives
- **THEN** the system ignores it and no displayed value changes

### Requirement: Firmware build rules belong to the machine

The system SHALL apply DE1 firmware build thresholds only to a DE1. On a Bengle it SHALL prepare a heating machine before descale, clean or drain when a group head controller is present, SHALL NOT show the standby switch warning, and SHALL use the lower automatic flow calibration limit of 1.8.

#### Scenario: Descale on a heating Bengle

- **WHEN** a descale is requested on a Bengle that is heating and has a group head controller
- **THEN** the system prepares the machine first, as it does for a DE1 with firmware that drops such requests

#### Scenario: A later Bengle build passes a DE1 threshold

- **WHEN** a Bengle reports a firmware build numerically above a DE1 threshold
- **THEN** the behaviour tied to that DE1 threshold does not change

### Requirement: The machine's identity is visible

The system SHALL name a Bengle wherever it shows or logs the machine's model, together with its firmware build. For every machine, the log SHALL carry one line per connection with the raw model number, firmware build and connection type.

#### Scenario: Reading a submitted log

- **WHEN** a Bengle owner submits a log
- **THEN** one line states that a Bengle connected, with its raw model number, firmware build and whether it used Bluetooth or USB

### Requirement: Screens show only what the connected machine has

A control, card, page or message that applies to one kind of machine SHALL be shown, and offered by settings search, only while such a machine is connected. Where two kinds of machine need different controls for the same purpose, the system SHALL show one of them, never both and never a disabled one. The screen SHALL follow the connected machine without a restart. With no machine connected, the screens SHALL be those of a DE1.

#### Scenario: Firmware with a Bengle

- **WHEN** a Bengle is connected and the user opens Settings -> About
- **THEN** one firmware card is shown, with the installed build, and nothing on it checks, updates or changes the channel of DE1 firmware

#### Scenario: Firmware with a DE1

- **WHEN** a DE1 is connected and the user opens Settings -> About
- **THEN** the DE1 firmware card is shown and the card for machines without updates is not

### Requirement: The simulated machine's model can be chosen

On debug builds, Settings -> Debug SHALL offer a choice of which model to simulate: each DE1 model the system knows, and the Bengle. It SHALL be a DE1PRO until another is chosen. The choice SHALL be kept across restarts and SHALL take effect at once, as if that machine had connected.

A simulated Bengle SHALL report built-in scale weight, end a shot at the stop weight it was sent, and have no milk probe unless one is chosen. With one, it SHALL stop steam at the milk temperature it was sent.

#### Scenario: Choosing another model

- **GIVEN** Simulation Mode with a simulated DE1PRO
- **WHEN** the user chooses the Bengle
- **THEN** the app shows and uses what it would with a connected Bengle, without a restart

#### Scenario: Simulated shot

- **WHEN** a simulated Bengle runs a shot with a 36 g target
- **THEN** the simulated machine ends the shot itself near 36 g
- **AND** the app records the shot as stopped by weight

#### Scenario: Release builds

- **WHEN** the build is not a debug build
- **THEN** the choice is not shown and is not found by settings search

### Requirement: The log explains what each feature did

Nobody on the project has a Bengle, so a fault must be findable from one owner's log. For the cup warmer, lights, schedule, scale calibration and piston purge, the log SHALL carry what the machine reported on connection, each value or command the app sent, and what the machine answered. Every value read from or written to the machine SHALL appear with its register's name and raw number. An unchanged repeat SHALL NOT be logged again.

#### Scenario: A setting the machine did not take

- **WHEN** the app writes a value the machine keeps, and the machine then reports another value
- **THEN** the log carries a warning with the value sent and the value reported

#### Scenario: Firmware without a feature

- **WHEN** the machine does not answer a read for a feature
- **THEN** the log carries a warning naming the feature and the register
- **AND** the firmware build is in the same connection's lines

#### Scenario: A value the app does not know

- **WHEN** the machine reports a state, sub-state, step, problem, stage or result the app has no name for
- **THEN** the log carries its number

#### Scenario: The machine woke at the wrong time

- **WHEN** an owner submits a log after a wake at the wrong time
- **THEN** it shows the wake periods as days and times, the clock the app sent, and the clock the machine reported

#### Scenario: A command is refused

- **WHEN** the machine does not act on a scale calibration or piston purge command
- **THEN** the log carries a warning with the machine's raw state before and after the command

#### Scenario: A card left open

- **WHEN** the Cup Warmer card stays open while the plate temperature does not change
- **THEN** the log gains no further lines
