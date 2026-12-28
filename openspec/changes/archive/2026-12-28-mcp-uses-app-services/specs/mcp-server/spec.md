## MODIFIED Requirements

### Requirement: Recipe tool family

The `recipe` tool SHALL offer list, get, activate, create, create_from_shot, clone, update, auto_load, archive, restore and delete. Every operation SHALL go through the recipe service the app's screens use, including its checks. Deleting SHALL need confirmation.

#### Scenario: AI saves a dialed-in shot
- **WHEN** an MCP client calls `recipe` action=create_from_shot with a shot id and a name
- **THEN** a recipe is created prefilled from that shot's record and steam snapshot, with provenance recorded

#### Scenario: AI clones a family variant
- **WHEN** an MCP client calls `recipe` action=clone and then action=update to change the milk weight and name
- **THEN** an independent recipe exists and the source recipe is unchanged

#### Scenario: Deleting the active recipe is refused
- **WHEN** an MCP client asks to delete the active recipe and it has shots
- **THEN** the delete is refused and the recipe stays active

### Requirement: Tool arguments have the type their schema declares
Every tool SHALL accept a number sent as text and text sent as a number, and SHALL refuse any other value that is not of the declared type, including inside an object, with nothing written. A number outside the range the schema declares, or a word outside its list, SHALL be refused the same way; brew, steam and hot water temperatures SHALL declare the ranges the app's own controls offer. A call that needs the user's confirmation SHALL run only when `confirmed` is true.

#### Scenario: An empty dose
- **WHEN** a client calls `recipe` action=update with `doseG: null`
- **THEN** the call returns an error naming `doseG` and the recipe keeps its dose

#### Scenario: A grind sent as a number
- **WHEN** a client sends the grind as `8.25` without quotes
- **THEN** the grind is `8.25`

#### Scenario: A steam temperature the app does not offer
- **WHEN** a client sends a pitcher `temperatureC: 255`
- **THEN** the call returns an error naming the 120 to 170 °C range and the pitcher is unchanged

#### Scenario: A drink type that does not exist
- **WHEN** a client calls `recipe` action=create with `drinkType: "cappuccino"`
- **THEN** the call returns an error listing the drink types and no recipe is created

### Requirement: An unanswered machine confirmation is reported as a timeout

When the confirmation on the machine's screen closes without an answer, the reply and the log SHALL say the call was not confirmed before the dialog timed out, distinct from a Deny tap, and nothing SHALL start.

#### Scenario: Nobody answers the dialog
- **WHEN** a client calls `machine` action=start_espresso at a confirmation level that raises the dialog and nobody taps it
- **THEN** after the dialog times out the reply's `error` says so, and nothing starts

## REMOVED Requirements

### Requirement: Connection Status Reports Detection Epoch And Diagnostic Build Code
**Reason**: The build code moved into the status requirement; the epoch is an internal number no client used.
**Migration**: None.

### Requirement: Debug log tools support substring/regex filtering
**Reason**: One requirement now covers the options every log read shares.
**Migration**: See "Log reads share one set of options".

### Requirement: Debug log discloses what its markers do not cover
**Reason**: The census is its own action.
**Migration**: `app` action=log_census.

### Requirement: App debug log supports a minimum-severity filter
**Reason**: One requirement now covers the options every log read shares.
**Migration**: `minLevel` stays on `app` action=log; a shot's log no longer accepts it and ignores nothing silently.

### Requirement: Debug log tools support a tail mode
**Reason**: One requirement now covers the options every log read shares.
**Migration**: None.

### Requirement: Debug log responses carry absolute line numbers
**Reason**: One requirement now covers the options every log read shares.
**Migration**: Read `lines`; the joined `log` string is gone.

### Requirement: Debug log tools support consecutive-line deduplication
**Reason**: One requirement now covers the options every log read shares.
**Migration**: None.

### Requirement: settings_set applies Brew Settings values as brew overrides
**Reason**: Brew values are the next shot's, not settings.
**Migration**: `dialing` action=set_next_shot and clear_next_shot.

### Requirement: settings_get reports Brew Settings state
**Reason**: Brew values are the next shot's, not settings.
**Migration**: `dialing` action=get_next_shot.

### Requirement: settings_get reports the baseline and persist target
**Reason**: Brew values are the next shot's, not settings.
**Migration**: `savedValues` in `dialing` action=get_next_shot.

### Requirement: settings_get reports ratio presets and dose settings
**Reason**: They are rows of the settings table like any other.
**Migration**: `settings` action=get.

### Requirement: profiles_edit_params saves a profile temperature like Update Profile
**Reason**: Temperature is edited like every other profile value: edit, then save.
**Migration**: `profile` action=edit with `firstStepTemperatureC`, then action=save.

