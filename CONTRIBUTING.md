# Contributing to Decenza

Open pull requests against `main`. If you are unsure whether a change fits, open a draft early and ask.

## Scope

Keep PRs cohesive and reasonably sized. Group related changes and small incidental fixes together. Name them in the description. Separate substantial independent changes into their own PRs. Land prerequisites separately and write `Depends on #N` in the dependent PR. Avoid stacking work on an unmerged branch.

## Validation

Run targeted automated tests and use the simulator during development. Build and run the full suite before opening a PR and after substantive changes that could affect previously validated behavior. Avoid repeating successful runs for documentation, comments or other nonfunctional changes. Include a regression test for a fix or explain the gap. See [Testing](docs/CLAUDE_MD/TESTING.md).

Use manual testing for behavior automated tests cannot adequately verify. **Prefer the Wasm web browser interface for manual testing.** Test natively for platform-specific behavior. Prepare scenarios when safe to minimize user involvement. Discuss any hardware validation genuinely needed before merge with the user. Document routine device checks for the next beta.

Report results and limitations concisely. Retain artifacts only when they have lasting value, such as regression fixtures, reproducible defects or useful benchmarks.

## User manual

Check the [manual](https://github.com/Kulitorum/Decenza/wiki/Manual) for expected behavior and terminology. Update it when users need to know or do something different. **Most bug fixes need no manual update.** Leave accurate instructions alone. Revise existing text concisely and omit what the interface already makes obvious.

The wiki has a [separate repository](https://github.com/Kulitorum/Decenza.wiki.git). When publishing, combine pending manual updates for already merged code in one commit, including unrelated updates. Leave edits for unmerged features pending.

## Review and merge

A review request alone authorizes reporting to the user privately. When asked to address PR findings, verify them, fix valid issues, reply in the relevant threads with the fix commit or reason the finding does not hold, and **mark each addressed thread resolved in GitHub**. Verify its resolved state. A comment alone is insufficient. A merge request also authorizes these actions and posting the required audit report.

If two consecutive review rounds uncover issues requiring fixes, stop and revisit the design with the user. Explain the underlying problems and alternatives and agree on whether to continue with the current approach. This applies to both audits and Codex reviews.

### Audit gate

Before merging, run one full [audit-code](.claude/skills/audit-code/SKILL.md) audit of the finished PR diff. Verify findings and fix every confirmed Critical and High. Medium and Low findings never block or trigger another round. Address worthwhile ones together or record acceptance in the report.

After a clean full audit, audit each subsequent commit's diff, complete touched files and callers. Repeat the full audit only for substantial changes, changes to behavior flagged by the full audit, or a Critical or High in the incremental review. A pure OpenSpec archive commit is exempt.

Post only the merge audit report on the PR. Name the tool, model and every commit audited.

### Codex gate

For every PR, including outside contributions, verify that all P0, P1 and P2 threads from `chatgpt-codex-connector` show as resolved. Wait for review of the latest push to finish. If no review starts within **4 minutes** of that push, proceed with the other gates. An active review must finish even if no threads have appeared yet.

See [merge-pr](.claude/skills/merge-pr/SKILL.md) for the merge procedure.
