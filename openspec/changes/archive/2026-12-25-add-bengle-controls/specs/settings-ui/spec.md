# Spec Delta

## MODIFIED Requirements

### Requirement: Search Offers Only Available Settings
A setting that exists only on some platforms, on some builds, or with a machine that has a certain feature SHALL declare that condition once. The same declaration SHALL decide both whether the setting is shown on its tab and whether search offers it, so search never offers a result whose card the user cannot see. A condition about the machine SHALL follow the connected machine without a restart.

#### Scenario: Android-only setting on desktop
- **WHEN** user searches for "launcher" on macOS
- **THEN** Launcher Mode is not offered, because its card exists only on Android

#### Scenario: Simulator compiled out
- **WHEN** the build has no simulator and user searches for "simulation"
- **THEN** Simulation Mode is not offered

#### Scenario: Firmware updates the machine cannot use
- **WHEN** a machine without firmware updates in Decenza is connected and user searches for "firmware"
- **THEN** the DE1 firmware update is not offered, and the card with the machine's installed build is

#### Scenario: Feature the machine lacks
- **WHEN** a DE1 is connected and user searches for "cup warmer"
- **THEN** the Cup Warmer card is not offered

#### Scenario: Machine with the feature connects
- **WHEN** a machine with a cup warmer connects while Settings is open
- **THEN** the Cup Warmer card appears and search offers it
