## Why

While dialing in, the question during a pour is whether the last change worked. Today the answer needs the shot to finish and a trip to Compare. Beanie, one of Decaid's skins, draws an earlier shot faintly under the running one, and it was the first recommendation of the `survey-decaid-skins` change.

## What Changes

- The live graph can draw the pressure, flow and weight of one earlier shot as wide, faint bands behind the current ones: either the **Best Prior Shot** or the **Previous Shot**.
- It comes from the same recipe, or from the same beans and profile when the recipe has no shot to offer.
- The best prior shot is picked by the rule Genius Grind uses for its starting shot. That rule moves into one place that both call.
- While an earlier shot is drawn, the time axis reaches at least to its end, so the current curves fill in over it.
- An Earlier Shot dropdown (Off, Best Prior Shot, Previous Shot) picks it, in the live screen's extraction view options and in the Extraction View card under Settings → Machine. It starts on Best Prior Shot when Advanced Curves is on, else Off.
- The live screen's extraction view options scroll when they are taller than the window. The new row no longer fits at the design height.
- Dropdown boxes show on the light theme. Their fixed white tint was invisible on a white card.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `charting`: the live graph can draw an earlier shot behind the current one.
- `graph-options-menu`: the option, where it is offered and how it starts out.

## Impact

- `ShotHistoryStorage` (one background read when a shot starts), `MainController`, `ShotDataModel`, the live graph service, `SettingsGraph` and its remote projection.
- `dialing_blocks.cpp`: its picking rule moves to `history/shotmerit.h`. What Genius Grind suggests does not change.
- `ShotGraphView`, `FastLineTraceLayer`, `ExtractionViewSelector` and the Machine settings tab, in the app and the web client.
- No database, saved-shot or shot-stopping change.
