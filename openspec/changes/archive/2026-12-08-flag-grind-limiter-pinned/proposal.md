# Proposal

## Why

Issue #2321: a D-Flow shot ground too fine (flow held under its 2.19 ml/s goal, pressure at the 8.5 bar limit for the whole pour) got no grind badge, because flow averaged only 0.27 ml/s under goal and the grind detector's flow arm needs 0.4. Stop-at-weight then ended it on target, so Genius Grind counted it as dialed-in and moved the profile's grind setting finer. The puck holding flow under goal while the pump sits at its pressure limit is the direct sign of a too-fine grind, and the detector does not read it.

## What Changes

- The grind detector gains a limiter-pinned arm. In a flow-controlled step that has a pressure limiter, when at least half of the flow arm's analysed samples have pressure within 0.5 bar of the limit and flow more than 10% under goal, the shot is diagnosed too fine: grind issue badge, a "grind too fine" summary line, the grind-fine verdict, and never "verified clean".
- `analyzeShot` receives each profile frame's pressure limit (flow steps only), read from the shot's own saved profile by every production caller.
- `tools/shot_eval` passes each flow step's limiter to the detector, from the shot's saved profile, and reports `limiterPinned`. (Its `--db shots.db` input ships in #2327.)
- Genius Grind is unchanged: a badged shot is already left out unless rated 75 or higher.

Measured with `shot_eval --db`: Mark's 6,107-shot backup gains 57 grind badges, 56 on D-Flow profiles and one on Adaptive v2, two on rated shots (84, 75); Jeff's tablet (1,258 shots) gains 15, all D-Flow / Q, none rated. No badge is cleared and no other badge changes (Mark's 7 other differences from the stored badges predate this change). Four of these shots store their limiter under the legacy `max_flow_or_pressure` key, which the first prototype missed. The arm runs on every profile with a pressure-limited flow step (Adaptive, Blooming, Rao Allongé, A-Flow among them); on these two histories it newly badges one non-D-Flow shot.

## Capabilities

### New Capabilities

### Modified Capabilities
- `shot-analysis-pipeline`: the grind detector adds the limiter-pinned arm; the grind badge projection, the verified-clean gate and the analysis inputs change to carry it.

## Impact

- `src/ai/shotanalysis.{h,cpp}`: `GrindCheck::limiterPinned`, `DetectorResults::grindLimiterPinned`, new `framePressureLimitsBar` input on `analyzeFlowVsGoal` / `analyzeShot` / `detectGrindIssue`.
- `src/history/shotbadgeprojection.h`: grind badge includes the new arm.
- `src/history/shothistorystorage_internal.{h,cpp}` (`AnalysisInputs`, `prepareAnalysisInputs`) and `src/ai/shotsummarizer.cpp` (slow path): pass the limits.
- `src/profile/`: one helper that reads the flow steps' pressure limits from a `Profile`.
- `tools/shot_eval/main.cpp`, `tests/tst_shotanalysis.cpp`, `tests/data/shots/` corpus, `docs/SHOT_REVIEW.md`.
- Existing shots: badges are recomputed on load, so up to ~1% more grind badges appear on old D-Flow shots, which in turn leave Genius Grind's unrated pool.
