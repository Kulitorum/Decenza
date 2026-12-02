# Spec Delta

## ADDED Requirements

### Requirement: Import from Beanconqueror entry point
Beside the "Bag of Coffee" and "Bag of Tea" creation entry points, the Beans window SHALL offer "Import from Beanconqueror", which opens the Beanconqueror import. After a confirmed import the inventory SHALL refresh to show the imported bags, and the active bag SHALL stay as it was.

#### Scenario: Import from the Beans window
- **WHEN** the user taps "Import from Beanconqueror"
- **THEN** the Beanconqueror import SHALL open

#### Scenario: Inventory after an import
- **GIVEN** an active bag
- **WHEN** an import completes
- **THEN** the inventory SHALL list the imported bags
- **AND** the active bag SHALL be unchanged
