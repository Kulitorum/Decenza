## MODIFIED Requirements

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
