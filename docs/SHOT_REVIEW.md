# Shot review

## 1. Review and editing

[PostShotReviewPage](../qml/pages/PostShotReviewPage.qml) handles the end of a
shot and reopening a saved shot. Verify both entry paths, including navigation
to another shot while data is pending. Native and Wasm use the same page.
Check [browser routes](../qml/components/BrowserRouteHistory.js) for deep links.

- [ShotReviewActions](../src/remote/shotreviewactionssource.cpp) handles host
  operations. [ShotReviewCommit](../src/history/shotreviewcommit.h) separates
  edits to the recorded shot from changes intended for the next brew. Verify
  equipment identity and stale snapshots before applying a carry-forward.
- [Review sessions](../src/remote/shotreviewsessions.h) track views and upload
  leases. A covered page and a closed review have different lifetimes. A
  refractometer result belongs to the shot associated with the measurement.
- A [Visualizer refresh](CLAUDE_MD/VISUALIZER.md) can move a shot to another
  bag. Keep untouched undo and carry-forward baselines aligned with the update.
  Renaming the same bag must preserve the shot’s historical bean values.

## 2. Detectors

Start at [ShotAnalysis::analyzeShot](../src/ai/shotanalysis.cpp). Read the
[typed results and thresholds](../src/ai/shotanalysis.h) and the relevant
[detector cases](../tests/tst_shotanalysis.cpp) together. Keep gating and
precedence in that pipeline. A skipped check is different from a clean result.

| Symptom | What to inspect first |
|---|---|
| Unexpectedly clean short shot | Missing samples, phase boundaries, beverage eligibility and early returns. |
| Puck failure plus implausible advice | A truncated pour suppresses channeling, flow trend and grind analysis. First-frame detection is independent. |
| Channeling on a lever, bloom or soak | Profile flags, pressure versus flow control, goal changes and eligible windows. Use the shared [conductance math](../src/ai/conductance.h). |
| Grind warning | Check the actual control mode, limiter, target, stop reason and whether there was enough usable data. Flow deviation alone cannot explain every flag. |
| First step reported skipped | Distinguish a missing first frame from one observed briefly. Compare configured duration, early-exit criteria and sample timing. Test single-frame profiles too. |

## 3. Shot Summary

The same analysis supplies observations, verdict and structured detector results.
Use [shot serialization](../src/history/shothistorystorage_serialize.cpp) to
trace what reaches the page. Preserve the distinction between an observation,
a caution and the overall verdict.

- [Advisor](../src/ai/shotsummarizer.cpp) and [MCP](../src/mcp/mcptools_shots_helpers.h)
  consume the analysis. Keep display prose separate from machine-readable
  fields. Check both when adding a detector or changing eligibility.
- [Genius Grind](../src/ai/dialing_blocks.cpp) uses criticism ranking from
  [the badge projection](../src/history/shotbadgeprojection.h). A shot can have
  no badge and still carry a transient channel or trend.
- For estimated readings and uncertainty see [PORTAL](PORTAL.md).

## 4. Persistence semantics

[Shot history storage](../src/history/shothistorystorage.cpp) analyzes at save
and recomputes on detail load. `deriveBadgesFromAnalysis` owns the projection.
Only sustained channeling sets its badge. Grind requires usable data.
Reuse `cachedAnalysis` only while its inputs remain valid.

A loaded detail record carries recomputed flags. When the stored flags differ,
`loadShotRecordStatic` attempts an update on its connection. `requestShot`
emits `shotBadgesUpdated` after a successful repair. Read-only callers can see
new results without changing the database.

[History filters](../src/history/shothistorystorage_queries.cpp) and MCP lists
can still reflect older stored flags for shots that have not been reopened.
Verify list and detail separately after changing a detector. See
[shot history](SHOT_HISTORY.md) for storage and [recipes](CLAUDE_MD/RECIPES.md)
for the saved yield anchor.

## Verification

Use [shot replay](CLAUDE_MD/TESTING.md#shot-replay) for recorded curves. Check
the actual summary, badge projection and list behavior. Include an intentionally
suppressed case and one that should still be detected. For review mutations
exercise [action tests](../tests/tst_shotreviewactions.cpp) and the shared UI.
