# Design

## Context

- `add-bengle-machine` provides the machine-model layer, the Bengle's folder in it and the simulated Bengle. This change adds features to that folder.
- References: Decaid `c32f64fb` (`doc/device-notes/bengle.md` and the capability files beside `unified_de1.dart`) and de1app `913c72d5` (`de1plus/bengle.tcl`, `de1_comms.tcl` from line 1370). Decaid's notes are the fuller source.
- Auto-Wake and Auto-Sleep live on the Screensaver tab, in `SettingsAutoWake` and `autoSleepMinutes`. The app enforces both, so today they need a running tablet.

### Registers

| Feature | Register | Meaning |
|---|---|---|
| Cup warmer | 0x803874 | target, C, 0 to 80, kept |
| | 0x8038AC | on/off, off after each power cycle |
| | 0x8038CC | plate temperature x 10; 0 or less is no reading (Decaid only) |
| | 0x8038B8 | sensor fault (de1app only) |
| | 0x8038D0 / D4 / D8 | warm before wake: on, lead minutes (0 to 120), heating now (the last is Decaid only) |
| Lights | 0x803890 / 94 | front, rear: shown now |
| | 0x803898 / 9C / A0 / A4 | front awake, rear awake, front asleep, rear asleep: kept |
| Schedule | 0x8038BC | sleep after idle minutes without an app, 0 to 240, 0 = never |
| | 0x8038C0 | clock: seconds since Sunday 0:00 local |
| | 0x8038C4 | add a period: `day << 22 \| start minute << 11 \| end minute`, Sunday = 0, at most 32 |
| | 0x8038C8 | 0 clears and disables, 1 enables |
| Scale calibration | 0x803880 / 84 / 88 | command, state, weight |
| Piston purge | 0x803970 | features the machine supports; bit 0x02 is the purge |
| | 0x803858 | features the app uses; bit 0x04 is the purge |
| | 0x803994 | purge status: required, cause, stage, last result |
| | state 0x17 | purge running |

## Goals / Non-Goals

**Goals:**

- Each feature is its own small interface and Bengle file in the layer, one controller and one screen. Removing or changing one touches no other.
- The machine is the only store for what it keeps itself.

**Non-Goals:**

- A Decenza copy of colours, cup warmer settings or calibration.
- Cup warmer, light or purge widgets for the home screen layouts.
- Purge or scale calibration over MCP. Both need someone at the machine.

## Decisions

### 1. One feature, one entry in the layer

```
BengleModel
   |-- cupWarmer()         registers <-> on, target, plate, fault, warm-ahead
   |-- lights()            registers <-> four colours, preview
   |-- schedule()          periods, clock, idle minutes -> register writes
   |-- scaleCalibration()  commands, packed state -> step, sensor, seconds, problem
   `-- pistonPurge()       support bits, status bytes -> required, stage, result
