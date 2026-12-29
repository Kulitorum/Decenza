# machine-maintenance Specification

## Purpose
Covers the machine-maintenance surface in Decenza: a Maintenance card on the Settings → Machine tab that gathers machine upkeep operations in one place. It is the single home for the Descaling Wizard (moved off the Profiles page) and the new Transport Mode, which drains the machine's internal water system for storage or transport by driving the DE1 into the firmware air-purge state. It also defines the Transport machine phase that maps to air purge, its auto-sleep suppression, and connection/operation eligibility for cold starts through the shared maintenance handler.

## Requirements

### Requirement: The system SHALL present a Maintenance card on the Machine settings tab

The Settings → Machine tab SHALL include a Maintenance card directly below the Shot Map card, following the existing card grammar (`Theme.cardBackgroundColor`, `Theme.cardRadius`). The card SHALL list machine maintenance operations, each opening its own page, and at minimum SHALL offer **Backflush**, **Descaling Wizard** and **Transport Mode**. The Steam Health card SHALL be directly below it.

#### Scenario: Maintenance card appears under Shot Map

- **WHEN** the user opens Settings → Machine
- **THEN** a Maintenance card SHALL be visible immediately below the Shot Map card
- **AND** it SHALL offer Backflush, Descaling Wizard and Transport Mode

#### Scenario: Steam Health is with Maintenance

- **WHEN** the user opens Settings → Machine
- **THEN** the Steam Health card SHALL be directly below the Maintenance card
- **AND** the Calibration tab SHALL NOT have one

### Requirement: Maintenance rows are accessible and never icon-only

Each operation row SHALL be a fully accessible control with a role, a name, focus, and a press action. Any emoji SHALL be rendered as an image and paired with a word, never as the sole carrier of meaning.

#### Scenario: Row is exposed to assistive technology

- **WHEN** a screen reader inspects a maintenance row
- **THEN** it SHALL expose a button role, the operation's name, focusability, and a press action

### Requirement: The Descaling Wizard SHALL launch from the Maintenance card and no longer from the Profiles page

The Descaling Wizard SHALL be launched from the Maintenance card's Descaling Wizard row, invoking the existing descaling navigation. The Profiles page launch button (Cleaning/Descale view) SHALL be removed. The placeholder descale-wizard profile, a step-less profile whose tap opened the wizard, SHALL be removed along with its resource registrations and special-case tap handler. Real cleaning profiles SHALL remain unchanged.

#### Scenario: Descale launches from Maintenance

- **WHEN** the user taps Descaling Wizard on the Maintenance card
- **THEN** the existing Descaling page SHALL open and function as before

#### Scenario: Descale button removed from Profiles

- **WHEN** the user opens the Profiles page and selects the Cleaning/Descale view
- **THEN** no Descaling Wizard button SHALL be shown there
- **AND** no placeholder descale-wizard profile SHALL appear in the list

#### Scenario: Real cleaning profiles are unaffected

- **WHEN** the user opens the Cleaning/Descale profile view
- **THEN** the actual cleaning profiles (Forward Flush, Weber Spring Clean, …)
  SHALL still be listed and loadable

### Requirement: The system SHALL provide a Transport Mode that drains the machine for storage or transport

Transport Mode SHALL guide the user through emptying the machine's internal water
system by driving the DE1 into the firmware `AirPurge` state (`0x14`). The guided
page SHALL present three stages: a prepare step with instructions (including
pulling the water tank forward when prompted), a running step that reflects drain
progress, and a completion step confirming the machine is empty and safe to power
off. Leaving the page SHALL restore normal operation.

#### Scenario: User runs Transport Mode to completion

- **GIVEN** the machine has reached ready temperature
- **WHEN** the user starts Transport Mode and follows the prompts
- **THEN** the machine SHALL enter the air-purge drain
- **AND** on completion the page SHALL confirm the machine is empty and can be
  powered off for transport

### Requirement: Air purge SHALL surface as a Transport machine phase that suppresses auto-sleep

The `AirPurge` firmware state SHALL map to a dedicated `Transport` machine phase.
While the machine is in the Transport phase, the app's auto-sleep inactivity
countdown SHALL be paused (the phase SHALL be part of the active-operation set),
so a multi-minute drain cannot be interrupted by auto-sleep — consistent with the
existing treatment of the Descaling and Cleaning phases.

#### Scenario: Auto-sleep does not fire during a drain

- **GIVEN** Transport Mode is running and the machine is in the Transport phase
- **WHEN** the auto-sleep inactivity interval would otherwise elapse
- **THEN** the app SHALL NOT send the machine to sleep while the drain is in
  progress

