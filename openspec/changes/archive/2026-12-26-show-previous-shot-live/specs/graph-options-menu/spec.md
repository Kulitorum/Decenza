## ADDED Requirements

### Requirement: Earlier Shot Option

The live screen's extraction view selector and the Extraction View card in Machine settings SHALL both offer one Earlier Shot dropdown with Off, Best Prior Shot and Previous Shot, which picks the shot drawn behind the live graph. Both places SHALL offer it only while the chart is the chosen view.

#### Scenario: First start with the option

- **WHEN** the app starts and the option has never been stored
- **THEN** it SHALL start on Best Prior Shot when advanced curves is on, and Off otherwise

#### Scenario: Changed later

- **WHEN** advanced curves is changed after that first start
- **THEN** the Earlier Shot option SHALL keep its own value

#### Scenario: One setting behind both places

- **WHEN** the option is changed in either place
- **THEN** the other place SHALL show the same choice

#### Scenario: More options than the window can show

- **WHEN** the extraction view selector is taller than the window
- **THEN** its options SHALL scroll, and every one SHALL be reachable
