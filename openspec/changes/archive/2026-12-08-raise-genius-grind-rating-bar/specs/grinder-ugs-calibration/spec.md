## MODIFIED Requirements

### Requirement: A rated shot SHALL count whatever its badges or weight

A shot rated 75 or above SHALL be eligible whatever its quality badges, target weight or the 15 g floor. It SHALL still be an espresso shot on the same equipment, with a parsable grinder setting and a profile on the UGS chart. A shot rated 50 to 74 SHALL count as an unrated shot does: only through the dialed-in gate.

#### Scenario: A rated ristretto counts

- **GIVEN** a bag whose only rated shot is a 12 g Cremina rated 80
- **WHEN** the suggestion for Cremina is computed
- **THEN** it is that shot's setting

#### Scenario: A cleaning shot does not

- **GIVEN** a rated shot whose beverage type is cleaning
- **WHEN** the suggestion is computed
- **THEN** that shot is not considered

#### Scenario: A shot rated 60 that missed its weight does not count

- **GIVEN** a bag whose only shot is a Cremina at 21.5 rated 60 that missed its target weight
- **WHEN** the suggestion for Cremina is computed
- **THEN** there is no number and the reason is `noStart`

### Requirement: A profile SHALL get the bag's own setting when it has one

A profile's own setting SHALL be the first of, in the current bag: its highest-rated shot rated 75+; its latest good shot; the highest-rated shot rated 75+ at the same UGS on any profile. The suggestion SHALL give it with or without a key and with no range check; the AI payload only with a key.

#### Scenario: A rated shot on the target profile gives its own setting

- **GIVEN** a bag with Rao Allongé shots at 29 and 29.5, unrated and dialed in, and one at 30 rated 80
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** it is 30

#### Scenario: Unrated shots give the latest one, not their median

- **GIVEN** a bag with unrated dialed-in Rao Allongé shots at 31, 30 and then 29.5
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** it is 29.5

#### Scenario: A so-so rating does not hold the setting

- **GIVEN** a bag with a dialed-in Rao Allongé shot at 30 rated 60, then unrated dialed-in shots at 31 and 31.5
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** it is 31.5

#### Scenario: Own setting without calibration

- **GIVEN** a grinder with no published key and a bag with a Cremina shot at 21.5 rated 80 that missed its target weight
- **WHEN** the suggestion for Cremina is computed
- **THEN** it is 21.5, as the bag's own setting

#### Scenario: Same UGS on another profile, no calibration

- **GIVEN** a grinder with no published key and a bag whose only shot is a Cremina (UGS 0) at 21.5 rated 80
- **WHEN** the suggestion for Londinium (UGS 0) is computed
- **THEN** it is 21.5, from the Cremina shot

#### Scenario: No calibration, a profile never pulled

- **GIVEN** a grinder with no published key and no shot of the bag on Rao Allongé
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** there is no number and the reason is `notCalibrated`
- **AND** the suggestion reports the move as a UGS difference from the starting shot

### Requirement: The suggestion SHALL cover every case the Genius Grind prototype did

Wherever Mark's prototype (`fredphoesh/Decenza-Descendant` at `97daea2e3`) gave a number, the grind suggestion SHALL give one too, except where it built on a shot the user's rules exclude: a non-coffee drink, a shot rated under 50, a shot rated 50 to 74 that did not pass the dialed-in gate, or a coffee with no name (`noBean`). A prototype reference shot maps to rating that shot.

#### Scenario: Prototype's same-profile rated shot

- **GIVEN** an uncalibrated grinder and a bag whose best-rated shot (rated 80, badged) is a Cremina at 21.5
- **WHEN** the suggestion for Cremina is computed
- **THEN** it is 21.5, as in the prototype

#### Scenario: Prototype's same-UGS move

- **GIVEN** an uncalibrated grinder and a bag whose best-rated shot (rated 80) is a Cremina (UGS 0) at 21.5
- **WHEN** the suggestion for Damian's LRv2 (UGS 0) is computed
- **THEN** it is 21.5, as in the prototype

#### Scenario: Prototype's cross-profile rated shot

- **GIVEN** a calibrated grinder and a bag whose only rated shot is a Cremina rated 80
- **WHEN** the suggestion for a profile the bag has not been pulled on is computed
- **THEN** it gives a number, as the prototype did

## REMOVED Requirements

### Requirement: The calibration's starting shot SHALL follow ratings

**Reason**: The rating that starts a suggestion moves from 50 to 75; replaced by "The calibration's starting shot SHALL follow ratings of 75 and above".
**Migration**: None; the rule is computed on every request.

## ADDED Requirements

### Requirement: The calibration's starting shot SHALL follow ratings of 75 and above

The starting shot SHALL be the first of, in the current bag: the highest-rated shot rated 75+ (so a shot rated 90 beats one rated 80); the latest good shot (dialed in, or rated 75+ whatever its badges or weight, and never rated under 50). Ties SHALL go to the most recent shot. A profile with no own setting SHALL get the starting shot moved by the key, only with a published key and inside the validated range.

#### Scenario: A highly rated shot on another profile starts the estimate

- **GIVEN** a bag whose shots are a Cremina (UGS 0) at 21.5 rated 85 and a later unrated dialed-in D-Flow at 20, with no Rao Allongé shots, and a published key of 1.25 whose range covers UGS 8
- **WHEN** the calibration gives Rao Allongé (UGS 8)
- **THEN** it is 31.5, starting from the Cremina shot

#### Scenario: A shot rated 80 comes before the latest unrated shot

- **GIVEN** a bag with a Cremina rated 80, a later unrated dialed-in D-Flow, and no other rated shot
- **WHEN** the calibration is computed
- **THEN** the Cremina shot is the starting shot

#### Scenario: A shot rated 60 does not

- **GIVEN** a bag with a dialed-in Cremina rated 60 and a later unrated dialed-in D-Flow
- **WHEN** the calibration is computed
- **THEN** the D-Flow shot is the starting shot

#### Scenario: Rating outranks a badge

- **GIVEN** the bag's highest-rated shot is rated 75 or above and carries a channeling badge
- **WHEN** the calibration is computed
- **THEN** that shot is the starting shot

#### Scenario: The most recent wins a tie

- **GIVEN** two shots of the bag rated 90
- **WHEN** the calibration is computed
- **THEN** the more recent one is the starting shot

#### Scenario: Nothing rated 75 or above

- **GIVEN** a bag with no shot rated 75 or above and an unrated dialed-in shot
- **WHEN** the calibration is computed
- **THEN** the starting shot is the bag's latest good shot
