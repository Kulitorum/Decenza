## 1. Analysis

- [x] 1.1 Add `expertBandMissFraction` to `ShotAnalysis::DetectorResults`, set where the band line is built in `analyzeShot` (0 when the band does not fire); a `tst_shotanalysis` case for a 10.2 bar peak against a 6-9 band reads 1.2/9
- [x] 1.2 Add `decenza::criticismRank(const DetectorResults&)` in `src/history/shotbadgeprojection.h` (groups 0-3 and distance per design D4); a `tst_shotanalysis` data-driven case per group, including "last group matched wins" and a preinfusion-only shot in group 0

## 2. Read-only analysis of a stored shot

- [x] 2.1 Factor the sample read, decompress, `prepareAnalysisInputs` and `analyzeShot` out of `loadShotRecordStatic` into one function that returns `DetectorResults` and writes nothing; `loadShotRecordStatic` calls it and keeps its writes; the existing load and badge tests pass unchanged
- [x] 2.2 A test asserting the new function leaves `updated_at` and the badge columns untouched on a shot whose stored badges are stale

## 3. Selection

- [x] 3.1 In `buildGrinderCalibrationBlock`, analyze each current-bag row once (design D2) and carry its rank on `CalRow`
- [x] 3.2 `selectStartingShots`: `Pick::Latest` orders by group, then distance, then newest; the rated branch is unchanged; update the function's comment
- [x] 3.3 `tst_dialing_blocks` cases for each `grinder-ugs-calibration` scenario added or changed by this change (clean older beats newer above band, nearest the band, prep before band, rating outranks a criticism, unrated least-criticised own setting, no samples counts as clean); existing starting-shot cases still pass

## 4. Docs

- [x] 4.1 `docs/SHOT_REVIEW.md`: name the calibration as the expert band's third consumer, and that it reads the recomputed result
- [x] 4.2 `docs/CLAUDE_MD/TESTING.md` (grind_replay section): note that for unrated bags the "settled" yardstick favours the latest grind, so a change like this one is judged by the criticisms of the shots pulled at the suggested grind
- [x] 4.3 Wiki manual: read the Genius Grind entry; if it says the suggestion starts from the latest shot, rewrite that sentence in place (no net growth); otherwise no change

## 5. Verification

- [x] 5.1 `tools/grind_replay` on Jeff's tablet and Mark's databases against `main`: no suggestion lost, and the share of shots pulled at the suggested grind that drew a criticism is no worse than the experiment's 47% (tablet)
  - Result (2026-12-09, scored by `shot_eval --db` `criticismGroup`): no suggestion lost. Tablet criticised 61% → 48%, above band 35% → 23%. Mark DF83V criticised 39% → 26%; above band 2 → 10 shots, 9 of them one Adaptive v2 bag where every candidate was criticised.
- [ ] 5.2 Time the worst bag's calibration on the Android tablet (the hint log or an MCP `dialing_get_grinder_calibration` call); if over 0.5 s, cap the analyzed rows to the newest N and record the figure at the call site
  - Held for the next tablet beta. Mac Debug replay: 1,258 shots in 54 s, 6,107 in 265 s, each running many calibrations.
- [x] 5.3 Full test suite in Qt Creator
