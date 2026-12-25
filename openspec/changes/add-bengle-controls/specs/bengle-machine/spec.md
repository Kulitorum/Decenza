# Spec Delta

## ADDED Requirements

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
