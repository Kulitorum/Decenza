# Spec Delta

## MODIFIED Requirements

### Requirement: Shot upload includes coffee_bag_id when CM active
When a shot is uploaded and Coffee Management is active, Visualizer's upload parser SHALL link it to a bag, and the system SHALL read that link back and store it on the shot's bean values row. A PATCH carrying `coffee_bag_id` (with `Accept: application/json` and a `{"shot": {...}}` body) SHALL be sent only when a saved shot is pointed at another bag.

#### Scenario: CM active with a known Visualizer bag
- **WHEN** CM state is `COFFEE_MANAGEMENT_ACTIVE` and a shot is uploaded
- **THEN** no `coffee_bag_id` is sent at upload; the parser's link is read back and stored on the shot's row
- **AND** `canonical_coffee_bag_id` when linked (accepted together; linking a bag server-side also auto-sets the canonical id from the bag)

#### Scenario: CM off or unknown
- **WHEN** CM state is `NO_COFFEE_MANAGEMENT`, `PREMIUM_NO_CM`, or `UNKNOWN`
- **THEN** shot writes SHALL carry only `canonical_coffee_bag_id` (existing behaviour, no change)

## REMOVED Requirements

### Requirement: Roaster find-or-create before bag creation
**Reason**: Decenza creates no coffee bag or roaster at upload; Visualizer's parser does, and the read-back enrichment sets the roaster's canonical id.
**Migration**: None.

### Requirement: Bag sync is idempotent across upload cycles
**Reason**: No client-side bag creation remains to make idempotent.
**Migration**: None.
