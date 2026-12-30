## MODIFIED Requirements

### Requirement: Roast date is always user-entered, never inferred, and optional
New bags SHALL start with a blank optional roast date. Only a roast date printed on this bag MAY be suggested for review. Never infer it from history, best-before dates, lot codes or web pages. The scanner SHALL check vertical stamps and use the printed format first, then roasting location and label language. If both day and month orders are valid and the bag gives no format clues, it SHALL use the device's regional order.

#### Scenario: Vertical date on imported coffee
- **WHEN** a bag roasted in Florence shows a vertical "Tostato il 07/12/26" and the device uses month-first dates
- **THEN** the scanner is instructed to prefer 7 December 2026

#### Scenario: No format clues
- **WHEN** the only clue is "Roasted on 07/12/26" and the device uses month-first dates
- **THEN** the scanner is instructed to prefer July 12, 2026

#### Scenario: Printed date
- **WHEN** the label explicitly states an unambiguous roast date
- **THEN** the date is editable and can be cleared before saving

#### Scenario: Roast date not pre-filled from history
- **WHEN** a history result is picked (even with a previously known roast date)
- **THEN** the roast date field SHALL be blank

#### Scenario: Creating a bag without a roast date
- **WHEN** the user confirms the bag details form with the roast date left blank
- **THEN** the bag SHALL be created with a null `roastDate`
- **AND** no roast-age display SHALL appear for it anywhere
