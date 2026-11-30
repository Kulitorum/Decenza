# Spec Delta

## ADDED Requirements

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot on Visualizer is pointed at another bag, its update SHALL link it to that bag's Visualizer bag (`coffee_bag_id`) and send the new bean's fields and canonical id, so Visualizer stops overwriting it from the old bag. When the new bag has no Visualizer bag, or Visualizer refuses the link, the update SHALL unlink the shot from its coffee bag (`coffee_bag_id: null`) and send its bean fields with the new canonical id or a cleared one.

#### Scenario: Re-pointing to a synced bag
- **WHEN** the user changes an uploaded shot from bag A to bag B, which has a Visualizer bag
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag and shows bag B's bean

#### Scenario: Re-pointing to a bag Visualizer does not have
- **WHEN** the user changes an uploaded shot to a bag with no Visualizer bag
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the new bean, not bag A's
