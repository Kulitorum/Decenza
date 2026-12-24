# Spec Delta

## ADDED Requirements

### Requirement: Shots the machine stopped settle but do not teach

When the machine itself ended a shot at the target weight, the system SHALL wait for the weight to settle and record the settled weight, as for a stop the app sent. It SHALL NOT add a learning sample, and SHALL NOT change any learned stop timing.

#### Scenario: Machine-ended shot

- **WHEN** a machine with a built-in scale ends a shot at 35.1 g against a 36 g target and the cup settles at 36.2 g
- **THEN** the shot is saved with a final weight of 36.2 g
- **AND** no learning sample is stored for any scale

#### Scenario: Learned timing for an external scale is untouched

- **GIVEN** learned stop timing for a saved external scale
- **WHEN** ten shots are stopped by a machine with a built-in scale
- **THEN** the learned timing for the external scale is unchanged

#### Scenario: Stop timing in settings

- **WHEN** the machine ends shots from its own scale
- **THEN** the calibration settings say so instead of showing a learned stop time
