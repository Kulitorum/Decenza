# Proposal

## Why

`src/` and `qml/` have grown to 380,000 lines, and neither a person nor an assistant can hold a subsystem in mind while changing it. A read-only survey on 2026-12-10 measured where the removable weight is, and it is not where a deduplication pass would look: copy-paste is under 3% of the code, while comments that fail the project's own comment rule are an estimated 15,000 lines.

## What Changes

No user-visible behaviour changes. The work removes lines, in this order:

- **Survey and ledger.** Each subsystem is read through five lenses (dead code, oversized comments, duplication, improbable edge cases, library replacement). Every candidate goes into a ledger with its location, lines removable, risk and evidence before anything is edited.
- **Comments trimmed to the CLAUDE.md comment rule.** Drafting history, repeated explanations and restated code are cut. Sources and measurements stay.
- **Dead code removed.** Unreferenced functions, QML files, settings and translation keys.
- **Measured clone clusters collapsed.** Seven layout items, the two simple profile editor pages, the five AI providers, the calibration and transfer services, the two Android USB helpers.
- **Defensive mechanisms held to an evidence test.** A mechanism that cites a field log, an issue or a reproduction stays. A provably unreachable branch is removed. One that is merely improbable is listed for approval by name and removed only on a yes.
- **One library spike.** A written finding on whether `QHttpServer` can replace the hand-rolled HTTP parsing in the `shotserver` family. No code under this change.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

None. The change sets `skip_specs: true`. An approved edge-case removal that would alter an existing requirement is not done here: it gets its own change with a delta.

## Impact

- `src/` and `qml/`: comment trims one subsystem per pull request, dead code in one.
- `tests/` only where a test covers code that is removed.
- No new dependency. Adopting `QHttpServer`, if the spike supports it, is a separate change.
