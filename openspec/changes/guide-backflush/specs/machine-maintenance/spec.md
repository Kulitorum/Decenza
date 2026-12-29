# machine-maintenance Specification Delta

## MODIFIED Requirements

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

## ADDED Requirements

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

### Requirement: The Maintenance card shows the count and controls it

The Maintenance card SHALL show the count against the chosen number, or the count alone when the reminder is off. It SHALL offer **Run now**, which opens the Backflush page, **Reset count**, which starts the count again without running the machine, and a number of shots until the reminder, from 0 (shown as Never) to 200 in steps of 5, with 80 as the default.

#### Scenario: Reminder on
- **WHEN** the count is 57 and the choice is 80
- **THEN** the card reads "57 of 80 shots"

#### Scenario: Reminder off
- **WHEN** the count is 57 and the choice is Never
- **THEN** the card reads "57 shots" and no reminder appears at any count

#### Scenario: Cleaning before it is due
- **WHEN** the count is 57 and the user presses Run now
- **THEN** the Backflush page opens

#### Scenario: Cleaned another way
- **WHEN** the count is 83 and the user presses Reset count
- **THEN** the count is 0 and the machine does not run

### Requirement: Home reminds the user when a backflush is due

When the count reaches the chosen number, Home SHALL show a reminder that names the count and offers **Run now**, which opens the Backflush page, and **Later**. Either choice SHALL close it until the next time the machine wakes, when it SHALL appear again if a backflush is still due. It SHALL appear only on Home, SHALL wait while a next-shot reminder is showing, and SHALL close when the machine starts an operation. An answer on one screen SHALL close it on every connected screen.

#### Scenario: The count is reached
- **WHEN** the choice is 80, the 80th shot is saved and the user returns to Home
- **THEN** the reminder appears

#### Scenario: Later
- **WHEN** the user chooses Later at 80 shots and makes another shot
- **THEN** the reminder does not appear until the machine has slept and woken

#### Scenario: Cleaned after Later
- **WHEN** the user chooses Later at 80 shots and then completes a cleaning run
- **THEN** the machine's next wake shows no reminder

### Requirement: The Backflush page explains the steps

The Backflush page SHALL show all the steps on one page:
1. Put a blind basket with 3 g of espresso machine detergent in the portafilter, lock it in, and run the cleaning.
2. Remove the portafilter, flush until the water is clear, rinse the basket, lock it in without detergent, and run the cleaning again.
3. Remove the portafilter and flush for 20 seconds.

#### Scenario: Opening the page
- **WHEN** the user opens Backflush from the Maintenance card
- **THEN** all three steps are shown at once

### Requirement: The Backflush page runs the built-in cleaning profile

The cleaning SHALL be the built-in Cleaning/Forward Flush x5 profile. A run or flush SHALL show on the page it normally shows on and then return to the Backflush page. The page SHALL mark each of the two runs that reached its last step.

#### Scenario: First run finishes
- **WHEN** the first run reaches its last step
- **THEN** the app returns to the Backflush page, with the first run marked as done

#### Scenario: Run stopped early
- **WHEN** a run is stopped during its third step
- **THEN** the app returns to the Backflush page, and that run is not marked as done

### Requirement: Cleaning runs start the way shots start on that machine

Where the app may start the machine, the Backflush page SHALL have a button to run the cleaning and one to flush, available once the machine is ready. Where the group head starts the machine, the page SHALL tell the user which group head button to press instead. A run SHALL NOT need a connected scale and SHALL NOT stop by weight or volume.

#### Scenario: Group head controls
- **WHEN** the machine starts from its group head and the Backflush page is open
- **THEN** the page asks the user to press the espresso button there, and pressing it runs the cleaning profile

#### Scenario: Saved scale switched off
- **WHEN** a saved scale is not connected and the active recipe stops by weight
- **THEN** the cleaning run starts and is not stopped for the missing scale

### Requirement: Every screen shows that the machine holds the cleaning profile

While the cleaning profile is on the machine for a backflush, the shot plan and the Espresso page SHALL name it instead of the brew profile, on every connected screen.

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

#### Scenario: Closing the app in the middle
- **WHEN** the app closes while the Backflush page is open and starts again
- **THEN** the machine is given the brew profile and the recipe is still active

### Requirement: A cleaning run is not treated as a drink

A run from the Backflush page SHALL NOT be saved to history, open a shot review, start the active recipe's hot water, start steam heating that waits for a shot, skip steps by the brew profile's weights, or change flow calibration or stop-at-weight learning.

#### Scenario: Americano recipe active
- **WHEN** the active recipe adds hot water after its espresso and the user runs the cleaning from the Backflush page
- **THEN** no hot water is dispensed when the run ends