### Requirement: Transport start SHALL use connection and operation eligibility

Transport Mode SHALL allow starting on a connected machine in idle/heating/ready states, without waiting for Ready. Cold requests SHALL use the existing shared maintenance preparation for older or unknown GHC firmware and request AirPurge directly on native-supporting firmware. Simulation SHALL retain its bypass. Sleep, disconnection and other operations SHALL keep the real-machine Start action unavailable.

#### Scenario: Heating alone does not block a connected idle machine
- **GIVEN** a connected machine is idle/heating and not running another operation
- **WHEN** the user opens Transport Mode
- **THEN** Start SHALL be available before Ready

#### Scenario: Start becomes available once ready
- **GIVEN** the connected machine has reached ready temperature
- **WHEN** the user views the Transport prepare step
- **THEN** Start SHALL be available

#### Scenario: Cold old or unknown GHC firmware uses preparation
- **GIVEN** a connected idle/heating GHC machine with old or unknown firmware
- **WHEN** the user starts Transport
- **THEN** the existing shared maintenance handler SHALL prepare the machine and send AirPurge after it leaves preheat

#### Scenario: GHC status has not been read
- **GIVEN** the machine is heating and firmware is old or unknown
- **AND** GHC hardware status is still unconfirmed
- **WHEN** the user starts Transport
- **THEN** cold preparation SHALL be used conservatively
- **AND** confirmed no-GHC hardware SHALL retain its direct start path

#### Scenario: Supported firmware starts cold directly
- **GIVEN** a connected idle/heating machine on native-supporting firmware
- **WHEN** the user starts Transport
- **THEN** AirPurge SHALL be requested without a preparation profile

#### Scenario: Ineligible machine cannot start
- **GIVEN** a real machine is asleep, disconnected, or running another operation
- **WHEN** the user views the prepare step
- **THEN** Start SHALL be unavailable and the hint SHALL explain connection/wake/operation eligibility

#### Scenario: Simulation retains its start behavior
- **WHEN** the user opens Transport Mode in simulation
- **THEN** the connection/temperature gate SHALL remain bypassed

### Requirement: Transport exit restores the selected brew profile when idle

Leaving or covering Transport SHALL request restoration of the selected brew profile through its normal upload path. Restoration SHALL wait until the device is idle and the UI phase is idle/heating/ready. It SHALL NOT write a brew profile or shot settings over another active operation, including steam warm-up displayed as Heating.

#### Scenario: Returning after a prepared cold drain
- **GIVEN** the shared handler installed a temporary cold-maintenance profile
- **WHEN** the user leaves Transport while the machine is idle/heating/ready
- **THEN** the selected brew profile SHALL be uploaded

#### Scenario: Another operation replaces Transport
- **WHEN** another active operation replaces Transport
- **THEN** Transport's exit SHALL queue profile restoration without writing over that operation
- **AND** the selected brew profile SHALL be restored once the device returns to idle

#### Scenario: Another page covers Transport during preparation
- **GIVEN** cold preparation installed the temporary maintenance profile
- **WHEN** Settings or History covers Transport without destroying it
- **THEN** the deferred start SHALL be cancelled and the selected profile restored while the device is idle

#### Scenario: Steam warm-up replaces Transport
- **WHEN** Steam replaces Transport while the UI reports Heating
- **THEN** profile restoration SHALL remain deferred until the device is idle

### Requirement: Leaving Transport cancels a deferred cold start

Leaving or covering Transport during cold preparation SHALL cancel its deferred AirPurge before navigation/teardown can finish. A later ready notification SHALL NOT revive that request. Cancellation SHALL be idempotent, preserve other pending maintenance operations, and allow a later explicit Transport start. Losing the connection SHALL discard deferred maintenance requests belonging to it.

#### Scenario: Back during cold preparation
- **GIVEN** an old or unknown-firmware GHC machine has a deferred AirPurge
- **WHEN** the user leaves Transport through Back, system navigation or another page
- **THEN** the deferred AirPurge SHALL be cancelled before profile restoration
- **AND** a later ready notification SHALL NOT start that cancelled purge

#### Scenario: Group head starts a competing operation
- **GIVEN** a deferred AirPurge is waiting for cold preparation
- **WHEN** the device reports another operation, even in a heating substate
- **THEN** the deferred purge SHALL be cancelled before state observers run
- **AND** a later ready notification SHALL NOT revive it

#### Scenario: Repeated cancellation or another operation
- **WHEN** Transport exit is handled more than once, or another maintenance request is pending
- **THEN** Transport cancellation SHALL be a no-op for requests other than its deferred AirPurge

