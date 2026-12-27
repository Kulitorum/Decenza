## ADDED Requirements

### Requirement: Machine status counts down a warm-up

While the machine heats after leaving Sleep, the `machineStatus` widget SHALL show the time left until Ready beside its "Heating" text, as minutes and seconds, in the app and in the web client. The time left SHALL be the median duration of this machine's recorded warm-ups that started within 10 °C of the first group temperature reported after leaving Sleep, less the time since. With no such warm-up, or no time left, the widget SHALL show "Heating" alone.

#### Scenario: A warm-up like an earlier one

- **WHEN** the machine leaves Sleep at 22 °C and a recorded warm-up started at 20 °C and took 130 seconds
- **THEN** the widget SHALL count down from 2:10 beside "Heating"

#### Scenario: First warm-up

- **WHEN** no warm-up has been recorded with a starting temperature
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: Half-warm machine with only cold starts recorded

- **WHEN** the machine leaves Sleep at 55 °C and every recorded warm-up started near 20 °C
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: Warm-up takes longer than expected

- **WHEN** the time left reaches zero while the machine is still heating
- **THEN** the widget SHALL show "Heating" with no time

#### Scenario: App connects partway through a warm-up

- **WHEN** the app connects to a machine that is already heating
- **THEN** the widget SHALL show "Heating" with no time, and that warm-up SHALL NOT be recorded

### Requirement: Finished warm-ups are recorded with their starting temperature

When a warm-up reaches Ready, the app SHALL record its duration with its starting group temperature, keeping the last ten. A warm-up interrupted by sleep, a disconnect, a tank refill or an operation, and a machine that is Ready within a second of waking, SHALL NOT be recorded.

#### Scenario: The next countdown uses the last warm-up

- **WHEN** a warm-up that started at 22 °C reaches Ready after 140 seconds, and the machine later sleeps, cools and wakes at 21 °C
- **THEN** the countdown SHALL include the 140 seconds in its median

#### Scenario: Warm-up cut short

- **WHEN** the machine goes back to sleep or disconnects before reaching Ready
- **THEN** that warm-up SHALL NOT be recorded

#### Scenario: Tank refilled partway

- **WHEN** the machine asks for water during a warm-up and heats again once the tank is filled
- **THEN** the widget SHALL show "Heating" with no time, and that warm-up SHALL NOT be recorded
