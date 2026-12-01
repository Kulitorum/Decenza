## MODIFIED Requirements

### Requirement: The recipe wizard SHALL suggest a calibrated starting grind

On the grind step, when the grind suggestion has a number for the picked profile on the selected bag and equipment, the wizard SHALL show that number in place of the direction-only hint, naming the shot it starts from in the same words as the Genius Grind popup (profile, date and time, and rating when it has one), with a "Use" action. Without a number the existing hint is unchanged.

#### Scenario: Calibrated estimate offered

- **GIVEN** a bag pulled at setting 12 on Londinium with a calibrated grinder whose range covers Rao Allongé
- **WHEN** the user picks Rao Allongé in the recipe wizard
- **THEN** the grind step shows a suggested starting grind for Rao Allongé marked as an estimate

#### Scenario: Outside the calibrated range

- **WHEN** the picked profile is outside the calibrated range and the bag has no shot on it
- **THEN** the wizard shows the existing direction-only hint and no number

#### Scenario: Rated starting shot named

- **GIVEN** the suggestion starts from a Cremina shot rated 85
- **WHEN** the user picks Rao Allongé in the recipe wizard
- **THEN** the grind step names that Cremina shot and its rating

## ADDED Requirements

### Requirement: A valid anchor pair's slope SHALL join the key as one within-batch pair

A valid anchor pair SHALL be one within-batch pair with slope
`(coarseSetting − fineSetting) / (coarseUGS − fineUGS)`; anchor shots SHALL NOT also
contribute to mined pairs. With a valid anchor pair the key
SHALL be the median of the mined slopes plus the anchor slope, and the pair's UGS
span SHALL join the validated range as a mined pair's does.

#### Scenario: Anchors alone publish a key

- **GIVEN** a package with no mined pairs and a valid anchor pair spanning UGS 0–8
- **WHEN** the calibration is computed with a current-coffee anchor shot present
- **THEN** a conversion key is published equal to the anchor slope
- **AND** the validated range is UGS 0–8

#### Scenario: Anchors and history combine

- **GIVEN** 4 mined pairs that pass the spread gate and a valid anchor pair
- **WHEN** the calibration is computed
- **THEN** the key is the median of the 4 mined slopes and the anchor slope

### Requirement: The conversion key SHALL publish on enough history or a valid anchor pair

The conversion key SHALL publish when at least 3 mined pairs pass the Phase 1 spread gate, when there
are at least 10 mined pairs whatever their spread, or when a valid anchor pair exists.

#### Scenario: Plenty of history publishes a key without the spread gate

- **GIVEN** 58 mined pairs whose spread fails the Phase 1 gate, median 0.125, and no anchors
- **WHEN** the calibration is computed
- **THEN** a conversion key of 0.125 is published

#### Scenario: A little inconsistent history does not

- **GIVEN** 5 mined pairs whose spread fails the Phase 1 gate, and no anchors
- **WHEN** the calibration is computed
- **THEN** no conversion key is published

### Requirement: The wizard's suggested grind SHALL apply only through Use

The wizard's "Use" action SHALL set the grind field to the suggested number, and SHALL also set the RPM to the starting shot's RPM when it carries one. The wizard SHALL NOT fill the grind field by itself.

#### Scenario: Grind changes only on Use

- **GIVEN** the grind step shows a suggested starting grind
- **WHEN** the user has not tapped Use
- **THEN** the grind field keeps its value
- **AND** tapping Use changes the grind field

#### Scenario: Use carries the starting shot's RPM

- **GIVEN** the suggestion starts from a shot pulled at 1400 RPM
- **WHEN** the user taps Use
- **THEN** the RPM is set to 1400

## REMOVED Requirements

### Requirement: A valid anchor pair SHALL count as one within-batch pair

**Reason**: Split in two so each requirement states one behaviour (strict validation rejects its length). Every SHALL statement is kept word for word.
**Migration**: Its slope and key-composition rules are now "A valid anchor pair's slope SHALL join the key as one within-batch pair"; when the key publishes is now "The conversion key SHALL publish on enough history or a valid anchor pair". Each takes the scenarios that test it.