### Requirement: machine_start does not take brew overrides
**Reason**: Every tool refuses an argument it does not declare.
**Migration**: `dialing` action=set_next_shot first.

### Requirement: shots_update reaches every field the shot pages edit
**Reason**: Restated for the merged tool.
**Migration**: `shot` action=update.

### Requirement: Resource Link Content Blocks
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "A read links the resources it returns".

### Requirement: Set Scale Connection-Priority Mode Tool
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "The scale link policy is set through devices".

### Requirement: Connection Status Reports Mode And Observe Events
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "Device status reports the scale link".

### Requirement: App debug log session index is cached
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "The index of runs in the app log is cached".

### Requirement: Saving a profile over MCP never replaces another
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "A saved profile never replaces another".

### Requirement: Tea numbers and temperature steps can be cleared over MCP
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "Tea numbers and temperature steps can be cleared".

## ADDED Requirements

### Requirement: Tools are grouped by subject
The server SHALL offer one tool per subject, with the operation as its `action`: `shot`, `recipe`, `profile`, `equipment`, `bag`, `bean_search`, `preset`, `machine`, `machine_status`, `scale`, `devices`, `dialing`, `ai_advisor`, `settings`, `calibration`, `theme`, `mqtt`, `backup`, `app` and `get_agent_file`.

#### Scenario: Listing the tools
- **WHEN** a client calls `tools/list`
- **THEN** it receives those twenty tools

#### Scenario: A requirement that names an earlier tool
- **WHEN** another requirement names a tool from before this grouping
- **THEN** it means the action that replaced it, as below

| Before | Now |
|---|---|
| `shots_*` | `shot`; `shots_get_detail` is action=get, `shots_get_debug_log` is action=debug_log |
| `recipe_*`, `bag_*`, `equipment_*` | `recipe`, `bag`, `equipment` |
| `profiles_*` | `profile`; `profiles_set_active` is action=activate, `profiles_edit_params` is action=edit, the reads are action=get |
| `auto_load` | `profile` or `recipe` action=auto_load |
| `steam_pitcher`, `water_vessel` | `preset` with a `kind` |
| `dialing_get_context`, `dialing_get_grinder_calibration` | `dialing` action=context, action=grinder_calibration |
| `ai_advisor_invoke`, `ai_conversations` | `ai_advisor` |
| `machine_*`, `cup_warmer` | `machine`; its reads and `steam_get_health` are `machine_status` |
| `scale_*`, `devices_*` | `scale`, `devices` |
| `settings_get`, `settings_set` | `settings`; theme, MQTT, backup and calibration values are in those tools |
| `flow_calibration`, `reset_saw_learning` | `calibration` |
| `apply_theme`, `backup_now` | `theme` action=apply, `backup` action=create |
| `debug_get_log`, `debug_get_fds`, `app_get_info` | `app` |

### Requirement: The assistant cannot change its own limits
No tool SHALL change the assistant's access level, its confirmation level or whether MCP is on, nor read or change a password, API key, sign-in, web security or remote access setting. The OpenAI and Anthropic addresses, where a saved key is sent, SHALL be readable and not changeable.

#### Scenario: Turning off confirmations
- **WHEN** a client calls `settings` action=set with `mcpConfirmationLevel`
- **THEN** the call is refused as an unknown setting and the level is unchanged

### Requirement: Nobody approves what cannot run
A call that names no valid action, sends an undeclared or wrong argument (inside an object too), or needs a higher access level SHALL be refused before any confirmation is asked. The refusal SHALL name the argument or the access level needed. `machine` action=stop SHALL never ask.

#### Scenario: A delete at Control access
- **WHEN** a client at Control access calls `recipe` action=delete
- **THEN** the reply says it needs Full access, and no confirmation is asked

#### Scenario: Stopping at the strictest confirmation level
- **WHEN** water is running and a client calls `machine` action=stop with every control set to ask
- **THEN** the machine stops at once

### Requirement: What only some machines have is offered only on those machines
An action for something only some machines have, and the arguments only it takes, SHALL be listed only while the connected machine has it, as the app's machine layer reports. A call to one otherwise SHALL be refused, saying why, with nothing sent to the machine.

#### Scenario: A machine without a cup warmer
- **WHEN** a client lists the tools while the connected machine has no cup warmer
- **THEN** `machine` lists no cup warmer action and no cup warmer argument

#### Scenario: A stale tool list
- **WHEN** a client calls a cup warmer action on a machine without one
- **THEN** the call is refused, naming what is missing

### Requirement: A start uses what the app has selected
A `machine` start action SHALL start what the Home screen would: the active recipe or profile, and the selected steam pitcher, water vessel or flush preset. It SHALL take no brew values.

#### Scenario: A stale client sends a yield
- **WHEN** a client calls `machine` action=start_espresso with a yield
- **THEN** the call returns an error naming the argument, and no shot starts

