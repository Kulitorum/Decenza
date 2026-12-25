# integrated-scale-calibration Specification

## Purpose

Defines the guided calibration of a scale built into the machine, which uses a known weight placed on each of the scale's two sensors in turn.

## Requirements

### Requirement: Calibration is a guided page

When the active machine has a built-in scale that can be calibrated, Settings -> Calibration SHALL offer Built-in Scale Calibration, opening a guided page. The page SHALL ask the user to remove the platform, and then to place a known weight on one sensor and then on the other, in either order.

#### Scenario: Complete calibration

- **WHEN** the user follows the page through both sensors
- **THEN** the page says that the calibration is saved

#### Scenario: Machine without a built-in scale

- **WHEN** a DE1 is connected
- **THEN** the operation is not shown

### Requirement: The user enters the weight used

The page SHALL ask for the weight in grams, from 1 to 10000 with one decimal, starting at 200. It SHALL be sent to the machine before each measurement.

#### Scenario: A 500 g weight

- **WHEN** the user enters 500 and measures the first sensor
- **THEN** the machine is given 500 g before it starts to measure

### Requirement: The page follows the machine

The page SHALL show the machine's current step, the sensor it recognised and the seconds left. It SHALL move on only when the machine reports that a step is done, and SHALL say so when the machine did not accept a step.

#### Scenario: Step refused

- **WHEN** the user starts a measurement and the machine does not change step
- **THEN** the page says that the machine is busy and offers to try again

#### Scenario: Same sensor twice

- **WHEN** the second measurement recognises the sensor already measured
- **THEN** the page asks for the weight on the other sensor

### Requirement: Failures say what to do

When a step fails, the page SHALL say what went wrong and what to do, for each reason the machine reports, and SHALL let the user repeat that step.

#### Scenario: Weight was moving

- **WHEN** the machine reports that the reading did not settle
- **THEN** the page asks the user to leave the weight still and offers to repeat the step

### Requirement: Leaving stops the calibration

Leaving the page before the end SHALL cancel the calibration on the machine. The page SHALL be available only while the machine is awake and idle.

#### Scenario: Back pressed halfway

- **WHEN** the user leaves after the first sensor
- **THEN** the machine is told to cancel and its earlier calibration stays in use
