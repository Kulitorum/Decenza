# layout-machine-status-widget Specification

## Purpose
Merges the legacy `connectionStatus` widget into `machineStatus` so the layout system offers a single widget for machine phase and offline state, with existing `connectionStatus` items in saved layouts and default layouts migrated to render as `machineStatus` transparently.

## Requirements

### Requirement: Machine status is the single status widget

The `connectionStatus` widget SHALL be merged into `machineStatus`: they render the same `MachineStatusItem`, which shows the machine's phase and "Disconnected" when offline (subsuming the old Online/Offline display). The palette SHALL offer a single widget. Existing layouts referencing `connectionStatus` SHALL continue to work.

#### Scenario: connectionStatus renders as machine status

- **WHEN** a layout contains a `connectionStatus` item (old config) or it is selected as a palette widget
- **THEN** it SHALL render the machine-status widget (phase + offline state), not a separate Online/Offline widget

#### Scenario: Single palette entry

- **WHEN** a user browses the widget palette in either editor
- **THEN** only one machine/connection status widget SHALL be offered (no separate "Connection" widget)

#### Scenario: Default layouts updated

- **WHEN** a fresh install uses the default layout
- **THEN** the status bar and center-status zones SHALL use `machineStatus`

### Requirement: Machine status counts down a warm-up

While the machine heats after leaving Sleep, the `machineStatus` widget SHALL show the time left until Ready beside "Heating", as minutes and seconds, in the app and in the web client. It SHALL count down from the median of this machine's recorded warm-ups that started within 10 °C of the first group temperature reported, or, with none, from the time the latest colder one still needed at that temperature. With neither, or no time left, it SHALL show "Heating" alone.

#### Scenario: A warm-up like an earlier one

- **WHEN** the machine leaves Sleep at 22 °C and a recorded warm-up started at 20 °C and took 130 seconds
- **THEN** the widget SHALL count down from 2:10 beside "Heating"

#### Scenario: First warm-up

- **WHEN** no warm-up has been recorded with a starting temperature
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: Half-warm machine with only cold starts recorded

- **WHEN** the machine leaves Sleep at 55 °C and the latest colder warm-up began to warm after 15 seconds, passed 55 °C at 65 seconds and was Ready at 130
- **THEN** the widget SHALL count down from 1:20 beside "Heating"

#### Scenario: Colder than every recorded warm-up

- **WHEN** the machine leaves Sleep at 20 °C and every recorded warm-up started near 55 °C
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: Warm-up takes longer than expected

- **WHEN** the time left reaches zero while the machine is still heating
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: App connects partway through a warm-up

- **WHEN** the first report on a connection indicates group heating and the latest saved curve covering the first valid group temperature passed that temperature at 65 seconds and reached Ready at 130 seconds
- **THEN** the widget SHALL count down from 1:05 without adding the startup delay
- **AND** the app SHALL leave the recorded warm-ups unchanged, including when Ready is reached

#### Scenario: No saved curve covers the current group temperature

- **WHEN** the app connects during heating without a recorded curve spanning the first valid group temperature
- **THEN** the widget SHALL show "Heating" alone and the app SHALL NOT record the partial warm-up

### Requirement: Finished warm-ups are recorded with their starting temperature

When a warm-up reaches Ready, the app SHALL record its duration with its starting group temperature, and the times at which the group began to warm, passed each further 10 °C and was Ready, keeping the last ten. A warm-up interrupted by sleep, a disconnect, a tank refill or an operation, and a machine that is Ready within a second of waking, SHALL NOT be recorded.

#### Scenario: The next countdown uses the last warm-up

- **WHEN** a warm-up that started at 22 °C reaches Ready after 140 seconds, and the machine later sleeps, cools and wakes at 21 °C
- **THEN** the countdown SHALL include the 140 seconds in its median

#### Scenario: Warm-up cut short

- **WHEN** the machine goes back to sleep or disconnects before reaching Ready
- **THEN** that warm-up SHALL NOT be recorded

#### Scenario: Tank refilled partway

- **WHEN** the machine asks for water during a warm-up and heats again once the tank is filled
- **THEN** the widget SHALL show "Heating" with no time, and that warm-up SHALL NOT be recorded
