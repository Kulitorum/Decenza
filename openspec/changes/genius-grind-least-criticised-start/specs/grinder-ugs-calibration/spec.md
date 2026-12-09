## ADDED Requirements

### Requirement: Good shots SHALL be ordered by their Shot Summary criticisms

A bag's "least-criticised good shot" SHALL be the good shot whose Shot Summary, computed now, falls first in this order: (1) no criticism; (2) only transient channeling or flow rising or falling; (3) outside the profile's expert band, nearest the band first; (4) a fault the summary badges, nearest the flow goal first. A shot SHALL fall under the last group it matches, and the most recent shot SHALL win a tie.

#### Scenario: A clean older shot beats a newer shot above the band

- **GIVEN** a bag with an unrated dialed-in D-Flow / Q shot at 5 with no criticism, then a later one at 4.5 that peaked at 10.2 bar against the profile's 6-9 bar band
- **WHEN** the starting shot is picked
- **THEN** it is the shot at 5

#### Scenario: The shot nearest the band wins when every shot missed it

- **GIVEN** a bag whose good shots all peaked above a 9 bar band, at 10.4, 9.3 and 10.1 bar, newest last
- **WHEN** the starting shot is picked
- **THEN** it is the shot that peaked at 9.3 bar

#### Scenario: A prep-only criticism comes before a band miss

- **GIVEN** a bag with a shot that drew a transient channeling caution and a newer shot outside the band
- **WHEN** the starting shot is picked
- **THEN** it is the shot with the transient channeling caution

#### Scenario: A badge-level fault comes last even when its stored badge is out of date

- **GIVEN** a bag whose newest good shot is stored without a badge but whose summary, computed now, shows a choked puck, and an older shot outside the band
- **WHEN** the starting shot is picked
- **THEN** it is the older shot

#### Scenario: Among equals the newest wins

- **GIVEN** a bag with three good shots, none criticised
- **WHEN** the starting shot is picked
- **THEN** it is the newest of them

#### Scenario: Observations are not criticisms

- **GIVEN** a bag whose newest good shot's summary carries only a preinfusion reading or "could not analyze grind", and an older shot with no lines at all
- **WHEN** the starting shot is picked
- **THEN** it is the newest shot

#### Scenario: A shot whose summary cannot be computed

- **GIVEN** a bag whose newest good shot has no recorded samples to analyze, and an older shot that peaked above the band
- **WHEN** the starting shot is picked
- **THEN** the newest shot counts as having no criticism and is the starting shot

## MODIFIED Requirements

### Requirement: The calibration's starting shot SHALL follow ratings of 75 and above

The starting shot SHALL be the first of, in the current bag: the highest-rated shot rated 75+ (so a shot rated 90 beats one rated 80); the least-criticised good shot (dialed in, or rated 75+ whatever its badges or weight, and never rated under 50). Ties between rated shots SHALL go to the most recent shot. A profile with no own setting SHALL get the starting shot moved by the key, only with a published key and inside the validated range.

#### Scenario: A highly rated shot on another profile starts the estimate

- **GIVEN** a bag whose shots are a Cremina (UGS 0) at 21.5 rated 85 and a later unrated dialed-in D-Flow at 20, with no Rao Allongé shots, and a published key of 1.25 whose range covers UGS 8
- **WHEN** the calibration gives Rao Allongé (UGS 8)
- **THEN** it is 31.5, starting from the Cremina shot

#### Scenario: A shot rated 80 comes before the latest unrated shot

- **GIVEN** a bag with a Cremina rated 80, a later unrated dialed-in D-Flow, and no other rated shot
- **WHEN** the calibration is computed
- **THEN** the Cremina shot is the starting shot

#### Scenario: A shot rated 60 does not

- **GIVEN** a bag with a dialed-in Cremina rated 60 and a later unrated dialed-in D-Flow, neither criticised
- **WHEN** the calibration is computed
- **THEN** the D-Flow shot is the starting shot

#### Scenario: Rating outranks a badge

- **GIVEN** the bag's highest-rated shot is rated 75 or above and carries a channeling badge
- **WHEN** the calibration is computed
- **THEN** that shot is the starting shot

#### Scenario: Rating outranks a criticism

- **GIVEN** the bag's only shot rated 75 or above peaked above its profile's band, and a later unrated shot has no criticism
- **WHEN** the calibration is computed
- **THEN** the rated shot is the starting shot

#### Scenario: The most recent wins a tie

- **GIVEN** two shots of the bag rated 90
- **WHEN** the calibration is computed
- **THEN** the more recent one is the starting shot

#### Scenario: Nothing rated 75 or above

- **GIVEN** a bag with no shot rated 75 or above and an unrated dialed-in shot
- **WHEN** the calibration is computed
- **THEN** the starting shot is the bag's least-criticised good shot

### Requirement: A profile SHALL get the bag's own setting when it has one

A profile's own setting SHALL be the first of, in the current bag: its highest-rated shot rated 75+; its least-criticised good shot; the highest-rated shot rated 75+ at the same UGS on any profile. The suggestion SHALL give it with or without a key and with no range check; the AI payload only with a key.

#### Scenario: A rated shot on the target profile gives its own setting

- **GIVEN** a bag with Rao Allongé shots at 29 and 29.5, unrated and dialed in, and one at 30 rated 80
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** it is 30

#### Scenario: Unrated shots give the latest one, not their median

- **GIVEN** a bag with unrated dialed-in Rao Allongé shots at 31, 30 and then 29.5, none criticised
- **WHEN** the suggestion for Rao Allongé is computed
- **THEN** it is 29.5

#### Scenario: Unrated shots give the least-criticised one

- **GIVEN** a bag with unrated dialed-in D-Flow / Q shots at 5, then 4.5 and 4 that both peaked above the profile's band
- **WHEN** the suggestion for D-Flow / Q is computed
- **THEN** it is 5

#### Scenario: A so-so rating does not hold the setting

- **GIVEN** a bag with a dialed-in Rao Allongé shot at 30 rated 60, then unrated dialed-in shots at 31 and 31.5, none criticised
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
