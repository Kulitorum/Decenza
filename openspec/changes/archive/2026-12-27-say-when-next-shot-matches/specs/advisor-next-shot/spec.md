## MODIFIED Requirements

### Requirement: The AI window offers the advised changes
When the latest reply in an AI conversation window advises a grind setting, grinder RPM, dose or target weight that differs from the next-shot setup, the window SHALL list each such change with its current and advised value, together with an "Update next shot" button. A newer reply SHALL replace the list. The offer SHALL be the same in every AI conversation window, and no setting SHALL turn it off.

#### Scenario: Grind and dose advised
- **GIVEN** the next shot is set to grind 5.0, 18 g in and 36 g out
- **WHEN** a reply advises grind 4.75, dose 18.5 g and target weight 38 g
- **THEN** the window lists grind 5.0 → 4.75, dose 18 → 18.5 g and stop at 36 → 38 g, with "Update next shot"

#### Scenario: Nothing to change
- **WHEN** the latest reply advises no values, only a profile, or only values the next shot already has
- **THEN** no changes are listed and no button is shown

## ADDED Requirements

### Requirement: The AI window says when the next shot already matches
When the latest reply advises at least one usable grind setting, grinder RPM, dose or target weight and the next shot already has them all, the window SHALL say that the next shot is already set to this and list those values. Right after an update it SHALL say "Next shot updated" instead.

#### Scenario: Already set
- **GIVEN** the next shot is set to grind 11.25 and 36 g out
- **WHEN** a reply advises grind 11.25 and target weight 36 g
- **THEN** the window says the next shot is already set to grind 11.25 and stop at 36 g

#### Scenario: Nothing advised
- **WHEN** the latest reply advises no values, or only a profile
- **THEN** the window does not say that the next shot is already set
