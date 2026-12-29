# machine-sensor-calibration Specification

## Purpose
Gives Decenza one guided, supervised path for correcting the DE1's pressure and temperature sensors against an external instrument — the operation Decent's calibration test profiles instruct the user to perform and that Decenza previously had no way to complete — structured so the machine's own half of the correction is measured by the app rather than typed by the user.

## Requirements

### Requirement: A guided wizard is the only path to sensor calibration

Decenza SHALL expose exactly one way to change a DE1 sensor's calibration: a guided wizard for that sensor. No settings field, card, popup, MCP tool, or web endpoint SHALL offer to read, write, or reset sensor calibration.

#### Scenario: No second entry point exists
- **WHEN** a user looks anywhere in settings, the MCP surface, or the web surfaces for a calibration value
- **THEN** none is offered, and sensor calibration is reachable only through the wizard

#### Scenario: Existing calibration surfaces are unaffected
- **WHEN** the user opens Settings → Calibration
- **THEN** the Flow Calibration, Weight Stop Timing and Heater Calibration cards are present and behave exactly as before this change

### Requirement: Each sensor is a separate operation on the Calibration settings tab
Settings → Calibration SHALL offer **Pressure Calibration** and **Temperature Calibration** as two separate operations, in a Sensor Calibration card beside the Flow Calibration, Weight Stop Timing and Heater Calibration cards. Each SHALL open a guided session for that sensor alone. No combined operation that asks the user to choose a sensor SHALL exist, and no operation SHALL be offered for flow.

#### Scenario: Two separate operations are listed
- **WHEN** the user opens Settings → Calibration
- **THEN** a Sensor Calibration card lists Pressure Calibration and Temperature Calibration as separate rows
- **AND** no single combined row asks the user to pick a sensor afterwards

#### Scenario: Row format has one definition
- **WHEN** the Maintenance card's operations and the Sensor Calibration rows are rendered
- **THEN** both are produced from the same shared row component

#### Scenario: Required instrument is visible before entering
- **WHEN** the user reads the Temperature Calibration row on the Calibration tab
- **THEN** it states that a basket fitted with a temperature probe is required, without the user having to open it

#### Scenario: One operation calibrates one sensor
- **WHEN** the user opens Pressure Calibration
- **THEN** the session works in bar, uses the pressure test profile, and touches only the pressure calibration
- **AND** it never offers to calibrate temperature

#### Scenario: Flow is not offered
- **WHEN** the user reads the Maintenance card
- **THEN** no flow calibration operation is listed

#### Scenario: Disabled without a machine
- **WHEN** no DE1 is connected
- **THEN** both calibration rows are disabled and state that a connected machine is required

### Requirement: Sensor rows share one visual grammar
Their rows SHALL use the visual grammar of the Maintenance card's guided operations, defined once and shared by both surfaces rather than copied per card.

#### Scenario: Sensor rows match Maintenance rows

- **WHEN** a sensor calibration row is shown
- **THEN** it uses the same visual grammar as a Maintenance guided operation

### Requirement: Each row names its required instrument
Each row SHALL state the external instrument its sensor requires before the user enters it, since a pressure-gauge portafilter and a thermocouple basket are different purchases. A user without the instrument SHALL be able to tell from the Maintenance card without opening the wizard.

#### Scenario: Missing instrument is recognised from the card

- **WHEN** a user does not own the thermocouple basket
- **THEN** the temperature row's stated instrument tells them so without opening the wizard

### Requirement: Operations need a connected DE1
Each operation SHALL be disabled, with a stated reason, when no DE1 is connected.

#### Scenario: Disabled operation states its reason

- **WHEN** no DE1 is connected
- **THEN** each sensor operation is disabled and shows why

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

### Requirement: The declared value is never a per-profile scalar
The declared value SHALL NOT be taken from a per-profile scalar. That scalar is a de1app global which goes stale, so a correction computed against it would be wrong by the difference.

#### Scenario: Stale global is not used

- **WHEN** the calibration profile is loaded and the stale global reads 6.0 while the profile holds 9.0
- **THEN** the correction uses the profile's declared 9.0

### Requirement: The pair reaching the machine is assembled in one place

