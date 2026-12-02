# Proposal

## Why

A bag is one coffee and one roast, but adding a bag never checks whether that bag already exists. Add and Restock with a roast date the user already has, from the Beans window or MCP, make a second bag of the same roast, and the shelf and its finished list fill with duplicates.

## What Changes

- Creating a bag (Beans window Add, Restock, the Change Beans dialog outside a historical shot, MCP `bag create`) reuses an existing bag of the same kind, the same bean and the same roast day instead of inserting a second one. A finished match returns to inventory.
- The reused bag takes only its return to inventory and a freeze entered on the form; its other details change through Edit.
- A blank roast date never matches, so a bag saved without a roast date is always new.
- Freezing part of an open bag in use (card Freeze, MCP, or a reused bag) keeps the date given and records a same-day thaw for the portion still in use, which keeps its opened date; the next shot no longer re-stamps that date or reads the beans as ground from the freezer.
- The dialog says the bag was reopened and points to Edit; MCP's reply carries `reused: true`.

## Capabilities

### New Capabilities

### Modified Capabilities

- `bag-inventory-view`: Restock and Add reuse a same-roast bag instead of always creating one.
- `bag-freeze-lifecycle`: the card's Freeze on an opened bag records a same-day thaw for the portion in use.

## Impact

`CoffeeBagStorage` create path, `ChangeBeansDialog.qml` (reuse message), MCP `bag create` reply, `tst_coffeebags`, the Beans manual page. No schema change.