### Requirement: The next shot is set as Brew Settings sets it
`dialing` action=get_next_shot SHALL report the dose, grind, yield and temperature in effect and the saved values behind them. action=set_next_shot SHALL apply the values sent as Brew Settings' OK does, without starting a shot or editing the profile; `yieldG` and `yieldRatio` together SHALL be refused, and `0` for either SHALL return to the profile's own target. A value outside the Brew Settings range SHALL be refused.

#### Scenario: Dialing a ratio
- **WHEN** the dose is 18 g and a client sends `yieldRatio: 2.5`
- **THEN** the next shot stops at 45 g and the profile's target is unchanged

#### Scenario: Temperature is an override, not a profile edit
- **WHEN** a client sends `temperatureC: 91` on a profile whose first step is 93 °C
- **THEN** the next shot brews 2 °C below the profile's steps and the profile is not marked modified

### Requirement: The next shot returns to its saved values
`dialing` action=clear_next_shot SHALL return the yield and temperature to the recipe's, bag's or profile's, as Brew Settings' Clear does, and SHALL leave the dose and grind as set.

#### Scenario: Clear restores the bean's ratio
- **WHEN** the active bag saves a 1:2 ratio, 40 g was dialed, and a client calls clear_next_shot
- **THEN** the yield is 1:2 again

### Requirement: A profile edit takes the fields its editor has
`profile` action=edit SHALL change the active profile on the machine with the fields the profile's editor shows, and SHALL refuse the whole call, listing those fields, when it names another. The edit SHALL NOT be saved until action=save. Editing or saving while the machine is brewing, steaming or dispensing SHALL be refused.

#### Scenario: A field the editor does not have
- **WHEN** a client sends a D-Flow profile a field only A-Flow has
- **THEN** the call returns an error listing the D-Flow fields and nothing changes

#### Scenario: Changing the temperature
- **WHEN** a client sends `firstStepTemperatureC: 92` on a profile whose first step is 93 °C
- **THEN** every step is 1 °C lower and the profile has unsaved changes

### Requirement: A shot is updated as the shot page updates it
`shot` action=update SHALL accept every shot field the shot pages can set, including the bag, the equipment package and the taste axes. A shot's bean, its Bean Base link and storage dates SHALL be set only by `bagId`, and a `bagId` of 0 or less SHALL clear it. An equipment package or bag that does not exist SHALL be refused.

#### Scenario: Correcting a shot's storage dates
- **WHEN** a client needs a shot to show different storage dates
- **THEN** it sends the `bagId` of a bag carrying those dates, and the shot records that bag's values

### Requirement: Log reads share one set of options
`app` action=log and `shot` action=debug_log SHALL take `filter` (case-insensitive substring, or a pattern when `regex` is true), `dedupe`, `tail`, `offset` and `limit`, applied in that order, and return `lines`, each with its text and absolute line number. `tail` SHALL win over `offset`. The app log SHALL also take `minLevel` and one run's `session`. A collapsed line SHALL carry how many it stands for and the last one's number.

#### Scenario: Only warnings from the current run
- **WHEN** a client calls `app` action=log with `session: -1, minLevel: "WARN"`
- **THEN** only WARN, ERROR and FATAL lines from the latest run are returned

#### Scenario: The end of a filtered log
- **WHEN** a client reads with `filter`, `dedupe` and `tail`
- **THEN** it gets the last lines left after filtering and collapsing

#### Scenario: A level that does not exist
- **WHEN** `minLevel` is `"WARNING"`
- **THEN** the call returns an error listing the levels

### Requirement: The log census says what the log holds
`app` action=log_census SHALL sort every line of the log, or of one run, into registered subsystem markers, other bracketed prefixes, class name prefixes and lines with none, each with its count and the `filter` that finds it, most lines first. An empty census SHALL say why.

#### Scenario: An unreadable log is not reported as an empty one
- **WHEN** the log file is missing or cannot be opened
- **THEN** the reply names the file and says so

### Requirement: Unknown arguments are refused
A tool SHALL refuse an argument it does not declare, naming it and the arguments it takes, with nothing written, unless the tool declares that it accepts others.

#### Scenario: A misspelt argument
- **WHEN** a client calls `bag action=update` with `coffeName`
- **THEN** the call returns an error naming `coffeName` and the arguments the tool takes, and the bag is unchanged

### Requirement: Tools use the app's services
A tool that reads or changes what a screen of the app also reads or changes SHALL do so through the service that screen uses, so both give the same result and refuse the same input. A tool SHALL NOT carry its own copy of a rule the app applies.

#### Scenario: The same shot saved as a recipe
- **WHEN** a shot is saved as a recipe from the recipe wizard without edits, and the same shot through `recipe` action=create_from_shot
- **THEN** both recipes hold the same profile, bag, equipment, dose, yield, temperature and grind

