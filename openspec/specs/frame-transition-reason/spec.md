# frame-transition-reason Specification

## Purpose
Defines the `transitionReason` vocabulary recorded on each shot phase marker to distinguish a frame exit confirmed by a sensor threshold from one merely inferred (`pressure`/`flow`/`weight` vs. `pressure_unconfirmed`/`flow_unconfirmed`) or driven by time expiry, and how that value is rendered consistently across the live transition pill, shot graph markers, and ShotServer, and passed through unchanged by history persistence and AI-summary consumers.

## Requirements

### Requirement: Transition reason vocabulary distinguishes confirmed from unconfirmed exits

Each phase marker's `transitionReason` SHALL record why the preceding frame exited, using exactly one of: `weight`, `pressure`, `flow` (confirmed exits), `pressure_unconfirmed`, `flow_unconfirmed` (likely but unconfirmed sensor exits), `time` (time-based exit), or empty (unknown or pre-feature data). `weight` SHALL be recorded only for an app-initiated weight skip. Consumers MAY treat confirmed values as ground truth.

#### Scenario: Confirmed pressure exit

- **WHEN** a frame with a `pressure_over` exit condition transitions and the latest sensor sample is at or above the configured threshold
- **THEN** the new frame's marker SHALL record `transitionReason = "pressure"`

#### Scenario: Threshold crossed between samples still confirms

- **WHEN** a frame with a `pressure_over` exit condition transitions, the transition sample reads below the configured threshold, and adding the rise observed since the preceding sample would reach or exceed it
- **THEN** the marker SHALL record `transitionReason = "pressure"`

#### Scenario: Sensor not moving toward the threshold does not confirm

- **WHEN** a frame with a `pressure_over` exit condition transitions, the transition sample reads below the configured threshold, and the reading is flat or falling relative to the preceding sample
- **THEN** the marker SHALL record `pressure_unconfirmed`, not a confirmed value

#### Scenario: First sample of a shot has nothing to extrapolate from

- **WHEN** a frame transitions on the first sample recorded for the shot, so no preceding sample exists
- **THEN** no tolerance SHALL be applied and the marker SHALL record an unconfirmed or time reason per the rules above

#### Scenario: Ambiguous exit records an unconfirmed sensor hint

- **WHEN** a frame with a configured exit condition transitions, the latest sensor sample neither satisfies the threshold nor reaches it under the extrapolation above, and less than 90% of the frame's configured duration has elapsed
- **THEN** the marker SHALL record `pressure_unconfirmed` or `flow_unconfirmed` according to the frame's exit type, and SHALL NOT record a confirmed `pressure`/`flow`/`weight` value

#### Scenario: Time expiry still records time

- **WHEN** a frame transitions after at least 90% of its configured duration elapsed without a confirmed sensor exit, or the frame has no exit condition configured
- **THEN** the marker SHALL record `transitionReason = "time"`

#### Scenario: Firmware-skipped first frame carries no reason

- **WHEN** the machine reports a non-zero frame before the app ever observed frame 0 (no previous frame known)
- **THEN** the marker's `transitionReason` SHALL be empty

### Requirement: A confirmed sensor exit meets its threshold within the measured change
A confirmed `pressure` or `flow` value SHALL be recorded when the sensor reading satisfied the frame's exit threshold at the transition sample, OR when the reading was moving toward the threshold and the threshold lies within one sample interval of the observed change. That tolerance SHALL be the measured sample-to-sample delta, never a constant.

#### Scenario: Flat or receding reading gets no tolerance
- **WHEN** the reading is flat or moving away from the threshold
- **THEN** no tolerance is applied and the exit is not confirmed

#### Scenario: No preceding sample gets no tolerance
- **WHEN** a transition has no preceding sample in the same shot
- **THEN** no tolerance is applied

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

### Requirement: Persisted reason strings pass through unchanged

Shot history persistence, serialization, comparison, and AI-summary consumers SHALL store and forward the `transitionReason` string verbatim without normalizing or remapping values, so previously recorded data (guessed `pressure`/`flow` from before PR Kulitorum/Decenza#1421, `time` from the interim window, empty pre-feature values) retains its recorded meaning.

#### Scenario: Old shot loads with its recorded reason

- **WHEN** a shot recorded before this capability is loaded from history
- **THEN** its markers SHALL expose the originally recorded `transitionReason` values unchanged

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
