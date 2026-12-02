# Tasks

## 1. Storage

- [x] 1.1 In the create path, find a same-kind, same-bean, same-roast-day bag (non-blank roast date only, conflicting Bean Base link dropped first) through the one same-bean lookup and reopen it instead of inserting, applying only a freeze; return it marked `reused`. Verify: `tst_coffeebags::createReusesTheBagOfTheSameRoast` (reuse of a finished bag in another date format and case, form details not applied, a refreeze clearing the old thaw, a finished-bag request getting its own bag, a conflicting link, a different date and a blank date making new bags); red with the lookup disabled.
- [x] 1.2 A reused bag emits what an update emits (active-bag cache, Visualizer push) plus the create commit that runs wake-on-restock. Verify: read in the completion handler; the live check in 2.1 shows the restored card.

- [x] 1.3 Freezing part of an open, opened, unfrozen bag (card Freeze, MCP update, a reused bag) records a thaw on its opened date and moves a later freeze back to it, in the shared update path; a finished-bag request (MCP placing a past shot's bean) always gets its own bag; the create runs in a DbWriteTxn. Verify: `tst_coffeebags::createReusesTheBagOfTheSameRoast` split, later-thaw, Freeze-button and never-opened cases; full suite.

## 2. Surfaces

- [x] 2.1 Change Beans dialog: on a reused bag, show "You already have this roast, so its bag was reopened. Use Edit to change its details." Verify: build (QML lint gate) and a live Restock with a finished bag's roast date (the earlier wording was checked live on the Wasm client).
- [x] 2.3 Ride-along fix in `ChangeBeansDialog.qml`: a date typed and then saved without leaving the field was dropped (it committed only on editingFinished). Save now commits each typed date field first; an untouched field never commits. Verify: `tst_customwidgethtml::beanFormRefusalAnnouncesWithoutSubmittingOrChangingDraft` asserts each save commits all four date fields; live Restock on the Wasm client kept a date typed straight before Add Bag.
- [x] 2.2 MCP `bag create`: reply `reused: true`; the waiter correlates through `sameBeanMatch`, the one same-bean compare. Verify: `tst_mcptools_write::bagCreateKindAndGating` reuse case; red with the lookup disabled.

## 3. Docs

- [x] 3.1 Beans manual page: one sentence that a restock of a roast date you already have reopens that bag. Verify: wiki diff reviewed (local, pushed with the release).
- [x] 3.2 Full suite through Qt Creator passes (203/203) and the text-invariants scripts pass locally.