#### Scenario: Later explicit start
- **GIVEN** the deferred Transport request was cancelled
- **WHEN** the user later explicitly starts Transport while eligible
- **THEN** the new AirPurge request SHALL be accepted normally

#### Scenario: Connection lost during preparation
- **GIVEN** a maintenance request is deferred on the current connection
- **WHEN** that connection is lost
- **THEN** the deferred request SHALL be discarded
- **AND** later state notifications SHALL NOT start it

### Requirement: The app counts shots since the last cleaning run

The app SHALL count every shot it saves to history from the machine, and SHALL start the count again when a cleaning profile runs to its last step, however that run was started. A cleaning run that stops earlier, and a descaling or calibration profile, SHALL leave the count as it is. Deleting or importing shots SHALL NOT change it. The count SHALL survive a restart and be part of a settings backup.

#### Scenario: A shot is made
- **WHEN** the count is 56 and a shot is saved
- **THEN** the count is 57

#### Scenario: Cleaning from the Profiles page
- **WHEN** the count is 57 and the user loads a cleaning profile and lets it run to its last step
- **THEN** the count is 0

#### Scenario: A cleaning run stopped early
- **WHEN** the count is 57 and a cleaning run is stopped during its third step
- **THEN** the count is still 57

### Requirement: The Maintenance card shows the count and the Backflush page controls it

The Maintenance card SHALL list Backflush with the same kind of row as Descaling and Transport, showing the count against the chosen number, or the count alone when the reminder is off. The row opens the Backflush page. Before the first run, the page SHALL offer **Reset count**, which starts the count again without running the machine, and a number of shots until the reminder, from 0 (shown as Never) to 200 in steps of 5, with 80 as the default.

#### Scenario: Reminder on
- **WHEN** the count is 57 and the choice is 80
- **THEN** the card reads "57 of 80 shots since the last cleaning"

#### Scenario: Reminder off
- **WHEN** the count is 57 and the choice is Never
- **THEN** the card reads "57 shots since the last cleaning" and no reminder appears at any count

#### Scenario: Cleaning before it is due
- **WHEN** the count is 57 and the user taps the Backflush row
- **THEN** the Backflush page opens

#### Scenario: Cleaned another way
- **WHEN** the count is 83 and the user presses Reset count
- **THEN** the count is 0 and the machine does not run

### Requirement: Home reminds the user when a backflush is due

When the count reaches the chosen number, Home SHALL show a reminder that names the count and offers **Run now**, which opens the Backflush page, and **Later**. Either choice SHALL close it on every screen until the machine next wakes or is switched on. It SHALL appear only on Home, SHALL wait while a next-shot reminder is showing, and SHALL close when the machine starts an operation.

#### Scenario: The count is reached
- **WHEN** the choice is 80, the 80th shot is saved and the user returns to Home
- **THEN** the reminder appears

#### Scenario: Later
- **WHEN** the user chooses Later at 80 shots and makes another shot
- **THEN** the reminder does not appear until the machine has slept and woken

#### Scenario: Cleaned after Later
- **WHEN** the user chooses Later at 80 shots and then completes a cleaning run
- **THEN** the machine's next wake shows no reminder

### Requirement: Maintenance and calibration procedures share one page design

Backflush, Descaling, Transport, Piston Purge, Built-in Scale Calibration and each sensor calibration SHALL use one page design. It SHALL list the procedure's steps, marking those done and the current one, and SHALL show only the current step's instructions, or the run in progress with the machine's live values. What can go wrong in a step SHALL be shown with that step. Where the screen is too narrow for the list, the page SHALL say which step it is and how many there are.

#### Scenario: On a tablet
- **WHEN** the user opens a procedure with several steps
- **THEN** all its steps are listed, the first is marked as current, and only its instructions are shown

#### Scenario: On a phone
- **WHEN** the screen is too narrow for the list
- **THEN** the page says "Step 1 of 3" above the instructions

### Requirement: The Backflush page guides the user through the steps

The Backflush page SHALL guide the user through these steps, moving on when the machine has finished each:
1. Put a blind basket with 3 g of espresso machine detergent in the portafilter, lock it in, and run the cleaning.
2. Remove the portafilter, flush until the water is clear, rinse the basket, lock it in without detergent, and run the cleaning again.
3. Remove the portafilter and flush for 20 seconds.

#### Scenario: Opening the page
- **WHEN** the user opens Backflush from the Maintenance card
- **THEN** the first step is current

