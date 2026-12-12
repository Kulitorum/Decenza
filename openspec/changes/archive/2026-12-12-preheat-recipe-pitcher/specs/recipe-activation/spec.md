## MODIFIED Requirements

### Requirement: Steam settings write on recipe switch, heater follows the user's settings
Activating a recipe SHALL write its steam block into the live brew settings at activation time, not at shot start, and SHALL apply the selected pitcher's stored duration, flow and temperature. The selected pitcher SHALL persist after deactivation. With Let the recipe decide enabled, a missing or unresolvable pitcher or a profile-less recipe SHALL select Heater off.

#### Scenario: Milk recipe selected
- **WHEN** a recipe with a milk pitcher is activated
- **THEN** its steam temperature, flow and timeout apply immediately from that pitcher, and heating begins immediately if Let the recipe decide is on and the recipe has no delay

#### Scenario: Milk recipe's shot warms the heater
- **WHEN** Keep warm when idle is off, Let the recipe decide is on, a milk recipe is active, and its shot starts
- **THEN** the heater continues warming to the selected temperature

#### Scenario: Warmth from a shot is released at Idle
- **WHEN** an explicit steam session after a shot ends with Heater off selected
- **THEN** the heater turns off again

#### Scenario: A recipe without a pitcher turns the heater off
- **WHEN** Let the recipe decide is on and a recipe carrying no pitcher is activated
- **THEN** the steam heater is turned off immediately

#### Scenario: Deactivating restores the standing pitcher
- **WHEN** a recipe whose pitcher differs from the standing pitcher is deactivated
- **THEN** the last selected pitcher remains in effect

#### Scenario: The recipe is ignored when the user says so
- **WHEN** Let the recipe decide is off and the active recipe names no pitcher
- **THEN** activating it leaves the effective pitcher and the heater state unchanged

#### Scenario: An explicit pitcher choice is a selection, not an inference
- **WHEN** a recipe names a pitcher — a real one, or the built-in "Heater off"
- **THEN** activating it applies that pitcher whatever the two settings say, because the user chose it when they built the recipe
- **AND** a recipe carrying "Heater off" leaves the heater cold whatever the two settings say
- **AND** starting steam on it behaves exactly as it does with "Heater off" standing: the last real pitcher's duration, flow and temperature, with a message saying so

#### Scenario: Milk-less recipe with keep-warm user
- **WHEN** a recipe with no milk is activated, the user has Keep warm when idle on and Let the recipe decide off
- **THEN** the heater stays warm

#### Scenario: Heater state survives a profile upload
- **WHEN** a recipe activation sets the heater state and the profile upload it triggered completes afterwards
- **THEN** the heater state is unchanged by that upload

### Requirement: Heater warms on a recipe shot only by permission
With **Let the recipe decide** on, a real pitcher SHALL heat on selection and stay warm between drinks unless the recipe delays heating until the first shot. The summary SHALL expose this option and the steam snapshot SHALL preserve it. Heater off or a missing pitcher SHALL keep the heater cold regardless of `hasMilk`.

#### Scenario: A recipe without a pitcher turns the heater off
- **WHEN** Let the recipe decide is on and a recipe carrying no pitcher is activated
- **THEN** the steam heater is turned off immediately

#### Scenario: Delay the first drink
- **WHEN** recipe control is on and the user selects a recipe with a real pitcher and the delay enabled
- **THEN** the heater stays off until espresso starts, unless steam is explicitly requested
- **AND** subsequent shots and steam sessions keep the pitcher warm until sleep, disconnect, manual shutdown or a change of selection