The two halves of a correction SHALL be combined in a single place that owns both, so no caller can supply the machine's half. A correction SHALL be refused, sending nothing, when the test profile is not active, when it declares no usable hold, or when the reading fails its guards.

#### Scenario: A refusal sends nothing
- **WHEN** any of those conditions holds
- **THEN** nothing is written to the machine and the caller is told it was refused

#### Scenario: A refused write is never reported as applied
- **WHEN** a write is refused because the machine is not reachable
- **THEN** the wizard says so rather than showing the correction as applied

### Requirement: Instrument readings are range- and sanity-checked

An instrument reading SHALL be accepted only when it is a finite number inside the sensor's physical range and within that sensor's maximum accepted correction from the machine's measured reading. A refused reading SHALL say which check it failed.

#### Scenario: Unit mix-up is refused
- **WHEN** the machine measured 9.0 bar and the user enters a value far outside a plausible correction, such as a PSI reading
- **THEN** the entry is refused and the wizard says the value is too far from what the machine reported

#### Scenario: Plausible correction is accepted
- **WHEN** the machine measured 9.0 bar and the user enters 8.2
- **THEN** the entry is accepted and the resulting correction is shown for confirmation

### Requirement: Temperature is taken in Celsius without changing the user's preference

Where the wizard shows or accepts a temperature, it SHALL use Celsius and SHALL label the unit explicitly, regardless of the user's temperature-unit preference, and SHALL NOT modify that preference.

#### Scenario: Fahrenheit user calibrates in Celsius
- **WHEN** a user whose preference is Fahrenheit runs a temperature calibration
- **THEN** every temperature in the wizard is shown and entered in Celsius and labelled as such

#### Scenario: Preference survives the wizard
- **WHEN** that user leaves the wizard
- **THEN** temperatures elsewhere in the app are still shown in Fahrenheit

### Requirement: The wizard closes the loop by re-running

After a correction is written, the wizard SHALL re-read the sensor's stored calibration from the machine and SHALL offer another run so the user can confirm the readings now agree. Where a previous cycle exists in the session, the wizard SHALL show how the difference between the machine and the instrument changed.

#### Scenario: Convergence is visible
- **WHEN** the user completes a second cycle
- **THEN** the wizard shows the previous difference and the current one

#### Scenario: Stored calibration is re-read after writing
- **WHEN** a correction has been written
- **THEN** the calibration the wizard displays is the value read back from the machine, not the value it sent

### Requirement: The stored correction is shown; no factory value is claimed

Each wizard SHALL show the correction its sensor currently holds, read from the machine.

It SHALL NOT show a factory value and SHALL NOT offer to restore one. Measured on hardware: the machine answers the read-factory command with the CURRENT stored value, not a distinct factory one — before any write it reported the same number for both, and after a write both moved together. A "Factory" row would therefore mirror the stored row while reading as a safety net that does not exist.

#### Scenario: The stored correction is shown
- **WHEN** the wizard opens with the machine connected
- **THEN** it shows the correction that sensor currently holds, read from the machine

#### Scenario: No factory value is offered
- **WHEN** the user looks for a factory value or a way to return to one
- **THEN** the wizard offers neither

#### Scenario: An unanswered read blocks writing
- **WHEN** the machine does not answer the calibration read
- **THEN** the wizard says the value is unavailable and does not offer to write a correction

### Requirement: The user is told corrections apply gradually

The machine applies a fraction of each requested correction rather than all of it, so agreement takes several runs. The wizard SHALL say so where the user is about to submit and where it invites the next run, so a correct entry that moves the reading only slightly does not read as a failure.

#### Scenario: The entry step says corrections are gradual
- **WHEN** the user has entered a valid instrument reading
- **THEN** the wizard states that the machine applies part of a correction at a time and that several runs are expected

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

### Requirement: Calibration is machine state, not app state

Calibration values SHALL be read from the machine and SHALL NOT be persisted in Decenza settings, included in settings backup or restore, or written to the machine on connect.

#### Scenario: Values survive an app reinstall
- **WHEN** the user reinstalls Decenza and opens the wizard against the same machine
- **THEN** the wizard shows the calibration the machine still holds

#### Scenario: Restore does not write to the machine
- **WHEN** the user restores a settings backup taken from a different machine
- **THEN** no calibration value is written to the connected machine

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
