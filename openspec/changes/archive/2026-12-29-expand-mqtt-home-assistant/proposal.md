# Proposal

## Why

Home Assistant can already select a recipe and follow an extraction, but a dashboard cannot show what coffee is set up, compare recent brews, open a shot on Visualizer or warn of a low tablet or scale battery. Decenza already has these data, so users should be able to see them through the MQTT connection they have.

## What Changes

Deliver a read-only dashboard update first. Add a publishing dialog on the native and browser settings page. Users choose MQTT categories, preview defaults, cancel or save the selection together. Preserve existing categories and enable battery diagnostics by default. Require explicit selection for coffee details, recent brews and Visualizer links. Remove disabled data from retained MQTT state and Home Assistant discovery.

- Show the last saved shot's Visualizer link and announce when a link becomes available.
- Provide the newest 20 brews with compact statistics and links for a dashboard table.
- Report tablet charge percentage, charging status and scale battery percentage where measured.
- Show the current beans, roast, grinder, dose and target yield alongside the existing recipe selector.

Stop after delivering and evaluating those four features and the publishing dialog. The design includes independent follow-up plans for scale tare, quieter idle telemetry and shot ratings with tasting notes. Decide on each after reviewing the first deliverable. Only selected items proceed through a subsequent change. The first delivery can ship and archive on its own.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `mqtt-home-automation` gains read-only MQTT state, discovery components and a Visualizer link event. Existing commands, shot events, entity identities and telemetry cadence remain compatible.

## Impact

Extends MqttClient, controller wiring and asynchronous history reads, with tests and Home Assistant examples in docs/HOME_AUTOMATION.md. Broker subscribers can see additional coffee and history data, including links. Document that exposure and retention. No new HA component, cloud lookup, database migration or dependency is required.
