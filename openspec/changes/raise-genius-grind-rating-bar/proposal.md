## Why

Genius Grind treats any shot rated 50 or above as one to reproduce: the highest-rated one wins over every later shot of the bag. A rating is shown as enjoyment out of 100, and users who rate mostly rate 70+, so a 50-69 is a shot they did not love. Replaying the shot history (`tools/grind_replay`) showed the cost: on Jeff's tablet every suggestion on a bag for two weeks was 6, from one shot rated 59, while he was pulling 16-16.5; Mark's D-Flow advice stayed on a 57 and a 64 while he pulled 15.5-18.5.

Measured on the shots actually pulled at each suggested grind, same bag and profile, wherever the 75 rule changes a suggestion:
- **Grind kept on the next shot** (every profile): tablet D-Flow 12% -> 69%; Mark D-Flow 32% -> 63%, Mark's other profiles 59% -> 93%. Partly self-fulfilling, since the fallback is the latest good shot.
- **Flow vs the profile's goal** (`shot_eval --db`, D-Flow only, independent of what the user did next): tablet 0.44 -> 0.25 ml/s with grind badges 31% -> 20%; Mark 0.15 -> 0.09 ml/s, badges 37% -> 0%.
- A bar of 70 measures the same; 75 is chosen as "a shot worth reproducing".

## What Changes

- A shot to reproduce is one rated **75 or above** (was 50). Only those outrank later shots, badges, the target weight and the 15 g floor.
- A shot rated under 50 stays a bad shot.
- **A shot rated 50-74 is treated like an unrated shot**: it counts as the bag's latest good shot only when it passes the dialed-in gate (on target weight, or a TDS reading, and no badge), and it no longer starts a suggestion on its rating alone. This narrows today's behaviour, deliberately: such a shot that missed its weight or carries a badge no longer counts, and the conversion key no longer mines it on its rating alone.
- The prototype-coverage rule follows: a prototype number resting only on a shot rated 50-74 is no longer reproduced.

## Capabilities

### New Capabilities

### Modified Capabilities
- `grinder-ugs-calibration`: the rating that outranks the metrics moves from 50 to 75; 50-74 becomes neutral.
- `dialing-context-payload`: the `grinderCalibration` block's dialed-in filter and own-setting sources state the same 75 bar.

## Impact

- `src/ai/dialing_blocks.cpp`: the one rating constant becomes two (reproduce 75, bad 50).
- `tests/tst_dialing_blocks.cpp`: fixtures that rely on a 60 or 70 rating outranking.
- `qml/components/GeniusGrindDialog.qml`: the `noStart` reason names both ways a shot counts (rated 75+, or on target weight), under a new key `geniusGrind.reason.noStartBar75`.
- Same rule for every surface that reads `selectStartingShots`: the Genius Grind widget, the recipe wizard and the AI advisor's calibration block.
