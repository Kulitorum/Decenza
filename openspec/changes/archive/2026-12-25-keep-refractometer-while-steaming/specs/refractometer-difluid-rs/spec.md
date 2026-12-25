## ADDED Requirements

### Requirement: A requested RS reading is given time to settle

The system SHALL wait 60 seconds for a reading it requested from an RS before reporting that the refractometer stopped responding. The RS sends nothing while the sample's temperature settles, which takes 30-40 seconds for a hot sample.

#### Scenario: Hot sample

- **WHEN** a reading is requested and the RS answers 40 seconds later
- **THEN** no error is shown and the reading is saved to the shot

#### Scenario: No answer

- **WHEN** a reading is requested and the RS has not answered after 60 seconds
- **THEN** the system SHALL report that the refractometer stopped responding and allow another request
