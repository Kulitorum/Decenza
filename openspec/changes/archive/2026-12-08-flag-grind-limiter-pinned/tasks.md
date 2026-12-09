# Tasks

## 1. shot_eval reads a shots.db

- [x] 1.1 `--db shots.db` input in `tools/shot_eval/main.cpp`: shipped in #2327, which this PR builds on
- [x] 1.2 `--db` row in `docs/CLAUDE_MD/TESTING.md`: shipped in #2327
- [x] 1.3 shot_eval passes each flow step's limiter from the shot's saved profile (`limiter.value`, else the legacy `max_flow_or_pressure`, as `ProfileFrame::fromJson` reads them) and reports `limiterPinned` in `--json`

## 2. Detector arm

- [x] 2.1 Add the limiter-pinned arm to `analyzeFlowVsGoal` with the `GRIND_LIMITER_PIN_*` constants, `GrindCheck::limiterPinned`, `DetectorResults::grindLimiterPinned`, the summary line, the grind-fine verdict and the verified-clean exclusion; add `limiterPinned` to `detectGrindIssue`. Verify with `tst_shotanalysis` cases for each spec scenario: pinned fires, under-goal below the limit does not, brief touch does not, no limits supplied gives byte-identical results; break the arm and watch them go red.
- [x] 2.2 Add `d.grindLimiterPinned` to the grind badge in `src/history/shotbadgeprojection.h` and its header comment; verify with a projection test for "limiter-pinned within the flow tolerance fires the badge".
- [x] 2.3 Update `docs/SHOT_REVIEW.md` §2.2 (Grind issue) with the arm, its three thresholds and the badge mapping row; verify the doc names the same constants as the code.

## 3. Production callers pass the limits

- [x] 3.1 Add one profile-layer helper returning each frame's pressure limit (flow steps only, 0 otherwise) from a parsed `Profile`; verify with a test on a D-Flow profile (`[0, 0, 8.5]`) and a pressure-only profile (all 0).
- [x] 3.2 Carry the limits in `AnalysisInputs` from `prepareAnalysisInputs` and pass them at the save, load and `convertShotRecord` `analyzeShot` calls; pass the same helper's result from `ShotSummarizer`'s history slow path. Verify with a test that analyses one limiter-pinned shot through save, load and the history summary path and gets limiter-pinned from all three.
- [x] 3.3 Add the limiter-pinned D-Flow / Q shot from Jeff's tablet (Oct 10, 11:31 AM; its own export) as `tests/data/shots/dflow_q_limiter_pinned.json`, expecting `grindIssue: true`. Its flow sits 0.393 ml/s under goal, inside the 0.4 tolerance; `shot_eval --validate` passes 23/23 and fails on this fixture alone with the arm disabled

## 4. Integration checks

- [x] 4.1 Re-run `shot_eval --db` on Mark's backup and the tablet copy: +57 / +15 grind badges from the arm, none cleared, no other badge changed (Mark's 7 other differences and 1 cleared predate it, present on the unchanged detector)
- [x] 4.2 Run the full suite through Qt Creator (`run_tests`, scope `all`); verify green.
- [x] 4.3 Check the wiki manual's grind-issue badge wording: the manual does not describe the grind badge, so no change

## Workflow follow-up

- Run the `audit-code` gate, resolve Codex P1/P2 threads, then `openspec archive flag-grind-limiter-pinned --yes` as the PR's last commit.
- Reply on issue #2321 once merged.