#### Scenario: Merging the grinder an active recipe uses
- **WHEN** a client merges the active recipe's equipment package into another
- **THEN** the recipe stays active on the surviving package

#### Scenario: Searching for a bean the user already has
- **WHEN** a client calls `bean_search` action=search for a coffee in the inventory
- **THEN** the result is that bag with its `bagId`, as the bean picker shows it

### Requirement: A value has one name
A value SHALL have the same name, unit and format in every tool, in arguments and in replies. A change to a recipe, bag, equipment package, preset, profile or shot SHALL reply with it as it now is, unless it was deleted.

#### Scenario: A pitcher's steam flow in a recipe
- **WHEN** a client reads a pitcher's `flowMlPerSec: 0.8` and sends it in a recipe's `steam`
- **THEN** the recipe steams at 0.8 mL/s and reads back `flowMlPerSec: 0.8`

#### Scenario: A renamed D-Flow profile
- **WHEN** a client renames a D-Flow profile without the "D-Flow / " prefix
- **THEN** the reply shows its `editorType` is now `advanced`

#### Scenario: A favorite that already is one
- **WHEN** a client sends `profile` action=favorite with `favorite: true` for a favorite
- **THEN** it stays a favorite

### Requirement: A resource serves the matching tool's answer

The machine, profile and recent-shot resources SHALL serve what the matching tool answers. `machine_status` SHALL emit a `resource_link` content block to its resource beside the inline payload, and no tool SHALL link a resource that cannot be read.

#### Scenario: The active profile as a resource
- **WHEN** a client reads `decenza://profiles/active`
- **THEN** it holds what `profile` action=get returns

#### Scenario: Machine state read emits link
- **WHEN** a client calls `machine_status` action=state
- **THEN** the response includes a `resource_link` referencing `decenza://machine/state`

### Requirement: The scale link policy is set through devices

`devices` action=set_scale_priority_mode SHALL set the persistent backoff policy to `enforce` or `observe`, and SHALL need confirmation. The reply SHALL give the previous mode and say the change applies on the next reconnect. Any other mode SHALL be refused with nothing changed.

#### Scenario: Set observe mode
- **WHEN** a client sets mode `observe` while a scale is connected
- **THEN** the reply says the change applies on the next reconnect, and the current connection is not torn down

#### Scenario: Invalid mode value
- **WHEN** the mode is neither `enforce` nor `observe`
- **THEN** the call is refused and the mode is unchanged

### Requirement: Device status reports the scale link

`devices` action=status SHALL report the scale link's priority, the `backoffMode`, and a bounded list of recent observe events, newest first, each with an ISO 8601 `time`, its `kind`, `triggerKind` and `durationSec`. While the link is latched it SHALL also report what triggered that, when, and the build that classified it.

#### Scenario: Status includes mode
- **WHEN** a client reads the status
- **THEN** it includes `backoffMode` as `"enforce"` or `"observe"`

#### Scenario: No observe history
- **WHEN** nothing has been observed this run
- **THEN** the list of events is empty

### Requirement: The index of runs in the app log is cached
The index of runs in the app log SHALL be cached on the file's size and modification time and rebuilt only when either changes. A file that exists but cannot be read SHALL be logged as a warning.

#### Scenario: Repeated session queries reuse the cached index
- **WHEN** a client calls `app` action=log_sessions twice with no log activity between
- **THEN** the second call reuses the index

#### Scenario: Cache invalidates after new log activity
- **WHEN** lines are appended between two calls
- **THEN** the next call reflects them

### Requirement: A saved profile never replaces another
`profile` SHALL name a new file from its title, and SHALL refuse a title whose file another profile has, with nothing written. Saving without a title SHALL write the active profile's own file, and SHALL be refused for a built-in. Every action that changes the active profile or a file SHALL need confirmation, except copying one and choosing favorites and the auto-load profile. The profile in use SHALL not be deletable, by a client or in the app.

#### Scenario: Save As under a name in use
- **WHEN** a client saves with a title whose file another profile has
- **THEN** the call returns an error and both profiles are unchanged

#### Scenario: Saving a built-in
- **WHEN** the active profile is a built-in and a client saves without a title
- **THEN** the call returns an error and the built-in is unchanged

### Requirement: Tea numbers and temperature steps can be cleared
`bag` SHALL take `0` for `brewTempC` or `leafGramsPer100Ml` as a clear. `profile` action=get and edit SHALL carry `tempStepsEnabled` for Pressure and Flow profiles, and turning it off SHALL set every step to the Start temperature. Sending a later step's temperature without it SHALL turn the steps on.

#### Scenario: Turning temperature steps off
- **WHEN** a client sends `tempStepsEnabled: false` on a profile with steps at 90, 88, 88 and 88 °C
- **THEN** every step is 90 °C and the profile has no 2 second first step
