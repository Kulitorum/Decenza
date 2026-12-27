## Context

`MachineState` times each warm-up from leaving Sleep to the first Ready, and `SettingsAutoWake` stores the last ten durations. Only their median leaves the app, through `/api/power/status`. A median over every warm-up cannot start a countdown: a machine woken half-warm takes a fraction of a cold start.

## Decisions

**One class owns it.** `WarmupTimer` is given phase changes and temperature readings, and holds the timing, the history and the countdown. Auto-wake never used the durations, and `MachineState` only needs to expose the time left.

**Measure, don't estimate.** The heating rate says little early on. In Decaid's recording of a DE1 Pro the rate-based estimate was about 640 s when 94 s were actually left. Models and mains voltages also heat differently. This machine's own past warm-ups carry all of that, and they repeat: in the maintainer's tablet log nine starts after a night asleep took 120 to 129 s, and two after 37 and 50 minutes asleep took 89 s each. The cost is no countdown the first time, which the maintainer chose.

**Match on starting temperature, within 10 °C.** In the same recording the group rose 5 °C about every 13 s between 45 °C and 90 °C, so a start 10 °C off moves the answer by under half a minute, and usually less because the median spans both sides. A cold start (about 20 °C) and a half-warm one stay apart.

**Work from the readings.** Each one carries its time and temperature, so the first after waking gives the start and the latest gives the elapsed time, with no clock or timer to manage. They arrive about twice a second while heating, enough for a clock that shows seconds. `DE1Device::temperature()` at the moment of waking would not do: opening the app can wake a DE1 within half a second, before any reading has arrived (seen in the maintainer's tablet log).

**Start the history again.** The stored durations have no starting temperature and can't start a countdown. Reading both forms would only keep the power status average for the one warm-up it takes to refill.

**No new translated text.** The time follows the existing "Heating" word, so every language gets it at once.

## Risks / Trade-offs

- A changed brew temperature or a longer steam heat-up shifts the time. The median follows within a few warm-ups, and running out early falls back to "Heating".
- The simulator wakes straight to Ready, so the countdown can't be seen there. Unit tests cover the values; the first look on a real machine rides the next beta.
