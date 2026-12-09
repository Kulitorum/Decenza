## Context

`selectStartingShots` (`src/ai/dialing_blocks.cpp`) picks, per bag, the highest-rated 75+ shot, else the newest good shot (`Pick::Latest`), for the starting shot and for each profile's own `history` setting. Its rows come from raw `shots` columns: the calibration read deliberately avoids `loadShotRecordStatic`, which writes (badge drift, curve self-heal).

The Shot Summary's criticisms exist only as `ShotAnalysis::analyzeShot` output, recomputed on every open. `shot-analysis-pipeline` forbids persisting the expert-band result ("never frozen at save"), and the stored badge columns converge only when a shot is opened.

Every caller of the calibration already runs off the main thread: the Genius Grind widget and recipe wizard through `EquipmentServiceSource` (`QThread::create` + `withTempDb`), and the AI advisor and MCP on their worker threads.

## Goals / Non-Goals

**Goals:**
- Rank the `Pick::Latest` candidates by the same criticisms the Shot Summary shows, computed by the same code.
- Leave the analysis read-only from the calibration path.

**Non-Goals:**
- Changing the rated pick, the dialed-in gate, the conversion-key mining, or `sameUgs`.
- Showing the user why a shot was picked. The suggestion already names its starting shot.
- The "go coarser" nudge.

## Decisions

**D1. Compute the criticisms when the calibration runs; store nothing.** For each good row in the current bag, analyze the stored shot and rank it. Measured with `shot_eval` (the same analysis) over 1,258 shots: 2.9 s in a sanitizer Debug build on an M-series Mac, about 2 ms a shot. Bags hold a median of 25 shots on Jeff's tablet and 8 on Mark's database, and at most 119, so the worst bag costs about 0.25 s here, on a worker thread. Who waits: the Genius Grind widget and the wizard's hint refresh after a shot is saved. *Alternative, rejected:* a stored rank column, set at save and refreshed on load. That breaks the "never frozen" band requirement, goes stale until a shot is opened, and needs a migration over the whole history when only the current bag is ever read.

**D2. Analyze only the rows that can be picked.** Only current-bag rows reach `Pick::Latest` (the `currentBatch` filter), and only they are analyzed. If the bag has a shot rated 75+, the starting shot needs no analysis, but per-profile own settings still need it, so the analysis runs once per row and is shared by every pick.

**D3. One read-only "analyze a stored shot" function, shared with the load path.** Factor the part of `loadShotRecordStatic` that reads `shot_samples`, decompresses, builds `prepareAnalysisInputs` and calls `analyzeShot` into a function that returns `DetectorResults` and writes nothing. `loadShotRecordStatic` calls it and keeps its own writes. The calibration's result then cannot differ from what the Shot Summary shows (CLAUDE.md, one assembler). *Alternative, rejected:* calling `loadShotRecordStatic` from the calibration. It writes badge drift and corrected blobs from a read path, which the calibration's comment rules out.

**D4. The rank is a pure projection of `DetectorResults`, beside the badge projection.** Add `decenza::criticismRank(const DetectorResults&)` in `src/history/shotbadgeprojection.h`, returning a group and a distance:
- 0: no criticism;
- 1: transient channeling, or flow trend `rising`/`falling`;
- 2: outside the expert band, distance = how far outside;
- 3: any badge `decenza::deriveBadgesFromAnalysis` sets now, distance = `|grindFlowDeltaMlPerSec|`; a shot with no flow reading (a truncated pour) sorts last.

Group 3 is reachable because the dialed-in gate reads the stored badge columns, which converge only when a shot is opened: a shot saved under an older detector can pass the gate and still show a badge-level fault now. A flow-off-goal caution always sets the grind badge, so it has no group of its own.

The last group matched wins. `DetectorResults` gains `expertBandMissFraction` (0 when the band did not fire), set where the band line is built, so the distance is not re-derived from the line's text. It is the miss as a fraction of the rail crossed, so a bag mixing a pressure-band and a flow-band profile compares like with like.

**D5. `Pick::Latest` orders by (group, distance), then newest.** The rated branch is untouched. A shot whose samples are missing, or whose analysis yields no data, is group 0: that is what the Shot Summary shows it as.

## Risks / Trade-offs

- [A large bag on a slow tablet makes the Genius Grind result arrive later] → Measured above for the Mac only. Task 5.2 measures the worst bag on the tablet; if it is over half a second, analyze only the newest N good rows and record the figure at the call site.
- [The expert band disagrees with a user's taste (seven of Jeff's 11 top-rated D-Flow / Q shots with the band line peaked at 9.7-10.4 bar)] → A rating of 75+ still outranks every criticism, and ranking never removes a shot. A shot only loses its place to a cleaner one from the same bag.
- [The gain rests on one user's history] → Mark's data barely moves (5 suggestions), because his criticised shots are mostly badged already. The replay comparison is in the proposal; the change is a re-ordering that cannot lose a suggestion.
- [`DetectorResults` gains a field] → It is in-memory only. The MCP `detectorResults` envelope does not serialize it unless a task chooses to.
