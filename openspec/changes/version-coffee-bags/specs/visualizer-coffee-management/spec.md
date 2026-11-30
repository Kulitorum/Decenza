# Spec Delta

## ADDED Requirements

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot on Visualizer is pointed at a bag's current values and that bag has a Visualizer bag last seen holding the same roaster, name, roast date, roast level and Bean Base link, the shot's update SHALL link it to that Visualizer bag (`coffee_bag_id`) and send the bean's fields and canonical id, so Visualizer stops overwriting it from the old bag.

#### Scenario: Re-pointing to a synced bag
- **WHEN** the user changes an uploaded shot from bag A to bag B, which has a Visualizer bag
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag and shows bag B's bean

### Requirement: A re-pointed shot Visualizer cannot hold is unlinked
When a saved shot on Visualizer loses its bean, is pointed at values that are not its bag's current values or at a bag with no Visualizer bag or one not last seen holding those values, or Visualizer refuses the link (the 422 "Coffee bag must belong to the shot's owner"), the update SHALL unlink it from its coffee bag and send its bean fields and canonical id, so Visualizer keeps the values the shot shows.

#### Scenario: Re-pointing to a bag Visualizer does not have
- **WHEN** the user changes an uploaded shot to a bag with no Visualizer bag
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the new bean, not bag A's

#### Scenario: Correcting to an older values row
- **WHEN** an uploaded shot is corrected to a values row of bag B that is not B's current row
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the values the shot records

#### Scenario: Clearing an uploaded shot's bean
- **WHEN** the user clears the bean of a shot that is on Visualizer and linked to a coffee bag there
- **THEN** the shot is unlinked from that coffee bag and its bean fields and canonical id are cleared on visualizer.coffee

### Requirement: How an unlink is sent
An unlink SHALL send `coffee_bag_id: null` only while Coffee Management is on or unknown, and SHALL always send `canonical_coffee_bag_id`: the shot's values row's id when it names the shot's coffee, else null. Visualizer otherwise refills a bag-less shot's name from its old canonical record.

#### Scenario: Unlinking a shot whose new bean has no Bean Base link
- **WHEN** a shot linked to bag A is re-pointed to a bag with no Visualizer bag and no Bean Base link
- **THEN** the update sends `coffee_bag_id: null` and `canonical_coffee_bag_id: null`, and the shot shows its own bean, not bag A's

