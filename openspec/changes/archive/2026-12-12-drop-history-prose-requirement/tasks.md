## 1. Spec

- [x] 1.1 Remove the history-prose requirement and scenario from `dialing-context-payload`; verified by `openspec validate drop-history-prose-requirement --strict` passing and by `git grep buildRecentShotContext buildHistoryContext -- openspec/specs` returning nothing after archive.

## Workflow follow-up

- Archive with `openspec archive drop-history-prose-requirement --yes` as the PR's final commit.