```

Each follows the rules set by `add-bengle-machine`: pure translation, null on a machine without it. A small controller per feature in `src/machine/features/` holds the live values, exposes them to QML and the web client, and sends writes through `DE1Device`. The isolation check needs no new exceptions, because controllers ask the layer and never name the Bengle.

*Alternative:* one `BengleController` for everything. Fewer files, but five unrelated features would share one class, and it would name the machine rather than the ability.

### 2. Availability is a settings condition

`SettingsSearchRegistry.conditions` gains one name per feature, bound to whether the connected machine has it, following the rule and the first such condition from `add-bengle-machine` (its design 12). Cards declare `availability` with that name, and search honours it.

### 3. Cup warmer: the app never turns it on by itself

The references disagree. de1app stores the switch and sends it on every connection; Decaid leaves it off. Decenza follows Decaid: the machine deliberately forgets the switch at power-off, and a hot plate should not come on because a tablet reconnected. The target and warm-ahead settings are kept by the machine and read from it. The range (20 to 80 C) and the proposed 70 C are de1app's.

Write order follows both references. Lead time goes before switching warm-ahead on; switching off goes before a new lead time. The plate temperature is polled every 2 s while the card is visible, as in de1app, and not otherwise.

### 4. Lights: save writes one colour, preview writes two

- A save writes only the chosen colour. de1app and Decaid write all four, which would undo a change another device had just made.
- A preview goes to the "shown now" registers. Older firmware may save those, so a preview is sent when a drag ends rather than during it, and repeats are skipped.
- Closing the picker reads the saved colours again and shows the pair for the machine's current state.
- The existing `ColorEditor` is reused.
- Decaid keeps an unread colour as "unknown" rather than black. The same rule applies here.

### 5. Schedule: one function builds what the machine holds

A pure function takes the Auto-Wake days, Stay awake and Auto-Sleep and returns the periods. Order on the wire, as in both references: clear, set clock, send periods, enable if there are any.

- **Length without Stay awake.** de1app sends one-minute periods and lets the idle time end them; Decaid sends 240 minutes. Warm-ahead heating ends with the period, so one minute would turn the plate off at the moment of waking. The Auto-Sleep time keeps the plate warm for as long as the app would keep the machine awake.
- **Clock.** The machine has no battery-backed clock and may stay connected for weeks. It is set on connection and with each sleep the app sends, the last moment before the machine needs it. Over Bluetooth the sleep overtakes the clock in the send queue, so the machine gets the clock right after it. de1app uses a 30-minute timer instead.
- **A sleep empties the app's send queue,** so a schedule the machine has not confirmed yet is sent again whole with it, instead of the clock alone.
- The machine acts on the idle minutes only while no app is connected (Decaid's notes), so the two never compete.
- Both the app and the machine may wake it at the same minute. The app sends its own only to a sleeping machine, so an awake one gets nothing.

### 6. Scale calibration trusts the machine's state, not the command

The state is one packed register: step, sensor, sub-step, seconds left and problem. A command can be refused silently, so the controller reads the state before and after, and treats an unchanged step as refused. The weight is read back before the machine measures with it, so a lost write cannot save a wrong calibration. The page's frame (`MachineProcedurePage.qml`) is shared with the piston purge.

### 7. Piston purge: ask, opt in, then follow

- On connection: read the supported features; if the purge bit is set, write the app's bit; then read the status. The machine starts using state 0x17 only after the app's bit is written.
- **Only bit 0x04 is written.** Decaid also sets 0x01, which promises regular "user present" messages. Decenza sends none, so claiming it would be wrong.
- The machine's state says that a purge runs and at which stage. The status register says whether one is required and how the last one ended. It is read again when a purge ends and when the machine says that one is needed. "Required" is cleared only by a fresh answer.
- **The second answer after a start or an end decides,** as the first can still describe the moment before. The open page asks every second while an answer is awaited, so the controller has no timer. The same polling follows the requirement while it outlasts the run and the machine parks.
- A refused start can leave the last result as it was. So the status from before the start is kept, and "did not start" is reported unless a different result has appeared.
- State 0x17 becomes a machine phase of its own, treated as an operation. That pauses auto-sleep, as for Transport. Its sub-states are numbered like those of the other states but mean something else, so a sub-state is named together with its state.
- **Reconnecting sends no wake if the purge was running.** The app otherwise requests Idle on connection, which would stop it. USB is the usual connection for a Bengle, and the USB transport sends an Idle of its own on connection, so there a purge still ends. Kept on purpose: Jeff is fine with a USB connection waking the machine.
- The notice uses the app's existing pop-up queue, and the same text stays on the Maintenance card.

### 8. Logging: the wire once, the meaning per feature

An owner's log is the only way to see a real Bengle. It needs two layers, both under `[DE1]`, so one filter returns the whole story.

- **The wire, in `DE1Device`, for every register.** Writes, failed reads and abandoned writes are logged there already. Answers are not: a register without its own branch in `parseMMRResponse()` leaves no trace. Each answer to a read the app sent is now logged with name, raw number and unit, at DEBUG. Unchanged repeats are dropped with `LogCollapse`, so polling stays quiet.
- **The meaning, in each controller,** tagged with the feature. INFO: what the machine reported on connection, and the outcome of each thing the user or the app asked for. WARN: refused, unanswered, unknown, or a value that differs from the one sent. Packed registers keep their raw number beside the decoded words.

A value the machine keeps is read back after it is written, which is what makes "sent 60, machine holds 0" possible. That includes the idle minutes, the clock and the schedule's on/off: Decaid's register table (`doc/plans/archive/bengle-feature-completion/`) lists them as readable, though neither app reads them. The wake periods are logged as days and times when sent; what reading that register returns is not documented.

The same document says an older Bengle build never answers a read of a register it lacks and ignores a write to it. So a feature whose first read goes unanswered is logged as not answered, and is not polled.

Machine states and sub-states without a name are logged with their number; today both print "Unknown".

*Alternative:* log lines written in each controller only. Five places would word the same register traffic, and the next feature would forget it.

## Risks / Trade-offs

- **[Untested on hardware]** → Bytes are tested against the references, and the simulated Bengle models each feature. Every feature reads the machine's state back, shows it and logs it, so a command that did nothing is visible on the screen and in a submitted log.
- **[Scale calibration and piston purge rest on one reference]** → Unknown values are shown as unknown with their number, and logged raw (decision 8).
- **[Only bit 0x04 is untested]** (Decaid always sends both) → The support check, the bit written and the status are logged. If a machine does not honour it, Piston Purge reports that it could not start and nothing else is affected.
- **[A wrong schedule wakes a machine nobody is watching]** → Clearing always comes first, so a partial write leaves fewer wake times, never old ones.
- **[Two apps on one machine]** → The last one connected sets the schedule. The other features show what the machine holds.
