## MODIFIED Requirements

### Requirement: A card offers "Freeze" on a bag not yet frozen
A bag card in inventory with no `frozenDate` SHALL offer "Freeze" where a frozen bag offers "Thaw" (`InventoryBag::cardActions`, so the web page offers it too). It opens a date picker defaulted to today, no earlier than the roast date, and sets `frozenDate`. On a bag never opened it records no thaw, because shots can be ground straight from the freezer; on an opened bag it also records a thaw on the same day for the portion still in use, which keeps its opened date (`bag-inventory-view`).

#### Scenario: Freezing a bag in use
- **WHEN** the user taps Freeze on a bag with shots and an opened date, and confirms today
- **THEN** `frozenDate` and `defrostDate` SHALL both be today and `openedDate` SHALL keep its value
- **AND** the card SHALL then offer Thaw instead of Freeze

#### Scenario: Freezing a bag never opened
- **WHEN** the user taps Freeze on a bag with no opened date and confirms today
- **THEN** `frozenDate` SHALL be today and `defrostDate` SHALL stay unset
