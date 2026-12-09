## Why

When no shot of the bag is rated 75+, Genius Grind starts from the newest good shot, even when that shot's own Shot Summary says it missed: peak pressure above the profile's band, brief channeling, flow eroding. Most users rarely rate, so this is the common case: on Jeff's tablet 230 of 1,258 shots peaked above their profile's band (194 on D-Flow / Q), and an unrated one of those can be the shot Genius Grind works from.

Replayed over Jeff's tablet history (`tools/grind_replay`, experiment branch), starting from the least-criticised good shot instead of the newest:
- 35 of 777 suggestions change, none lost. Of the shots pulled at the suggested grind (same bag and profile), the share that drew a criticism falls from 58% to 47%, and the share that peaked above the band from 36% to 23%.
- Ruling criticised shots out entirely aims about as well (44%, 24%) but loses 56 suggestions, on bags where every recent shot drew one. Ranking keeps them.
- Mark's 6,107 shots: 5 suggestions change. His criticised shots are mostly already badged.
- Against the replay's "where the user settled" yardstick the change scores neutral to worse, because for unrated bags that yardstick is the median of the last three grinds, which counts an overshooting grind as correct.

## What Changes

- The unrated starting shot, and a profile's own `history` setting, become the **least-criticised** good shot of the bag rather than the newest. Order: no criticism; prep-only criticism (transient channeling, flow rising or falling); outside the profile's expert band, nearest the band first; a fault the summary badges now (its stored badge can be out of date), nearest the flow goal first. The newest shot breaks a tie.
- The criticisms are the Shot Summary's own, from `ShotAnalysis::analyzeShot`, recomputed from each candidate shot when the suggestion is computed. Nothing new is stored.
- Unchanged: a shot rated 75+ still outranks everything, by rating; a shot rated under 50 still never counts; badged shots still count only when rated 75+; the dialed-in gate, the conversion-key mining and the `sameUgs` source are untouched.
- The expert band gains one consumer: it may order Genius Grind's candidate shots. It still sets no badge and is still not persisted. The `shot-analysis-pipeline` requirement that limits the band to the summary line and verdict category is amended to say so.
- Out of scope: suggesting a step coarser when even the least-criticised shot ran above the band.

## Capabilities

### New Capabilities

### Modified Capabilities
- `grinder-ugs-calibration`: the starting shot and a profile's own `history` setting follow the least-criticised good shot, not the latest.
- `dialing-context-payload`: the `history` source in the `grinderCalibration` block names the least-criticised good shot.
- `shot-analysis-pipeline`: the expert-band signal may also rank Genius Grind's candidate shots (still no badge, nothing persisted).

## Impact

- `src/ai/shotanalysis.{h,cpp}`: `DetectorResults` carries how far outside the expert band a shot ran, so the ranking reads it rather than re-deriving it.
- `src/ai/dialing_blocks.cpp`: `selectStartingShots` ranks candidates; the calibration read analyzes the current bag's good shots on its existing worker thread.
- `tests/tst_dialing_blocks.cpp`, `tests/tst_shotanalysis.cpp`: ranking cases and the band distance.
- Every surface reading `selectStartingShots`: the Genius Grind widget, the recipe wizard, and the AI advisor's calibration block.
- `docs/SHOT_REVIEW.md` (the band's consumers) and the wiki manual's Genius Grind entry if it says "latest shot".
