## MODIFIED Requirements

### Requirement: Unconfirmed reasons render as their sensor equivalent in displays

The live frame-transition pill and the graph marker suffixes SHALL render `pressure_unconfirmed` identically to `pressure` and `flow_unconfirmed` identically to `flow` (same text, letter, and color). A graph that shows step endings SHALL show them in place of the suffix, and the shot review graph SHALL NOT show the suffix. Display surfaces SHALL degrade gracefully on unknown reason values (no suffix / generic transition label), never blank or broken markers.

#### Scenario: Pill on an unconfirmed pressure exit

- **WHEN** a frame change is announced with `transitionReason = "pressure_unconfirmed"`
- **THEN** the transition pill SHALL show the "Pressure exit" text and pressure color

#### Scenario: Graph marker suffix on an unconfirmed flow exit

- **WHEN** a phase marker with `transitionReason = "flow_unconfirmed"` is rendered on the live graph and Step Endings is off
- **THEN** the marker label SHALL carry the `[F]` suffix

#### Scenario: Unknown future value degrades gracefully

- **WHEN** a marker carries a reason string that no display switch recognizes
- **THEN** the marker SHALL render with its plain label (no suffix) and the pill SHALL show the generic transition label

## ADDED Requirements

### Requirement: A step's ending is named only when the readings show it

What ended a step SHALL be derived when a shot is loaded or running, never stored, from the profile the shot ran, its marker's reason and its readings. It SHALL be left out when they do not show which limit it was. The last step's SHALL be whatever stopped the shot.

#### Scenario: Volume limit recorded as another reason

- **WHEN** a step with a 60 mL limit is recorded as `time` or `pressure_unconfirmed` and its recorded flow adds up to that volume
- **THEN** it SHALL be named as ended by 60 mL

#### Scenario: Step skipped by hand

- **WHEN** a step ends before its time with none of its limits reached
- **THEN** no ending SHALL be shown for it

#### Scenario: Shot stopped at weight

- **WHEN** a shot stops at its 36 g target
- **THEN** its last step SHALL be named as ended by 36 g

#### Scenario: Target changed during the shot

- **WHEN** a shot that started with a 36 g target is given 5 g more while it runs and stops at weight
- **THEN** its last step SHALL be named as ended by 41 g, on the live graph and when loaded later
