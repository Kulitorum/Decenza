## Why

`dialing-context-payload` still requires a prose history renderer that no longer exists. History reaches the AI only as the structured `dialInSessions` block now, and the two functions the spec names, `AIManager::buildRecentShotContext` and `ShotSummarizer::buildHistoryContext`, are gone; the second was removed as test-only code in #2396.

## What Changes

- Remove the requirement "History renders one profile header". No surface renders several shots as prose any more.
- Replace "Profile metadata SHALL appear in exactly one structured block [PR 2 scope]" with the same requirement minus its "History rendering hoists profile constants to one section header" scenario, which describes the same history prose. OpenSpec drops a scenario only by replacing its requirement, so this is a remove and an add; the name loses its stale planning tag.

No code changes and no behaviour change.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `dialing-context-payload`: drops the requirement and scenario for multi-shot history prose.

## Impact

Spec text only. The test-only `ShotSummarizer::RenderMode::HistoryBlock` path that rendered that prose is left for shrink-codebase task 3.5.
