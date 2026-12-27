# advisor-next-shot Specification

## Purpose

Lets the user apply the AI advisor's suggested grind, RPM, dose and target weight to the next shot in one tap, undo it, and be reminded on the home screen of the changes only they can make: setting the grinder and weighing the dose.

## Requirements

### Requirement: The AI window offers the advised changes
When the latest reply in an AI conversation window advises a grind setting, grinder RPM, dose or target weight that differs from the next-shot setup, the window SHALL list each such change with its current and advised value, together with an "Update next shot" button. A newer reply SHALL replace the list. The offer SHALL be the same in every AI conversation window, and no setting SHALL turn it off.

#### Scenario: Grind and dose advised
- **GIVEN** the next shot is set to grind 5.0, 18 g in and 36 g out
- **WHEN** a reply advises grind 4.75, dose 18.5 g and target weight 38 g
- **THEN** the window lists grind 5.0 → 4.75, dose 18 → 18.5 g and stop at 36 → 38 g, with "Update next shot"

#### Scenario: Nothing to change
- **WHEN** the latest reply advises no values, only a profile, or only values the next shot already has
- **THEN** no changes are listed and no button is shown

### Requirement: Only usable values are offered
A value that Brew Settings would not accept, or a grind given in words rather than as a setting, SHALL be left out of the list. A note in brackets after a grind setting SHALL be left off it. Advice to change the profile SHALL stay in the conversation text only.

#### Scenario: Grind advised in words
- **WHEN** a reply advises the grind "a touch finer" and a dose of 18.5 g
- **THEN** only the dose is listed

### Requirement: Advice is offered only for the setup it is about
The offer SHALL be shown only while the coffee, profile, equipment and recipe set up for the next shot are those of the shot the window is open for. Continue Chat opens without a shot and SHALL use the last shot named in the conversation, which a follow-up asked there is about. A reply saved from an earlier visit SHALL be offered only when it is about the shot the window is open for, or in Continue Chat about the most recent shot.

#### Scenario: Asking about an old shot of another coffee
- **WHEN** the user asks about a shot made with a different coffee or recipe than the one set up now
- **THEN** the reply is shown without the offer

#### Scenario: A new shot does not bring back old advice
- **GIVEN** the last reply in the conversation was about yesterday's shot
- **WHEN** the user opens AI Advice for today's shot with the same coffee
- **THEN** yesterday's changes are not offered
- **AND** the changes in the next reply are

#### Scenario: Coming back to the advice
- **GIVEN** a reply about the most recent shot advised a finer grind, and the user closed the window without updating
- **WHEN** the user reopens AI Advice for that shot, or opens Continue Chat
- **THEN** the change is offered again

#### Scenario: Continue Chat about another recipe's shot
- **GIVEN** the conversation is about a shot made with one recipe, and a newer shot used another recipe with the same coffee, profile and equipment
- **WHEN** a follow-up in Continue Chat advises a change
- **THEN** the change is offered while the first recipe is active, and not while the other one is

### Requirement: Update next shot applies every listed change at once
Tapping "Update next shot" SHALL immediately set the next shot to all of the listed values, or to none of them if it cannot. Without a tap, the next-shot setup SHALL NOT change. The active recipe SHALL remember the new grind, RPM and dose as it does when they are changed elsewhere. The target weight SHALL change only the current setup.

#### Scenario: Applying with a recipe active
- **GIVEN** a recipe is active and the window lists a new grind, dose and target weight
- **WHEN** the user taps "Update next shot"
- **THEN** the next shot has all three values and the window says "Next shot updated"
- **AND** the recipe keeps the new grind and dose, but not the target weight

#### Scenario: Closing without tapping
- **WHEN** the user closes the window without tapping "Update next shot"
- **THEN** the next-shot setup is unchanged and no reminder appears

### Requirement: An update never reaches a running shot or a setup the user has not seen
"Update next shot" and "Undo" SHALL be unavailable while the machine is making a shot, steam, hot water or a flush. If the setup changed after the list was shown, nothing SHALL be applied and the list SHALL be refreshed.

#### Scenario: A shot is running
- **GIVEN** the offer is open in the web client
- **WHEN** a shot starts on the machine
- **THEN** the button is unavailable until the shot has finished, and the running shot's stop weight is unaffected

#### Scenario: The setup changed on another screen
- **GIVEN** the web client lists grind 5.0 → 4.75
- **WHEN** the tablet sets the grind to 4.9 just before the user taps "Update next shot" in the web client
- **THEN** nothing is applied, and the list shows grind 4.9 → 4.75

### Requirement: Target weight keeps the way the user sets it
When the user brews by ratio, an advised target weight SHALL be applied as the ratio that gives that weight at the new dose. Otherwise it SHALL be applied as grams. When a reply advises a dose and no target weight, a ratio SHALL stay as it is, and the list SHALL show the stop weight that results.

#### Scenario: Brewing by ratio
- **GIVEN** the next shot is 18 g at 1:2
- **WHEN** the user applies a dose of 18.5 g and a target weight of 40.7 g
- **THEN** the next shot is 18.5 g at 1:2.2 and stops at 40.7 g

#### Scenario: Only the dose is advised
- **GIVEN** the next shot is 18 g at 1:2
- **WHEN** a reply advises a dose of 19 g and no target weight
- **THEN** the window lists dose 18 → 19 g and stop at 36 → 38 g

