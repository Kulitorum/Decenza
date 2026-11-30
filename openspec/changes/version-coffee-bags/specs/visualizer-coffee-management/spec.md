# Spec Delta

## ADDED Requirements

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot on Visualizer is pointed at a bag's current values and that bag has a Visualizer bag, the shot's update SHALL link it to that Visualizer bag (`coffee_bag_id`) and send the bean's fields and canonical id, so Visualizer stops overwriting it from the old bag.

#### Scenario: Re-pointing to a synced bag
- **WHEN** the user changes an uploaded shot from bag A to bag B, which has a Visualizer bag
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag and shows bag B's bean

### Requirement: A re-pointed shot Visualizer cannot hold is unlinked
When a saved shot on Visualizer loses its bean, is pointed at values that are not its bag's current values or at a bag with no Visualizer bag, or Visualizer refuses the link, the update SHALL unlink it from its coffee bag (`coffee_bag_id: null`) and send its bean fields with the new canonical id or a cleared one, so Visualizer keeps the values the shot shows.

#### Scenario: Re-pointing to a bag Visualizer does not have
- **WHEN** the user changes an uploaded shot to a bag with no Visualizer bag
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the new bean, not bag A's

#### Scenario: Correcting to an older values row
- **WHEN** an uploaded shot is corrected to a values row of bag B that is not B's current row
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the values the shot records

#### Scenario: Clearing an uploaded shot's bean
- **WHEN** the user clears the bean of a shot that is on Visualizer and linked to a coffee bag there
- **THEN** the shot is unlinked from that coffee bag and its bean fields and canonical id are cleared on visualizer.coffee

