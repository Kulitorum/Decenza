# dialing

## context

| Block | What it holds |
|---|---|
| `dialInSessions` | Dial-in history grouped into sessions — runs of shots on the same profile within ~60 minutes of each other, each shot carrying a `changeFromPrev` diff against the one before it |
| `profileKnowledge` | The curated knowledge-base entry for the current shot's profile (~1 KB) |
| bean / grinder metadata | What the shot was pulled with |
| `grinderContext` | The settings range observed in the user's OWN shot history, the typical dial `stepSize` (noise-filtered, so one mistyped setting cannot skew it) |
| `tastingFeedback` | Whether the shot has enjoyment, notes or refractometer data. When any is missing the block carries a recommendation to ASK THE USER before suggesting changes |
| `bestRecentShot` | The highest-rated past shot on the same profile within the last 90 days, with a `changeFromBest` diff, so advice can reference what success looked like rather than only what changed since the last pull. Omitted when no rated shot exists in that window |
| `sawPrediction` | Predicted post-cut drip in grams from the stop-at-weight learner. The app already stops this much early, so a target weight is the yield wanted. Espresso only; `sourceTier` says which model is active so confidence can be weighted. Omitted with no scale configured or no usable flow data |

`changeFromPrev` and `changeFromBest` share the shape the `shot` tool's `compare` returns per comparison: `inputs` (what the user dialled — profile, brew temperature, dose, target yield, grind, RPM; bean and equipment changes are in each shot's own fields, and `compare` lists them here too) and `outcomes` (what the shot did — duration, yield, ratio, first drop, peak pressure, mean flow, rating), each field as `{from, to, delta}`. A `from` or `to` of null means that shot did not record the value. Inputs within measurement noise (dose ±0.3 g, target ±0.5 g, grind ±0.25 step, RPM ±25) are not listed.

The 90-day window on `bestRecentShot` keeps the anchor inside the user's current setup era.

### includeFullKnowledge

Default returns only the current profile's KB entry. `includeFullKnowledge: true` adds the
dial-in system prompt, the reference tables and the cross-profile catalog — about 18 KB in
total. Useful once at session start, redundant on later turns.

### Grinder settings are user notation

Settings appear exactly as the user entered them: numbers, letters, click counts, or
grinder-specific notation such as Eureka multi-turn (`1+4` = one rotation plus position 4).
Do not normalise them.

## grinder_calibration

Grind guidance for a profile OTHER than the shot's, for the user's grinder and burrs. Espresso only.
Call it only when the user asks about switching profiles or wants a grind for another profile.

### The model

`grind(profile, coffeeBatch) ≈ batchBaseline + UGS·conversionKey`, derived from paired
within-roast-batch history. It is anchored on the CURRENT roast batch — re-fetch when the coffee
changes.

### Reading the response

- `confidence` — `"approximate"` means a conversion key is published and the current coffee has a starting shot; `"directional"`
  means there is not enough same-batch data and only relative guidance is possible.
- `usageConstraint` — a directive to follow verbatim.
- `currentProfileUgsPlaced` — `false` means the current profile is not on the UGS chart, so
  finer/coarser cannot be ordered against it.
- When approximate, also `conversionKey`, `calibratedUgsRange`, `coffeeAnchor` (the shot of
  the current coffee the numbers are anchored on: its highest-rated, else its latest good shot), and `basis` — where the key
  came from: `"history"`, `"anchors"` (the user's own fine/coarse calibration shots) or `"both"`.
- `markedAnchors` — present only when the user marked calibration anchors. `status` is `"valid"`
  or why the pair does not count (e.g. `"differentCoffee"`, `"tooClose"`). `agreesWithHistory:
  false` is worth telling the user.

Each `profiles[]` entry carries `profileName`, `ugs`, `source`, and conditionally `rgs` /
`direction`:

| `source` | Meaning | Carries |
|---|---|---|
| `rated` | The user's highest-rated shot of this coffee on this profile | `rgs`, and `rpm` when recorded |
| `history` | The user's latest good shot of this coffee on this profile | `rgs`, and `rpm` when recorded |
| `sameUgs` | A rated shot of this coffee on another profile at the same UGS | `rgs`, and `rpm` when recorded |
| `derived` | Interpolated inside the calibrated range and cap | `rgs` |
| `directional` | Outside the cap, or no numeric calibration at all | no `rgs`; `direction` `"finer"`/`"coarser"` relative to the current profile |

**Never quote or compute a number for a `directional` profile.** Give finer/coarser and tell the
user to pull a reference shot. When a directional entry carries no `direction` either, the two
profiles cannot be ordered at all.

## The next shot

`get_next_shot`, `set_next_shot` and `clear_next_shot` are the Brew Settings dialog, its OK and its Clear.
They change the next shot without starting it and without editing the profile.

- `yieldG` stops at a weight; `yieldRatio` is a multiple of the dose (2.5 = 1:2.5). Send one. `0` goes back to
  the profile's own.
- `clear_next_shot` puts the yield back to the active recipe's, else the bean's, else the profile's, and the
  temperature to the recipe's, else the profile's. The dose and grind stay as set. `savedValues` shows those before you clear.
- A value outside its range is refused.

A profile switch clears the temperature and a gram target. A ratio carries to another profile of the same
kind (espresso, filter or tea). When a switch leaves no yield, the recipe's, else the bean's, applies.
A cleaning, descale or calibrate profile neither uses nor clears any of these.

To save a value instead, use `recipe` or `bag` with `action=update`; the profile's own target and
temperature are the `profile` tool's `edit`.

Dose from the scale: `scale` `action=tare` with the empty cup, add beans, `action=weight`, then send the
reading as `doseG`.
