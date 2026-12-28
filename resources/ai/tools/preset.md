# preset

`kind` picks the list: `steam_pitcher`, `water_vessel` or `flush`.

| Kind | Fields and limits |
|---|---|
| `steam_pitcher` | `durationSec`, `flowMlPerSec` 0.4-2.5 in steps of 0.05, `temperatureC`, `secPerGramMilk` 0-2, `pitcherWeightG` 0-1000 |
| `water_vessel` | `volumeMl` 10-500 (10-255 by volume), `mode` `weight` or `volume`, `flowMlPerSec` 0.5-10, `temperatureC` |
| `flush` | `durationSec` 1-45, `flowMlPerSec` 2-10 |

A refusal names the limits. A new vessel starts at 200 mL by weight and 4 mL/s, a new flush at 5 s and
6 mL/s, and a new pitcher at 30 s and 1.5 mL/s with the steam temperature in use and the selected
pitcher's `secPerGramMilk`.

Recipes refer to pitchers and vessels BY NAME, so each needs a name no other has.

## Milk weighing

`secPerGramMilk` is seconds of steam per gram of milk, kept per pitcher; 0 means the pitcher steams for
`durationSec`. `pitcherWeightG` is the empty pitcher, taken off the scale reading to get the milk.

## Heater off

The last steam pitcher is the built-in "Heater off". Select it to turn the steam heater off; it cannot be
edited, moved or deleted.