#### Scenario: The last flush
- **WHEN** both runs are done, the user's flush is set to 10 seconds, and the user flushes once
- **THEN** the page asks for another 10 seconds, and after a second flush says the group head is clean

### Requirement: The Backflush page warns about the portafilter

During a run the page SHALL tell the user to leave the portafilter locked in until the machine stops, and after one that the portafilter comes out hot and may hold water with detergent.

#### Scenario: Between the runs
- **WHEN** the first run has finished
- **THEN** the page warns that the portafilter comes out hot and may hold water with detergent

### Requirement: The Backflush page runs the built-in cleaning profile and shows the run

The cleaning SHALL be the built-in Cleaning/Forward Flush x5 profile. A run SHALL show on the Backflush page and SHALL NOT open the Espresso page, whether the app or the group head started it, and a flush SHALL NOT take a screen off the Backflush page. During a run the page SHALL show the profile's name for the current step, which of the five cycles it belongs to, the time left, the pressure, the flow and a Stop button. It SHALL count only runs that reached the last step.

#### Scenario: During a run
- **WHEN** the machine is at the profile step "Pause 2"
- **THEN** the page shows "Pause 2" and "Cycle 2 of 5"

#### Scenario: Started at the group head
- **WHEN** the Backflush page is open and the user presses the group head's espresso button
- **THEN** the run shows on the Backflush page

#### Scenario: Another screen
- **WHEN** the user starts a run in a browser while the tablet shows Settings
- **THEN** the tablet shows the run on the Backflush page, with Stop, and returns to Settings when it ends

#### Scenario: First run finishes
- **WHEN** the first run reaches its last step
- **THEN** the page shows the second step, with the first marked as done

#### Scenario: Run stopped early
- **WHEN** a run is stopped during its third step
- **THEN** the page shows the same step again, not marked as done

### Requirement: Cleaning runs start the way shots start on that machine

Where the app may start the machine, the Backflush page SHALL have a button to run the cleaning and one to flush, available once the machine is ready. Where the group head starts the machine, the page SHALL tell the user which group head button to press instead. A run SHALL NOT need a connected scale and SHALL NOT stop by weight or volume.

#### Scenario: Group head controls
- **WHEN** the machine starts from its group head and the Backflush page is open
- **THEN** the page asks the user to press the espresso button there, and pressing it runs the cleaning profile
- **AND** for the last flush the page names only the flush button

#### Scenario: Saved scale switched off
- **WHEN** a saved scale is not connected and the active recipe stops by weight
- **THEN** the cleaning run starts and is not stopped for the missing scale

### Requirement: Every screen shows that the machine holds the cleaning profile

While the cleaning profile is on the machine for a backflush, the shot plan SHALL name it instead of the brew profile, on every connected screen.

#### Scenario: Home on another screen
- **WHEN** the Backflush page is open in a browser and the tablet shows Home
- **THEN** the tablet's shot plan says it is a cleaning run with no coffee in the portafilter

### Requirement: The brew setup is untouched by a backflush

The active recipe, profile, bag, dialed dose, grind, temperature and yield, and unsaved profile edits SHALL be the same after a backflush as before it. The machine SHALL be given the brew profile back once it is idle after any of these: the second run reaches its last step, the user leaves the Backflush page, the user chooses a recipe or profile, the machine sleeps or disconnects, or the machine starts steam or hot water.

#### Scenario: Dialed recipe with unsaved profile edits
- **WHEN** a recipe is active with a dialed temperature and an edited, unsaved profile, and the user completes a backflush
- **THEN** the recipe is still active, the dialed temperature and the edits are still there, and the machine holds that profile

#### Scenario: Browser closed in the middle
- **WHEN** the browser showing the Backflush page is closed after the first run and the machine later sleeps
- **THEN** the machine has the brew profile when it wakes

#### Scenario: Page left open overnight
- **WHEN** the Backflush page is left open in a browser, and the machine sleeps and wakes
- **THEN** the machine keeps the brew profile, and the page asks the user to open it again to go on

#### Scenario: Closing the app in the middle
- **WHEN** the app closes while the Backflush page is open and starts again
- **THEN** the machine is given the brew profile and the recipe is still active

### Requirement: A cleaning run is not treated as a drink

A run from the Backflush page SHALL NOT be saved to history, open a shot review, start the active recipe's hot water, start steam heating that waits for a shot, skip steps by the brew profile's weights, or change flow calibration or stop-at-weight learning.

#### Scenario: Americano recipe active
- **WHEN** the active recipe adds hot water after its espresso and the user runs the cleaning from the Backflush page
- **THEN** no hot water is dispensed when the run ends
