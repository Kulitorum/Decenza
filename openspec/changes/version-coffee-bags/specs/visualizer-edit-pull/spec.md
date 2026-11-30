# Spec Delta

## ADDED Requirements

### Requirement: A pulled change is a bag edit
A change pulled from a Visualizer bag SHALL be applied as a bag edit under `bean-values`: a shot-visible change to a bag with shots creates a new current row, and saved shots in Decenza keep the values they recorded. Visualizer may already have changed its own copies of those shots; that difference is accepted.

#### Scenario: Roast date changed on Visualizer for a bag with shots
- **WHEN** a pass pulls a new roast date for a synced bag that has shots
- **THEN** the bag's current values take it, later shots show it, and earlier shots in Decenza keep the old one

