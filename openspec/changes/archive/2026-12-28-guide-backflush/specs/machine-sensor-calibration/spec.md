# machine-sensor-calibration Specification Delta

## MODIFIED Requirements

### Requirement: The wizard prepares the machine and states the hardware needed

Before any run, the wizard SHALL state in full the physical preparation its sensor requires, expanding what the Calibration card row summarised, and SHALL put that sensor's test profile on the machine without loading it. It SHALL NOT start the shot by itself. A user who finds at this step that they lack the instrument SHALL be able to leave without anything having been written.

#### Scenario: Preparation is stated before the run
- **WHEN** the user reaches the prepare step for pressure
- **THEN** the wizard states that a portafilter with a pressure gauge that leaks or flows slowly is required
- **AND** the machine has the pressure calibration test profile

#### Scenario: Leaving before a run changes no calibration
- **WHEN** the user reads the prepare step, finds they lack the instrument, and leaves
- **THEN** no calibration value has been written
- **AND** the machine has the user's brew profile, with any unsaved edits

#### Scenario: The user starts the shot
- **WHEN** the prepare step is complete
- **THEN** the wizard waits for the user to start the shot and does not start it

### Requirement: The machine-reported value comes from the profile, never from the user

The machine's half of a correction SHALL be the test profile's declared final-frame value, the pressure or temperature it holds to and displays. The user SHALL enter only their instrument's reading, and the wizard SHALL offer no field for what the app showed. A correction SHALL be computed only while the machine has that sensor's own test profile; with any other profile, the wizard SHALL refuse and say to run the test again.

#### Scenario: The declared hold is offered, not a typed value
- **WHEN** the machine has the sensor's test profile
- **THEN** the wizard shows the profile's declared hold as the machine's reading
- **AND** the only editable field is for the external instrument

#### Scenario: Another profile refuses
- **WHEN** the machine has any other profile
- **THEN** no correction can be computed and the wizard says to run the test again

#### Scenario: One sensor's profile does not satisfy the other
- **WHEN** the machine has the pressure test profile
- **THEN** the temperature wizard still refuses

### Requirement: The wizard stays available across its own run and a dropped link

The wizard SHALL remain on screen while its own calibration shot runs, and SHALL show the sensor's live reading in large type then, so the user can compare it with their gauge.

The stored correction it displays belongs to one machine, so it SHALL be re-read when a machine connects, and a correction SHALL NOT be offered against a value the current machine has not reported.

#### Scenario: The wizard survives its own shot
- **WHEN** the user starts the calibration shot from the machine
- **THEN** the wizard stays on screen rather than being replaced by the espresso view
- **AND** it shows the machine's reading and the time left

#### Scenario: A reconnect restores the reading
- **WHEN** the machine disconnects and reconnects while the wizard is open
- **THEN** the stored correction is read again and the wizard becomes usable without reopening it

## ADDED Requirements

### Requirement: A sensor calibration leaves the brew setup alone

The active recipe, profile, dialed values and unsaved profile edits SHALL stay as they are during a sensor calibration, and the machine SHALL have the brew profile back when the user leaves.

#### Scenario: Unsaved profile edits
- **WHEN** the user has unsaved profile edits, opens a sensor calibration and leaves it
- **THEN** the edits are still there and the machine has that profile

### Requirement: The user starts the calibration shot the way shots start on that machine

Where the app may start the machine, the wizard SHALL have a Start button. Where the group head starts it, the wizard SHALL say to press the espresso button there.

#### Scenario: Group head controls
- **WHEN** the machine starts from its group head
- **THEN** the wizard shows no Start button and names the group head's espresso button