### Requirement: The update can be undone
After an update the window SHALL offer "Undo" until the next-shot setup changes in any other way, a shot starts or the app restarts. "Undo" SHALL restore every value the update changed, including those the recipe remembered, and SHALL withdraw that update's reminder.

#### Scenario: Undoing
- **GIVEN** the user updated the next shot from grind 5.0 to 4.75
- **WHEN** the user taps "Undo"
- **THEN** the next shot and the active recipe are back at grind 5.0, and the change is offered again
- **AND** no reminder appears on the home screen

#### Scenario: Another change was made since
- **GIVEN** the user updated the next shot
- **WHEN** they then change the dose in Brew Settings
- **THEN** "Undo" is no longer offered

#### Scenario: The next shot was pulled
- **GIVEN** the user updated the next shot and pulled it
- **WHEN** they open AI Advice on that shot
- **THEN** the window does not say "Next shot updated" or offer "Undo"

### Requirement: The home screen reminds the user of changes they make by hand
After an update that changed the grind, RPM or dose, the home screen SHALL open a "Before your next shot" dialog the next time the user is on it. The dialog SHALL list only those changes, each with its old and new value, and SHALL NOT list the target weight. It SHALL NOT open when only the target weight changed. If the advice is updated again before the reminder is acknowledged, the dialog SHALL show each change from the value before the first update.

#### Scenario: Grind and dose to change
- **GIVEN** an update changed grind 5.0 → 4.75, dose 18 → 18.5 g and stop at 36 → 38 g
- **WHEN** the user returns to the home screen
- **THEN** the dialog says to set the grinder from 5.0 to 4.75 and to weigh out 18.5 g instead of 18 g, and says nothing about the target weight

#### Scenario: Only the target weight changed
- **WHEN** an update changed only the target weight
- **THEN** no dialog opens

#### Scenario: Two updates before returning
- **GIVEN** the user updated the grind from 5.0 to 4.75, and then from 4.75 to 4.5 after a second reply
- **WHEN** they return to the home screen
- **THEN** the dialog says to set the grinder from 5.0 to 4.5

### Requirement: Only OK closes the reminder
"OK" SHALL be the dialog's only button and the only way for the user to close it. Tapping outside it, pressing Back or Escape, and waiting SHALL NOT close it, and the home screen behind it SHALL NOT respond to taps. "OK" SHALL record that the user has made the changes and SHALL NOT change any setting.

#### Scenario: Tapping outside
- **WHEN** the user taps outside the dialog
- **THEN** it stays open and nothing behind it responds

### Requirement: The reminder waits on the home screen until acknowledged
The dialog SHALL appear only over the home screen, and SHALL be there again on every return, and after an app restart, until it is acknowledged. Acknowledging it on one connected screen SHALL close it on all of them.

#### Scenario: Shot started from the machine
- **GIVEN** the dialog is open
- **WHEN** the user starts a shot from the machine
- **THEN** the shot runs normally with nothing covering the shot screen
- **AND** the dialog is open again when the user returns to the home screen

#### Scenario: Acknowledged in the browser
- **GIVEN** the dialog is open on the tablet and in the web client
- **WHEN** the user taps "OK" in the web client
- **THEN** it closes on both, and the next-shot setup is unchanged

### Requirement: The reminder belongs to the setup it was made for
The reminder SHALL show only while the recipe, coffee and equipment the update was made for are set up, and SHALL wait while others are. A listed value that the next shot no longer has SHALL be left out, and a reminder with nothing left to list SHALL NOT show.

#### Scenario: Switching to another recipe
- **GIVEN** a reminder is waiting for one recipe
- **WHEN** the user activates another recipe, and later the first one again
- **THEN** the dialog is not shown for the other recipe, and is shown for the first

#### Scenario: The grind was changed again by hand
- **GIVEN** a reminder is waiting that lists only a grind of 4.75
- **WHEN** the next shot's grind is set to 4.5 somewhere else in the app
- **THEN** the dialog does not appear

### Requirement: The reminder can be turned off
The AI settings SHALL have a "Remind me to make the AI's changes" switch, on by default. While it is off, no reminder SHALL be recorded or shown, and "Update next shot" and "Undo" SHALL work as before. Turning it off SHALL discard a waiting reminder.

#### Scenario: Turned off
- **GIVEN** the switch is off
- **WHEN** the user updates the next shot with a new grind and returns to the home screen
- **THEN** the next shot has the new grind and no dialog opens

#### Scenario: Turned back on
- **GIVEN** a reminder was waiting when the switch was turned off
- **WHEN** the user turns the switch on again
- **THEN** that reminder does not appear

### Requirement: The AI window says when the next shot already matches
When the latest reply advises at least one usable grind setting, grinder RPM, dose or target weight and the next shot already has them all, the window SHALL say that the next shot is already set to this and list those values. Right after an update it SHALL say "Next shot updated" instead.

#### Scenario: Already set
- **GIVEN** the next shot is set to grind 11.25 and 36 g out
- **WHEN** a reply advises grind 11.25 and target weight 36 g
- **THEN** the window says the next shot is already set to grind 11.25 and stop at 36 g

#### Scenario: Nothing advised
- **WHEN** the latest reply advises no values, or only a profile
- **THEN** the window does not say that the next shot is already set
