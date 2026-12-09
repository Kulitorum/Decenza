# Design

## Context

The grind badge comes from `ShotAnalysis::analyzeFlowVsGoal`. Its flow arm (Arm 1) averages flow against goal over flow-controlled phases, after trimming the pump ramp and a limiter-exit tail, skipping non-stationary goals, and only on KB-resolved profiles. It fires at a fixed 0.4 ml/s. `analyzeShot` has no access to the profile, so it cannot know a step's pressure limit. Four production paths call it: save (`shothistorystorage.cpp`), load/recompute (`shothistorystorage.cpp`), `convertShotRecord` (`shothistorystorage_serialize.cpp`), all three through `prepareAnalysisInputs`, plus `ShotSummarizer`'s history slow path, which parses the profile itself.

A prototype of the whole change exists, uncommitted, on branch `fix/grind-limiter-pinned`: the detector arm, the badge projection, and `shot_eval --db`. Only `shot_eval` passes limits to it; no production caller does yet.

## Goals / Non-Goals

**Goals:** catch a flow step held under goal at its pressure limit; keep every other detector result identical; keep production and `shot_eval` on the same detector code.

**Non-Goals:** changing the 0.4 ml/s flow threshold; changing Genius Grind's dialed-in gate; any new UI or badge type.

## Decisions

**Read the limit from the saved profile, not the pressure goal curve.** During a flow step the recorded pressure goal does not carry the limiter: on Mark's D-Flow / 42 it holds 2.88 bar for the whole pour against an 8.5 bar limit. The profile saved with the shot is the only correct source.

**Count inside Arm 1's own sample set.** The pinned count uses exactly the samples Arm 1 averages (same trims, stationarity filter and KB-resolved gate), so the new arm is never broader than the arm it extends, and a profile whose flow goal is a safety ceiling is already excluded.

**Thresholds: within 0.5 bar of the limit, flow 10% under goal, half the samples.** Rejected alternative: a plain relative rule (flow 10% under goal, no pressure condition). On Jeff's tablet it badged four shots rated 75+, and those shots were not systematically finer. Requiring the pressure condition removed every rated shot on the tablet and left one on Mark's (an 84 that was 19% under goal at the limit). Each of the 15 shots it newly badges on the tablet held 10 bar for most of the pour with flow starting near half of goal.

**One `Profile` helper for production, a JSON reader in `shot_eval`.** `prepareAnalysisInputs` and `ShotSummarizer` both already hold a parsed `Profile`; a single helper on the profile layer returns the flow steps' pressure limits for both. `shot_eval` deliberately avoids linking `Profile` (it drags in Qt Bluetooth via `profileframe`), so it keeps its own step reader, alongside the phase reader it already has.

**`shot_eval --db` mirrors the record loader.** It reads samples, the recorded phase markers with exit reasons, and `yield_override` as target weight (the column `ShotRecord::targetWeight` loads), opening the database read-only. Before the detector change it reproduced the stored grind badges on 1,258 of 1,258 tablet shots and 6,099 of 6,107 of Mark's.

## Risks / Trade-offs

- [A defaulted `framePressureLimitsBar` parameter that a production caller forgets to pass silently disables the arm] → pass it through `AnalysisInputs` so the three storage paths pick it up together, and add a test that analyses one shot through save, load and the history summary path and checks all three report limiter-pinned.
- [Badges recompute on load, so old D-Flow shots gain grind badges and leave Genius Grind's unrated pool] → intended; measured at under 1% of shots. A shot rated 75+ still counts.
- [Thresholds tuned on two users' D-Flow histories] → both databases are re-runnable through `shot_eval --db`; the corpus shot pins the behaviour.
- The expert-band requirement already mentions the firmware limiter as a corroborating clause only. This change uses the limit for the grind detector, not for the band, so that requirement is unaffected.

## Migration Plan

None. Badges are recomputed on every load; no schema change.
