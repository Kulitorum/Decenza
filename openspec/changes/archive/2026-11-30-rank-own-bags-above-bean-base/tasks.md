## 1. Ranking

- [x] 1.1 Renumber `UnifiedBeanSearchModel::Tier` so history-linked and free-text history precede Bean Base-only, and concatenate in that order in `mergeLanes`.
- [x] 1.2 Update `tst_coffeebags`: the tier-order test, the tier-value contract, and the link-state rows that use tier 2.

## 2. Validation

- [x] 2.1 Build and full test suite green through Qt Creator: 203/203 (2026-11-30). With the old merge order restored, `mergeLanesOwnHistoryAboveCanonicalOnly` fails at the first row.
- [x] 2.2 Manual: checked. `Manual.md` does not describe the search order, so no edit is needed.
