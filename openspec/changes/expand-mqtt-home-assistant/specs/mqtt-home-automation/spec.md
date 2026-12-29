# Spec Delta

## ADDED Requirements

### Requirement: Recent brews dashboard
When Recent brews is enabled, the app SHALL publish `recent_brews` with the newest 20 saved beverages or all if fewer, excluding cleaning, descaling and calibration. Discovery SHALL expose the list length as the sensor state and the list as its `shots` attribute. Each entry SHALL include a stable shot identifier and start time with zone, plus available profile, beverage type, duration, dose, yield, ratio, enjoyment and, when enabled, Visualizer link. The list SHALL omit notes and curves.

#### Scenario: A brew enters a full list
- **WHEN** a new brew is saved with 20 older brews and a newer cleaning record in history
- **THEN** the new brew SHALL appear first, the oldest brew SHALL leave the list and the cleaning record SHALL be absent
- **AND** identical start times SHALL sort by descending local shot ID

#### Scenario: Corrections and deletions
- **WHEN** a user corrects a dose or deletes a listed brew
- **THEN** the list SHALL reflect the correction and recalculated ratio or remove the deleted brew and fill its place if possible
- **AND** deleting the final brew SHALL produce an empty list and count zero

#### Scenario: Missing weight
- **WHEN** a saved brew has no yield
- **THEN** its entry SHALL omit yield and ratio

### Requirement: Visualizer links by shot
When Visualizer links is enabled, the app SHALL expose a separate `last_shot_visualizer` state for the shot represented by the existing last-shot summary, with a Home Assistant link sensor. It SHALL use only saved Visualizer shot links. A newly established link for a recent brew while online SHALL produce one non-retained `visualizer_linked` event on `event/visualizer` with shot identifier and URL, independently of shot lifecycle events.

#### Scenario: Upload completes out of order
- **WHEN** A gains a link after B becomes the latest shot and both are in the list
- **THEN** A's entry and the link event SHALL identify A, B's link sensor SHALL remain unchanged and no additional finished event SHALL fire

#### Scenario: New shot or removed link
- **WHEN** the latest shot lacks a valid link or loses its link
- **THEN** the sensor SHALL show unknown and its list entry SHALL omit the link

#### Scenario: Duplicate confirmation
- **WHEN** the same link is confirmed twice for one brew
- **THEN** the second confirmation SHALL emit no event

### Requirement: Battery diagnostics
When Battery diagnostics is enabled, the app SHALL expose measured tablet battery percentage, tablet charging status and scale battery percentage through MQTT and Home Assistant discovery. Unsupported or unknown readings SHALL never appear as measured values. Tablet readings SHALL depend on app availability and scale battery SHALL also require a connected scale.

#### Scenario: Scale replacement
- **WHEN** a scale reporting 45 percent disconnects and a scale without battery reporting connects
- **THEN** the scale battery SHALL become unavailable on disconnect and unknown for the replacement

#### Scenario: Tablet charge changes
- **WHEN** the tablet reports zero percent and charging while the DE1 is disconnected
- **THEN** the tablet entities SHALL show zero percent and charging

### Requirement: Current coffee setup
When Coffee and grinder is enabled, MQTT and Home Assistant discovery SHALL expose the current bean name, roaster, roast date, roast level, grinder brand and model, grinder setting and dose in grams. Live telemetry SHALL independently control the existing target weight entity. Clearing a field SHALL remove its previous value.

#### Scenario: Recipe change and manual adjustment
- **WHEN** a user selects a recipe and then edits the grinder setting to "3.2a"
- **THEN** the sensors SHALL reflect the resulting setup including the literal setting, without changing saved brew statistics

#### Scenario: Unknown fields
- **WHEN** the current coffee has no roast date or specified dose
- **THEN** those sensors SHALL show unknown

### Requirement: Dashboard state recovery
The app SHALL refresh all enabled state on broker connection and on Home Assistant restart with discovery enabled. New state SHALL follow the configured retain setting. Refreshing state SHALL preserve existing entity identities, commands and telemetry intervals and SHALL NOT replay events.

#### Scenario: Restart without retention
- **WHEN** Home Assistant comes online with discovery enabled and retention disabled
- **THEN** the current dashboard SHALL repopulate without a new shot or equipment change and without link events

#### Scenario: Discovery disabled
- **WHEN** MQTT connects with discovery disabled
- **THEN** the enabled state topics SHALL still populate without advertising Home Assistant entities

### Requirement: Publishing categories
The native and browser MQTT settings SHALL offer a checkbox dialog with Select all, Restore defaults, Cancel and Save. Saving SHALL apply all choices together without reconnecting and persist them across restarts. Existing guarantees for publishing state, events and discovery apply to selected categories. Availability and command permissions SHALL remain independent.

#### Scenario: First use or upgrade
- **WHEN** no selection has been saved
- **THEN** machine status, temperatures, live telemetry, water level, profiles and recipes, shot events, last shot, shot counters and battery diagnostics SHALL be enabled
- **AND** coffee and grinder, recent brews and Visualizer links SHALL require opt-in

#### Scenario: Dismiss a draft
- **WHEN** the user selects all or restores defaults and cancels
- **THEN** the stored selection and broker state SHALL remain unchanged

### Requirement: Publishing cleanup
Decenza SHALL stop sending excluded data and events, remove their discovery components, and clear retained state under the configured base topic even with retention or discovery off. It SHALL refresh newly selected state without replaying events.

#### Scenario: Offline deselection
- **WHEN** a category is disabled offline
- **THEN** the next connection SHALL clear its retained state before refreshing enabled values

#### Scenario: Keep brews without links
- **WHEN** Visualizer links is deselected while Recent brews stays enabled
- **THEN** the app SHALL clear the previous list and publish a list without URLs, even if a pending upload finishes

#### Scenario: Hide status
- **WHEN** Machine status is deselected
- **THEN** status entities SHALL disappear but availability inputs and the Stop button SHALL continue working
