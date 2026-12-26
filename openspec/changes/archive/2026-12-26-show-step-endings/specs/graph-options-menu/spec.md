## ADDED Requirements

### Requirement: Step Endings Option

The graph options menu and, in the chart view, the live screen's extraction view selector SHALL offer Step Endings, one setting separate from advanced curves. While it is on, every graph that names steps SHALL show what ended each step beside that step's name, as a value with its unit.

#### Scenario: First start with the option

- **WHEN** the app starts and the setting has never been stored
- **THEN** it SHALL start out matching the advanced curves setting

#### Scenario: On without advanced curves

- **WHEN** Step Endings is on and advanced curves is off
- **THEN** the shot review graph SHALL still name its steps
