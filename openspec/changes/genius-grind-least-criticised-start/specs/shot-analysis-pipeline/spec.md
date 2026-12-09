## MODIFIED Requirements

### Requirement: The expert-band signal SHALL NOT influence any badge

The expert-band check SHALL contribute only to `summaryLines`, the `verdictCategory` value `expertBandDeviation`, and the grind calibration's ordering of a bag's good shots. It SHALL NOT alter any badge or `decenza::deriveBadgesFromAnalysis`, SHALL NOT produce a shown or stored score, and SHALL NOT persist anything beyond the recomputed summary line.

#### Scenario: Four-badge projection is byte-identical with and without the band line

- **WHEN** the same shot is analyzed and the expert-band line is appended
- **THEN** `decenza::deriveBadgesFromAnalysis` SHALL produce the same four booleans it would produce if the band line were absent
- **AND** no new column, record field, synthesized score, or Visualizer payload field SHALL exist; the only trace SHALL be the recomputed `summaryLines` entry

#### Scenario: A real intrinsic fault still drives the grind badge independently

- **WHEN** a shot is a true gusher/choke (an intrinsic `detectGrindIssue`/`GrindCheck` fault) AND is also outside the cited band
- **THEN** the grind badge SHALL be set by the intrinsic detector exactly as today
- **AND** the expert-band line SHALL render as additional corroborating prose without being the cause of the badge state

#### Scenario: A corrected band table re-ranks the calibration's shots

- **WHEN** a shot fell outside the band under one table, the table is corrected so it no longer does, and the calibration is computed again
- **THEN** the shot SHALL be ranked as having no band criticism, from the band recomputed for it then
