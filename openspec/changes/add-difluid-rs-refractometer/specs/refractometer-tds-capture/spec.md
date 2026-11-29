# Spec Delta

## ADDED Requirements

### Requirement: The sample temperature is saved with a refractometer reading

When a refractometer reading populates the shot review page, the system SHALL save the device's sample temperature with that TDS on the shot and SHALL show it beside EY. A TDS the user enters by hand SHALL clear the saved temperature, because it no longer describes that value.

#### Scenario: A reading records its temperature
- **WHEN** a refractometer reading populates the active shot review page
- **THEN** the shot SHALL store the sample temperature reported with that reading
- **AND** the review page SHALL show it, in the user's temperature unit, beside EY

#### Scenario: A typed TDS has no temperature
- **WHEN** the user enters a TDS by hand on the review page
- **THEN** the saved sample temperature SHALL be cleared
- **AND** the review page SHALL show no temperature
