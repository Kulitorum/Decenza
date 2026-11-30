## Why

In the Change Beans search, a coffee you named yourself and have finished ranks below every Bean Base result. Mark types "yemen" and gets ten Bean Base beans ahead of his own Yemen West Haraz (#1993). A roaster who names each batch never finds their own past bags without scrolling. Every user is better served by a coffee they have actually brewed ranking above one they have not.

## What Changes

- Shot-history results with no matching Bean Base result move above Bean Base-only results: linked history first, then free-text history.
- The tier numbers change to match (history-linked 2, free-text 3, Bean Base-only 4), because the link-state pass re-sorts by tier number. Inventory stays 0, which is the only value QML reads.

## Capabilities

### Modified Capabilities

- `change-beans-dialog`: the ranking order of search results.

## Impact

`src/history/unifiedbeansearchmodel.{h,cpp}`, `tests/tst_coffeebags.cpp`. No QML, MCP or web change.
