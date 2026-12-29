# Design

## Context

- Loading a cleaning profile the normal way switches the active recipe off (`RecipeWiringController::shouldDeactivateOnProfileChange`) and deletes unsaved profile edits (`ProfileManager::loadProfile` removes `_current.json`). Activating the recipe afterwards would replace a dialed temperature and yield with the recipe's own.
- Descaling already puts a throwaway profile on the machine without loading it, and `ProfileManager::restoreCurrentProfile()` sends the brew profile back once the machine is idle.
- Cleaning runs are never saved: `MainController::onShotEnded()` returns early for them. It also knows the last step reached.
- The built-in Cleaning/Forward Flush x5 has no weight or volume target and ten timed steps, 140 seconds in all. Its notes are the procedure the page shows.
- A machine operation pushes its page over the current one and pops back afterwards (`OperationNavigationPolicy`).
- Sensor calibration loads a test profile and activates the recipe or profile again on leaving, with extra state in the browser route so a reload remembers what to put back.

## Goals / Non-Goals

**Goals:** use the shipped profiles; the brew setup needs no restoring, because nothing changes it; one page design for every procedure, with less code than the separate pages had.

**Non-Goals:**
- Changing what any procedure does to the machine.
- Flow Calibration, which works from saved shots.
- The machine's own Clean cycle (left out on 2026-07-19).
- Choosing another cleaning profile for the page. Weber Spring Clean and the others still run from Profiles, and count.
- Reminders for descaling, or by date.

## Decisions

### Steam Health joins Maintenance on the Machine tab
Steam Health's text already sends people to clean or descale, and the card that does both is on the Machine tab. The card moves as it is, still reading `CalibrationService`.

### One page for every procedure
`ProcedurePage` is only the look: steps, icon, heading, text, progress, readings, warning, buttons. It knows nothing about the machine. Each page binds to it, and three small helpers hold what several share: `MachineProcedurePage` (features of the connected machine), `MaintenanceRequest` (requests to `MaintenanceService`) and `StandInRun` (runs of a stand-in profile).

### A run shows on the procedure's own page
The host says which stand-in profile the machine has, so `SharedAppNavigation.showMachineOperation` opens that procedure's page instead of Espresso, and the espresso completion overlay stays away. It works the same for a start at the group head, because only the phase matters. Every connected screen shows the run, as for a shot or a descale. A screen that did not start it gets the page as a follower: it can stop the run, leaves when the run ends, and neither puts the profile on the machine nor takes it off.

The first version sent runs to the Espresso page. That page says "make coffee" and has no place for the warnings a hot portafilter needs.

### Descaling and Transport show what the host says
The pages used to work out for themselves whether a cycle had finished, next to `MaintenanceWorkflowCompletion` doing the same on the host. They now show the host's answer only.

### Put a stand-in profile on the machine without loading it
`ProfileManager` gains `setStandIn()` for a built-in profile and `machineProfile()`, which returns it when set and the loaded profile otherwise. Uploading, the stop targets, the group temperature sent to the machine and the shot latch use `machineProfile()`, and so do the shot plan and the Espresso page title. Everything that describes the user's setup keeps reading the loaded profile. Loading any profile clears it. Clearing it calls `restoreCurrentProfile()`.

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
`MaintenanceService` keeps one flag in memory, set by either answer and cleared when the machine wakes or is switched on again. An app restart also clears it, which shows the reminder once more.

### The reminder is a dialog on Home
It shares `HomeReminderDialog` with the next-shot reminder. It first appears after the shot that reaches the count.

## Risks / Trade-offs

- [Coffee brewed with the cleaning profile still on the machine] → Every screen's shot plan says it is a cleaning run, and the host puts the brew profile back on every ending in the spec. A page left open in a browser through a sleep or a disconnect does not ask for the cleaning profile again; it says to open it again.
- [Someone leaves after the first run, with detergent in the group head] → The page shows the second run as not done. It does not stop them leaving.
- [Code that reads the loaded profile during a run and should read the machine's] → The reads in the espresso cycle path are listed above, and the americano case was run on the simulator.
- [People look for Steam Health on the Calibration tab] → Settings search finds it, and the release notes and manual say where it went.
- [The older Cleaning/Forward flush has a 36 ml target and may stop before its last step, so it may not reset the count] → The page uses the x5 profile, which has no target, and Reset count is on the Backflush page.
- [80 shots may not suit everyone, and it is Beanie's default rather than Decent's advice] → It is a setting, and Never turns it off.
- [Never run on a real DE1 before release] → The simulator covers the flows. The group head start, the real pressure cycles, the restored profile, a real descale and a real drain are checked in the next beta.
