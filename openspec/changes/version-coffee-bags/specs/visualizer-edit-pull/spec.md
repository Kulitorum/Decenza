# Spec Delta

## ADDED Requirements

### Requirement: A pulled change is a bag edit
A change pulled from Visualizer SHALL be applied as a bag edit under `bag-versioning`, so on a bag with shots it creates a version (applied to the current version, never a retired one) and earlier shots keep the bean they were pulled with.

#### Scenario: Roast date changed on Visualizer for a bag with shots
- **WHEN** a pass pulls a new roast date for a synced bag that has shots
- **THEN** a new version carries the pulled roast date, and the earlier shots still show the old one
