## Context

The live graph is fed by one host-owned stream, `LiveShotGraphState`, in the app and in the web client. It sends a full snapshot when a shot starts and appends after that. The curves are drawn by `FastLineRenderer`, outside Qt Graphs, because every change to a Qt Graphs series redraws all of them.

Genius Grind already answers "which of these shots is the one to reproduce" for its starting shot: the highest rating from 75, else the least-criticised shot that hit its target. The rule sat inside the grind calibration, mixed with what only a grind number needs: a numeric setting, a profile on the UGS chart, one equipment package and the current roast batch.

## Goals / Non-Goals

**Goals:** the shot to aim for, or the last shot, visible from the start of the pour at no cost to the shot.

**Non-Goals:**

- Choosing any other shot to compare with. Compare does that.
- Drawing both at once. One is enough to compare with, and two crowd the graph.
- Temperature, goals, step markers and the advanced curves of the earlier shot. They would crowd the graph and say little about a grind change.
- Showing it on Shot Review, which has its own comparison with the previous shot.
- Changing what Shot Review calls the previous shot, or what Genius Grind suggests.

## Decisions

**1. The host picks the shot once, when the espresso cycle starts.** `MainController` asks for one saved before that moment. Asking from QML instead would return the shot just pulled if the page were rebuilt after the save. Changing the option during a shot drops the curves and asks again with the same start time; only the latest request's answer is drawn.

**2. Recipe first, then beans and profile.** Both choices look at shots on the running profile, from the active recipe first. When that gives nothing, or no recipe is active, shots with the same roaster and coffee count, from any bag. The profile must match even within a recipe, since a recipe can be edited to another one and its old curves would then be the wrong target. Equipment does not have to match: that matters for a grind number, not for the shape of a shot.

**3. One picking rule.** `ShotMerit` holds the ratings, the weight and badge rules, the on-target test and the pick. Genius Grind keeps its own limits on which shots enter. The espresso-only limit stays with it too, so a filter or tea recipe can have a best prior shot.

**4. No good shot, no curves.** When nothing is rated from 75 and nothing hit its target cleanly, Best Prior Shot draws nothing rather than a poor example.

**5. The curves travel as three more series in the live snapshot.** Validation, limits and delivery to the web client then need no second path. When a read finishes, the host resets the stream, which at that point holds next to no samples.

**6. Drawn by three more `FastLineRenderer`s under the live ones.** Their points are set once. They rebuild only when an axis or the plot's size changes. The renderer used to skip the size: a live curve's next sample hid that, but the plot changes height as a shot starts, which left curves set once drawn at the old height. Stretching the time axis to the earlier shot means it changes less often than now.

**7. Wide and faint.** The bands keep the live curves' colors, which say what is measured. Their width keeps them from being taken for one of the thin live curves.

**8. Clipped to the plot.** The weight axis keeps following this shot's target, so a heavier earlier shot runs off the top instead of squashing the current one.

**9. One stored choice, not two switches.** `graph/priorShot` holds `off`, `best` or `previous`, so the two can't both be on. It starts the way Step Endings does: stored on first start from the advanced curves setting, as `best` or `off`, and separate after that. The best shot is the more useful of the two.

## Risks / Trade-offs

- [More lines on a busy graph] → Fainter than the live ones, off unless Advanced Curves is on, and easy to turn off.
- [Picking the best can mean analyzing many shots] → Only when none is rated from 75. At 2-3 ms a shot on the tablet, 120 unrated shots take about a third of a second on the database worker thread, and the curves appear when it finishes.
