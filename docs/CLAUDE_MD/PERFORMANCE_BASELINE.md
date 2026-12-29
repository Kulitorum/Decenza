# Chart performance measurements

The original migration left a blank results template. **No measured Qt Charts
baseline is recorded here.** Report absolute results separately from any claim of
parity. Use the [chart requirements](../../openspec/specs/charting/spec.md#requirement-performance-parity)
for the device, workload and thresholds.

Compare Release builds under the same power, thermal, refresh rate and dataset
conditions. Record the device, OS, commit, Qt build and measurement method.
Follow [live testing permissions](../../CLAUDE.md#safety-and-authorization).
Keep desktop simulator results separate from tablet measurements.

| Measurement | Procedure |
|---|---|
| Live graph | Capture presented frame intervals for a 30-second window starting at 6 bar. Record profile, scale cadence, median, p99, dropped frames and visible stalls. |
| History | From a cold start, scroll at about one page per second to the end and back three times. Report FPS and blank rows. |
| First paint | Time navigation to visible axes and traces. Discard the warm-up and average four repeats. Component creation alone does not measure paint. |
| Memory | After cycling through 50 history rows, record Android total PSS, native heap, Java heap and graphics memory. |

For a backend comparison, record installed support and runtime selection for
the measured graph. Otherwise mark it **backend unconfirmed**.
[FastLineRenderer](../../src/rendering/fastlinerenderer.cpp) draws live geometry
directly. A Canvas2D cup or a linked Qt module cannot establish the graph backend.
