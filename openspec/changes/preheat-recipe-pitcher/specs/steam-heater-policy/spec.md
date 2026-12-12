## MODIFIED Requirements

### Requirement: Two independent steam heater settings

The system SHALL expose two independent boolean settings in Settings → Machine → Steam, replacing the single `keepSteamHeaterOn` boolean:

- **Keep warm when idle** — whether the steam heater is warm when nothing else has an opinion.
- **Let the recipe decide** — whether the selected pitcher controls heat even when Keep warm when idle is off.

They SHALL be independently settable. Both SHALL default to on, for a fresh install and for an installation that already has settings.

#### Scenario: Both on
- **WHEN** both settings are on, no recipe is active
- **THEN** the steam heater is warm while the machine is awake

#### Scenario: An existing user gets the recipe behaviour on upgrade
- **WHEN** an installation with existing settings is migrated
- **THEN** Let the recipe decide is on, so a parked recipe with no pitcher turns the steam heater off

#### Scenario: Baseline warm, recipe ignored
- **WHEN** Keep warm when idle is on, Let the recipe decide is off, and a recipe with no pitcher is active
- **THEN** the steam heater stays warm — the recipe has no effect on the heater

#### Scenario: Baseline warm, recipe allowed to decide
- **WHEN** both settings are on and a recipe with no pitcher is active
- **THEN** the steam heater is off

#### Scenario: Baseline cold, recipe allowed to decide
- **WHEN** Keep warm when idle is off, Let the recipe decide is on, and a recipe without a delay selects a real pitcher before the first shot
- **THEN** the steam heater starts warming immediately

#### Scenario: Both off
- **WHEN** both settings are off
- **THEN** the steam heater is off until the user starts a steam operation, whatever recipe is active

### Requirement: Permission and veto model

The steam heater SHALL be warm if and only if permission is granted AND no veto applies. A veto SHALL be either the effective pitcher being the "Heater off" entry, or the transient steam-off toggle. Permission granted by a state SHALL persist while that state holds. Permission granted by an event SHALL be revoked when the machine returns to Idle.

#### Scenario: A veto beats permission
- **WHEN** Keep warm when idle is on and the standing pitcher is "Heater off"
- **THEN** the steam heater is off

#### Scenario: Selecting a recipe lifts a veto
- **WHEN** Keep warm when idle is on, Let the recipe decide is on, the standing pitcher is "Heater off", and a recipe carrying a real pitcher is activated
- **THEN** the steam heater becomes warm, and stays warm while that pitcher remains selected

#### Scenario: Selecting a real pitcher does not warm a cold machine
- **WHEN** both settings are off, no recipe is active, the "Heater off" entry is selected, and the user selects a real pitcher
- **THEN** the veto is removed but the heater stays off, because nothing granted permission

#### Scenario: Selecting a real pitcher resumes a permitted heater
- **WHEN** Keep warm when idle is on, the "Heater off" entry is selected, and the user selects a real pitcher
- **THEN** the heater warms, to that pitcher's temperature

#### Scenario: Event permission is revoked at Idle
- **WHEN** Keep warm when idle is off, Let the recipe decide is on, an explicit steam operation has warmed the heater with Heater off selected, and the machine returns to Idle
- **THEN** the steam heater is turned off again

#### Scenario: State permission survives Idle
- **WHEN** Keep warm when idle is on and the machine returns to Idle after a shot
- **THEN** the steam heater stays warm

#### Scenario: Starting a steam operation always heats
- **WHEN** both settings are off and the user starts a steam operation
- **THEN** the steam heater is commanded on

#### Scenario: Recipe selection that lifts no veto changes nothing

- **WHEN** both settings are off and a recipe is activated
- **THEN** the steam heater SHALL stay off

### Requirement: Permission SHALL come from exactly three sources

Permission SHALL come from exactly three sources: Keep warm when idle while the machine is awake; Let the recipe decide, while a real pitcher is selected and no first-shot delay is pending; and the user starting a steam operation. Starting espresso SHALL clear a pending delay without overriding Heater off.

#### Scenario: Recipe activation alone grants nothing

- **WHEN** both settings are off and a recipe carrying a real pitcher is activated
- **THEN** the steam heater SHALL stay off

### Requirement: Recipe selection SHALL re-resolve the effective pitcher and veto

Selecting a recipe SHALL re-resolve the effective pitcher immediately, so a veto MAY be applied or lifted. With Let the recipe decide on, selecting a real pitcher SHALL heat to its target immediately unless a first-shot delay is pending. Selecting Heater off SHALL stop heating.

#### Scenario: A real pitcher may stay selected while the heater is off

- **WHEN** both settings are off and a real pitcher is selected
- **THEN** the pitcher SHALL remain selected and the heater SHALL be off

#### Scenario: First-shot delay resets
- **WHEN** the machine sleeps or disconnects while a delayed recipe is active
- **THEN** it SHALL wait for the first shot again on wake or reconnect

#### Scenario: A delayed recipe stays warm through idle
- **WHEN** the first shot has started and a steam session ends with the same real pitcher selected
- **THEN** the heater SHALL stay warm, including after a profile upload

#### Scenario: Restore an espresso or remove its pitcher
- **WHEN** a pitcherless recipe is restored, loses its pitcher in an edit, or becomes subject to recipe control
- **THEN** recipe control selects Heater off before pushing settings

#### Scenario: Auto-load during descaling cooldown
- **WHEN** a recipe with a pitcher is auto-loaded during the descaling cooldown
- **THEN** the heater stays off until the hold is released or the user explicitly starts steam

#### Scenario: First shot clears queued commands
- **WHEN** an espresso start discards stale Bluetooth commands
- **THEN** the first-shot heater target is queued after cleanup and a dropped settings write cannot suppress an identical retry
