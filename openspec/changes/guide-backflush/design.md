# Design

## Context

- Loading a cleaning profile the normal way switches the active recipe off (`RecipeWiringController::shouldDeactivateOnProfileChange`) and deletes unsaved profile edits (`ProfileManager::loadProfile` removes `_current.json`). Activating the recipe afterwards would replace a dialed temperature and yield with the recipe's own.
- Descaling already puts a throwaway profile on the machine without loading it, and `ProfileManager::restoreCurrentProfile()` sends the brew profile back once the machine is idle.
- Cleaning runs are never saved: `MainController::onShotEnded()` returns early for them. It also knows the last step reached.
- The built-in Cleaning/Forward Flush x5 has no weight or volume target and ten timed steps, 140 seconds in all. Its notes are the procedure the page shows.
- A machine operation pushes its page over the current one and pops back afterwards (`OperationNavigationPolicy`). A page that is not itself an operation page is therefore returned to with no new code.

## Goals / Non-Goals

**Goals:** use the shipped profile and the existing Espresso and Flush pages; the brew setup needs no restoring, because nothing changes it.

**Non-Goals:**
- A separate running screen, or a wizard that moves from step to step.
- The machine's own Clean cycle (left out on 2026-07-19).
- Choosing another cleaning profile for the page. Weber Spring Clean and the others still run from Profiles, and count.
- Reminders for descaling, or by date.

## Decisions

### Steam Health joins Maintenance on the Machine tab
Steam Health's text already sends people to clean or descale, and the card that does both is on the Machine tab. The card moves as it is, still reading `CalibrationService`.

### One page of steps, not a wizard
The page is instructions, a button to run the cleaning, one to flush, and Done. The run itself is an ordinary espresso cycle, so the Espresso page already shows its graph, steps, time and Stop. A guide with its own running screen was drafted first; it needed its own navigation and completion handling to show less than the Espresso page does.

### Put the cleaning profile on the machine without loading it
`ProfileManager` gains an optional cleaning profile and `machineProfile()`, which returns it when set and the loaded profile otherwise. Uploading, the stop targets, the group temperature sent to the machine and the shot latch use `machineProfile()`, and so do the shot plan and the Espresso page title. Everything that describes the user's setup keeps reading the loaded profile. Loading any profile clears it. Clearing it calls `restoreCurrentProfile()`.

It is never written to disk, so a restart sends the brew profile again.

*Alternative: load it, then put everything back.* That means saving and restoring the recipe, steam pitcher, dialed values and unsaved edits, and persisting all of it in case the app closes. Rejected as more code with more ways to miss something.

### The host decides when it is over
A closed browser never says goodbye, and a cleaning profile left behind would run on the next coffee. `MaintenanceService` on the host clears it on every ending the spec lists. No timers.

### The recipe stays active, so its steps are held off
Loading used to protect the user here by switching the recipe off. These must now ask what the machine is running:
- `DrinkSequenceController` starts an americano's hot water after any espresso, including one started at the group head. The function that gives it the active recipe returns none during a cleaning run.
- `SteamHeaterPolicy::espressoStarted()` is not called for one.
- The missing-scale check and the MQTT maintenance flag in `MainController` read `machineProfile()`.
- The step exit weights set up in `main.cpp` at the start of a cycle read `currentProfile()` just after the latch. They read `shotProfile()` instead.

### One place decides a cleaning run finished
In `onShotEnded()`'s maintenance branch, a `cleaning` profile that reached its last step resets the count and emits `cleaningRunFinished`. The Backflush page marks its runs from that signal alone.

A run stopped during the last step counts as finished. By then every flush but the last rest is done.

### A counter, not a query
`SettingsHardware` holds the count and the reminder choice. The count goes up where a shot is confirmed saved. Counting history rows since a date was considered; it needs a database read, a made-up starting date for existing users, and changes when shots are deleted or imported. Existing users start from 0, so nobody is reminded on the day they update. Both are ordinary preferences, so **Reset count** and the AI `settings` tool need nothing of their own.

### Later lasts until the machine wakes
`MaintenanceService` keeps one flag in memory, set by either answer and cleared when the machine leaves Sleep. An app restart also clears it, which shows the reminder once more.

### The reminder is a dialog on Home
It follows `NextShotReminderDialog`. It first appears after the shot that reaches the count.

## Risks / Trade-offs

- [Coffee brewed with the cleaning profile still on the machine] → Every screen's shot plan says it is a cleaning run, and the host puts the brew profile back on every ending in the spec.
- [Someone leaves after the first run, with detergent in the group head] → The page shows the second run as not done. It does not stop them leaving.
- [Code that reads the loaded profile during a run and should read the machine's] → The reads in the espresso cycle path are listed above, and the tests cover the americano, missing-scale and step-weight cases.
- [People look for Steam Health on the Calibration tab] → Settings search finds it, and the release notes and manual say where it went.
- [The older Cleaning/Forward flush has a 36 ml target and may stop before its last step, so it may not reset the count] → The page uses the x5 profile, which has no target, and Reset count is on the card.
- [80 shots may not suit everyone, and it is Beanie's default rather than Decent's advice] → It is a setting, and Never turns it off.
- [Never run on a real DE1 before release] → The simulator covers the flow. The group head start, the real pressure cycles and the restored profile are checked in the next beta.
