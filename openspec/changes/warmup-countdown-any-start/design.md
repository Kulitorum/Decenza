## Context

`WarmupTimer` counts down from the median of this machine's warm-ups that started within 10 °C. That stays, and is used whenever there is one.

## Decisions

**Save a reading every 10 °C.** Each warm-up keeps the time at which the group started to warm, every 10 °C after that, and at Ready. A warmer start reads its time left from the latest colder warm-up's readings, in a straight line between two of them. The latest rather than the coldest, so one odd warm-up is soon replaced. If samples were missing until after that temperature, no time is shown.

**Add the flat start.** After any wake the group stays flat before it warms: 14 to 16 s in all three recordings in Decaid's repository (a DE1 Pro cold and half-warm, and a Bengle). A cold start's readings leave that out for a warmer one, so its own time to the first 1 °C is added. For the DE1 Pro waking at 78.8 °C the readings alone give 10 s, and 26 s with the flat start; it took 22 s, taking 82 °C (its target less 10 °C) as Ready.

**Not a scaling formula.** Scaling the total time by the heating left also came within 5 s on two machines, but rests on a fixed temperature that suits a DE1 and was never checked on a Bengle. Readings come from the machine itself.

## Risks / Trade-offs

- Only the DE1 Pro recordings test this; the maintainer's DE1 has no readings yet. The estimate is used only until a warm-up near that temperature has been recorded.
