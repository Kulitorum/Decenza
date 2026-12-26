## Why

Issue #2485 asks for a profile's steps in words. Reading a profile, or what a shot did with it, meant
opening the profile editor, and the only sign of what ended a step was a letter such as `[P]` on the
next step's label.

## What Changes

- Profile Info lists the profile's steps in words, one line each.
- Shot Review lists the shot's steps the same way, with its own averages and what ended each one.
- Brew Settings has an info button that opens Profile Info with the temperature and stop weight set
  there.
- A **Step Endings** graph option writes what ended each step beside its name (`> 3 bar`, `after 5 s`,
  `36 g`) on every graph that names steps. It starts out matching Advanced Curves.
- In a light theme every graph's plot is the card's own color, not a mid grey, so the endings and curves
  can be read on it.
- The graphs lose two stray lines: one left of the "bar" title, from the hidden axes, and the red Start
  line over the pressure axis, which always sat on the first step's own line.
- Shot Review no longer shows the letters. The other graphs show them while Step Endings is off.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `frame-transition-reason`: where the letter suffix is shown, and what replaces it.
- `graph-options-menu`: the Step Endings option.

## Impact

- `src/machine/frameexitreason.h`, `src/history/`, `src/models/`, the shot graphs, Profile Info, Brew
  Settings and Shot Review
- Manual: profile cards, Brew Settings, Shot Review and the graph options table
