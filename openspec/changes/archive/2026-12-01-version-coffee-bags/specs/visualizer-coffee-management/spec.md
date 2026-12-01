# Spec Delta

## ADDED Requirements

### Requirement: A bag has one Visualizer bag
A bag SHALL keep one Visualizer bag, updated on every change as today, and every uploaded shot of the bag SHALL be linked to it, so older shots on visualizer.coffee show the bag's latest values. After an upload, when the bag already has a Visualizer bag and Visualizer linked the shot to a different one (the shot recorded older values), the system SHALL re-link the shot to the bag's Visualizer bag and SHALL NOT move the bag's link.

#### Scenario: Uploading a shot from before a rename
- **WHEN** a shot pulled before its bag was renamed is uploaded afterwards and Visualizer files it under a bag with the old name
- **THEN** the shot is re-linked to the bag's Visualizer bag, and the bag's link is unchanged


### Requirement: A bag first links to a Visualizer bag matching it
A bag with no Visualizer bag, or whose Visualizer bag no longer exists on visualizer.coffee, SHALL link only to a Visualizer bag whose roaster, name and roast date match the bag's current values. When an upload was filed under one that does not match, the system SHALL find the matching Visualizer bag or create it, link the bag to it, re-link the shot there, and leave the other Visualizer bag unchanged.

#### Scenario: First upload of a bag
- **WHEN** a shot is uploaded from a bag with no Visualizer bag, and Visualizer files it under a bag matching the bag's current values
- **THEN** the bag links to that Visualizer bag, as today

#### Scenario: First upload is a shot from before a rename
- **WHEN** a bag's first uploaded shot recorded older values and Visualizer files it under a bag with the old name
- **THEN** the bag links to a Visualizer bag with its current name and roast date, found or created, the shot is re-linked there, and the old-name Visualizer bag and its other shots are not changed

#### Scenario: The bag's Visualizer bag was deleted
- **WHEN** a bag's Visualizer bag was deleted on visualizer.coffee and a shot of the bag is uploaded
- **THEN** the bag links to a matching Visualizer bag, found or created, instead of re-linking shots to the deleted one

#### Scenario: Found bag differs only in roast level or details
- **WHEN** the matching Visualizer bag found for a bag has the same roaster, name and roast date but a different roast level or details
- **THEN** the bag links to it and its current values are pushed to it, as any bag edit is

### Requirement: Changing a shot's bag re-links it on Visualizer
When a saved shot on Visualizer is pointed at another bag that has a Visualizer bag, its update SHALL link it to that Visualizer bag (`coffee_bag_id`, sent only while Coffee Management is on), so the shot follows its new bag.

#### Scenario: Re-pointing to a synced bag
- **WHEN** the user changes an uploaded shot from bag A to bag B, which has a Visualizer bag
- **THEN** the shot on visualizer.coffee links bag B's Visualizer bag

### Requirement: A shot with no Visualizer bag to follow is unlinked
When a saved shot on Visualizer loses its bean, or is pointed at a bag with no Visualizer bag, or Visualizer refuses the link (the 422 "Coffee bag must belong to the shot's owner", which is also what a Visualizer bag deleted on visualizer.coffee returns), the update SHALL unlink it from its coffee bag and send its bean fields and canonical id, so Visualizer shows the shot's own bean.

#### Scenario: Re-pointing to a bag Visualizer does not have
- **WHEN** the user changes an uploaded shot to a bag with no Visualizer bag
- **THEN** the shot on visualizer.coffee is unlinked from its coffee bag and shows the new bean, not bag A's

#### Scenario: Clearing an uploaded shot's bean
- **WHEN** the user clears the bean of a shot that is on Visualizer and linked to a coffee bag there
- **THEN** the shot is unlinked from that coffee bag and its bean fields and canonical id are cleared on visualizer.coffee

#### Scenario: The bag gets a Visualizer bag later
- **WHEN** a shot was unlinked because its bag had no Visualizer bag, and a later upload gives the bag one
- **THEN** the shot's next update links it to that Visualizer bag

### Requirement: A link change is sent whole whatever Coffee Management is
A saved shot's link change SHALL be sent in one update whether Coffee Management is on, off or not yet known: `coffee_bag_id` (its bag's Visualizer bag, or null), its bean fields, and `canonical_coffee_bag_id`. An account without Coffee Management ignores `coffee_bag_id` and keeps the bean fields. Once accepted, the change is not sent again.

#### Scenario: Re-pointing a shot right after launch
- **WHEN** the user re-points an uploaded shot before any upload has confirmed Coffee Management
- **THEN** one update sends the shot's new link with its bean fields, and the shot on visualizer.coffee does not keep its old coffee bag

### Requirement: How an unlink is sent
An unlink SHALL send `coffee_bag_id: null`, and SHALL always send `canonical_coffee_bag_id`: the shot's values row's id when it names the shot's coffee, else null. Visualizer otherwise refills a bag-less shot's name from its old canonical record.

#### Scenario: Unlinking a shot whose new bean has no Bean Base link
- **WHEN** a shot linked to bag A is re-pointed to a bag with no Visualizer bag and no Bean Base link
- **THEN** the update sends `coffee_bag_id: null` and `canonical_coffee_bag_id: null`, and the shot shows its own bean, not bag A's

## MODIFIED Requirements

### Requirement: No remote bag creation when CM is off
When CM state is `PREMIUM_NO_CM`, `NO_COFFEE_MANAGEMENT`, or `UNKNOWN` (beyond the probe itself), the system SHALL NOT create remote bags or roasters. An upload's own writes carry only `canonical_coffee_bag_id`; a re-pointed shot's link change is sent whole ("A link change is sent whole whatever Coffee Management is"), and a CM-off server drops its `coffee_bag_id`. A CM-off user's remote bag list is dormant server state they never see — adding to it is clutter.

#### Scenario: CM-off upload
- **WHEN** a shot uploads while CM state is `PREMIUM_NO_CM`
- **THEN** no POST to /api/coffee_bags or /api/roasters SHALL occur
- **AND** the upload's metadata PATCH SHALL include `canonical_coffee_bag_id` only
