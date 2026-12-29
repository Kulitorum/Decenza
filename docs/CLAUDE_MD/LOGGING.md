# Logging

A submitted log may be the only evidence of a device problem. A reader should
be able to find the entire operation by subsystem and understand each outcome.

## Adding a log line

1. Choose the owner by the question being diagnosed. Weight readings belong to
   Scale, the stop decision to SAW, and adapter recovery to Bluetooth.
   [logtags.h](../../src/core/logtags.h) owns marker names and descriptions.
2. Use the subsystem helper or [diagnosticlogging.h](../../src/core/diagnosticlogging.h).
   Use a literal source tag naming the emitting class or file. Alias the helper
   for repeated calls. Reuse `DECENZA_BLE_MSG_*` for common device events.
3. Use INFO for user-visible transitions and outcomes, WARN for actual failures
   and DEBUG for internal steps and measurements. Include the responsible device,
   operation, result and reason. Distinguish a request from a confirmed hardware change.
4. Improve an existing result before adding another line. Keep useful state
   changes, silence routine repeats and avoid per-sample output.

```cpp
DIAG_WARN(STORAGE, "ShotHistoryStorage") << "shotId=" << shotId << "result=missingRow";
```

```qml
WebDebugLogger.warn("Recipes", "RecipesItem", "Start blocked: machine not ready")
```

Use [LogCollapse](../../src/core/logcollapse.h) with `kChangesOnly` for routine
repeats. Keep a finite window when repeats are evidence of a stall. Flush at
the end of each episode so counts cannot carry into the next one. The tally
belongs to the previous message. Use `suffix()` for exact repeats or
`suffixSimilar()` for buckets. Exclude incidental values from comparisons.

## Adding a subsystem

Add the marker and its user-readable catalog row in `logtags.h`. Existing names
are public filter keys. Base specialized helpers on the shared macros.
[scripts/check_log_markers.py](../../scripts/check_log_markers.py) checks runtime
emitters and derives owners from that registry. A necessary exception for a
formatter, terminal sink, bootstrap or crash-safe path needs
`// log-marker-exempt: <specific reason>` on the emitting line.

## AI operation outcomes

Keep a single opaque operation ID across stages and retries. Record provider and
model at dispatch, stage, elapsed time and bounded IDs. Distinguish failures before
provider invocation from network and parsing failures. Emit one terminal outcome
after interpreting the response. Treat valid empty results, rejection, cancellation
and supersession separately. Ignore late completions.

Use [logfields.h](../../src/core/logfields.h) for bounded identifiers and URL
identity. Omit credentials, query strings, fragments, prompts, response bodies,
draft text and untrusted remote error prose from the main log.

## Capture and display

[WebDebugLogger](../../src/network/webdebuglogger.h) captures Qt output and persists
`debug.log`. Keep timestamp, severity, owner and available warning context on each
physical line. Retain portable paths. A fallback Runtime tag indicates unattributed
output. Avoid logging recursively from handlers, sinks or line delivery.

Only a real session start creates a banner. Trimming can leave an oldest session
with unknown start time. Inventing a timestamp misattributes earlier events.
Keep append, trim, clear and export snapshots ordered. See
[logger tests](../../tests/tst_webdebuglogger.cpp).

Use [SubsystemLogView](../../qml/components/SubsystemLogView.qml) with a marker
list. It requests a snapshot from `SystemLogService` and follows live lines.
Preserve request IDs, sequence boundaries, clear behavior and reconnect backfill
so delayed replies cannot duplicate or resurrect entries.

## Investigating a report

In [MCP app](../../src/mcp/mcptools_app.cpp), use `log_sessions` and `log_census`
to locate the run and owners. Start with an unfiltered window. For the latest run
use `app action=log session=-1 filter="[Scale]" minLevel="INFO"`.
Leave regex off for a literal marker. Omitting `session` spans the retained log.

Check for missing outcomes, duplicate events, warnings on success, raw or sensitive
data and excessive startup volume. Compare the same workflow and connected devices.
A silent log can also indicate a broken capture path.
