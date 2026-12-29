# Android memory and stop latency

## Historical evidence

In [issue #292](https://github.com/Kulitorum/Decenza/issues/292), a Samsung
Galaxy Tab A7 Lite on build 3143 recorded these stop-at-weight timings.

| Session | Dispatch | BLE acknowledgement | Total |
|---|---:|---:|---:|
| Early | 1 ms | 3 ms | 4 ms |
| After about eight hours | 6,825 ms | 11,480 ms | 18,305 ms |

The delay grew both before and after queueing the write. The build’s zero RSS
reading was unreliable. These measurements alone cannot establish a GC pause.
A separate Bookoo session still showed 4 ms worker propagation after 24 hours.

Two findings from profiling are useful for comparison.

- QObject counts grew from 1,301 to 8,531 over 21 hours. Growth across many
  classes pointed to retained pages. Check [navigation](CLAUDE_MD/QML_NAVIGATION.md)
  before changing which pages survive an operation.
- Static layout text subscribed to live measurements. Tracking only the inputs
  each template used reduced `resolvedText` calls from 21,149 to 10,763 across
  five shots. The JavaScript heap stayed flat.

See the [original investigation](https://github.com/Kulitorum/Decenza/blob/a5cc6f77c5afc4ca812a750a405c6226dc50a600/docs/ANDROID_MEMORY_GC_PRESSURE.md)
for the full measurements and the [Qt patch record](qt-patches/README.md)
for retired diagnostics.

## Investigating a recurrence

1. Compare [stop timings](../src/ble/de1device.cpp) in early and late shots
   from the same session. BLE acknowledgement time includes [queue contention](CLAUDE_MD/BLE_PROTOCOL.md#shared-gatt-queue).
2. Compare [memory snapshots](../src/core/memorymonitor.cpp) at equivalent
   points in the workflow. Look for retained objects after returning to the
   same page. Check Java heap growth on Android.
3. [Verify the live simulator](simulation.md#enabling-simulation) before any
   simulated shot. On macOS compare Instruments allocation generations across
   equal batches. Use QML Profiler for repeated bindings and [Sanitizers](CLAUDE_MD/TESTING.md#sanitizers)
   for platform-specific leak coverage.
