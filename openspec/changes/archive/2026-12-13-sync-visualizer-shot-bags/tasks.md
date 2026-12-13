# Tasks

## 1. Resolve the assignment

- [x] 1.1 Verify essentials and bag detail payloads with sanitized fixtures. Extend tst_visualizershotparse for explicit, absent, malformed and unchanged IDs.
- [x] 1.2 Share resolution between scheduled and on-demand reads. Guard account, generation and Coffee Management state, pace and deduplicate lookups, and retain retry coverage.
- [x] 1.3 Resolve known IDs or import one verified bag with its archive and seen state. Reject collisions and ambiguous links.

## 2. Apply and verify

- [x] 2.1 Update the shot's bean-values reference transactionally, preserving dirty local edits and independent scalar pulls. Refresh history and review without echo or next-brew changes.
- [x] 2.2 Extend tst_dbmigration and sync coverage for four shots sharing an imported bag, unrelated shots, archived bags, concurrent corrections, account changes, disabled Coffee Management, stale replies and retries.
- [x] 2.3 Build and run tests via Qt Creator. Verify both directions, including reopening a shot after the cursor passed its correction.
- [x] 2.4 Update the wiki manual and VISUALIZER.md with the assignment behavior and remaining exceptions.

## 3. Inventory and diagnostics

- [x] 3.1 Discover active bags, resolve roasters, and sync nonblank names with conflict protection.
- [x] 3.2 Bound identity diagnostics and verify unchanged and bulk behavior.
- [x] 3.3 Cover inventory, rename, and snapshot preservation in tests and the manual.
