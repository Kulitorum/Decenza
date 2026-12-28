## ADDED Requirements

### Requirement: The flow calibration goes with the profile
The system SHALL send the loaded profile's effective flow calibration with every upload of that profile, including a new profile, a Save As and a tried draft. While an operation runs, both SHALL wait for it to end.

#### Scenario: Profile selected during a shot
- **WHEN** another device selects a profile while a shot is pouring
- **THEN** the machine keeps the running shot's flow calibration, and receives the new profile's with that profile once it is idle

#### Scenario: Save As
- **WHEN** a profile with its own learned multiplier is saved under a new name that has none
- **THEN** the machine receives the global multiplier, which is what the next shot records
