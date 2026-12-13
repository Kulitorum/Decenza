## Why

`grind-step-derivation` names `ShotHistoryStorage::grindStepForGrinder()` and `grindRpmStepForGrinder()`, and requires a history too thin to derive to report `0`. Nothing shipped has called either getter since the grind picker moved to its `grindContext` request, which derives the step on a background thread and falls back instead of reporting `0`. Shrink-codebase task 3.5 removes both getters, so the spec has to describe the path the picker uses.

## What Changes

- The live-database and agreement requirements name the grind context's `grindStep` and `rpmStep` instead of the removed getters, and the derivation runs on a background thread per request rather than inline.
- Replace "A history too thin to derive SHALL report zero" with the fallback the picker has shipped: the pooled history of every grinder, then `1.0`; the RPM step falls back to `50`. OpenSpec changes a requirement's name only by removing and adding it.

No behaviour change: the requirements now describe what the picker already does.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `grind-step-derivation`: names the grind context instead of the removed getters, and states the thin-history fallback.

## Impact

Spec text, plus the getters' removal and the tests moved to the grind context request in the same pull request.
