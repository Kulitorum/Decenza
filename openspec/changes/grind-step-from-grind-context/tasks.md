## 1. Spec and code

- [x] 1.1 Update `grind-step-derivation` to name the grind context and state the thin-history fallback; verified by `openspec validate grind-step-from-grind-context --strict` passing.
- [x] 1.2 Remove `grindStepForGrinder()` and `grindRpmStepForGrinder()` and move their tests to `requestGrindContextForRequest`; verified by the full suite passing and by `grindStepFallsBackToPooledHistory` and `grindRpmStepDerivesFromHistory` failing when the fallbacks are broken.

## Workflow follow-up

- Archive with `openspec archive grind-step-from-grind-context --yes` as the PR's final commit.
