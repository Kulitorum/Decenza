# Spec Delta

## MODIFIED Requirements

### Requirement: Conversational bean-metadata write-back

When a bean correction is parsed AND the conversation turn is anchored to a known shot, the system SHALL point that shot at a bag of the same kind whose current values equal the shot's bean with the correction applied, creating a finished bag when none matches. It SHALL NOT edit any bag.

#### Scenario: Correction persists on anchored turn
- **WHEN** the user reply parses to a non-empty `BeanCorrection` AND the active turn has a non-zero `shotId`
- **THEN** the shot records the corrected bean, and other shots are unchanged

#### Scenario: No write when shotId is absent
- **WHEN** the user reply parses to a `BeanCorrection` BUT the active turn has no anchored shotId
- **THEN** the system does not write back

#### Scenario: Gate on bean context
- **WHEN** the user reply does not start with a corrective phrasing AND the prior assistant message did not ask about beans
- **THEN** the system does not write back, even if the parser would have matched

