# Proposal

## Why

Decaid, Decent's own app, ships with seven web skins, each designed by someone solving the same daily problems as Decenza. One of them, OverDose, already led to the Steps card and step endings (PR [#2487](https://github.com/Kulitorum/Decenza/pull/2487)). This change records a survey of the others, so the ideas worth taking are ranked, checked against Decenza's code, and not lost.

## What Changes

- Add [survey.md](survey.md): the skins surveyed, what each does well, and what Decenza does today, with source locations for both.
- Rank 11 recommendations by what a Decenza user would notice, with the size and the catch of each.
- List the smaller ideas, and the ideas not recommended with the reason, so neither is researched again.
- Track a decision on each recommendation in [tasks.md](tasks.md). A chosen one is built in its own change.

No application code changes here, and nothing in this change approves building a recommendation.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

None. This is research; `skip_specs: true` prevents new requirements. Several recommendations would change existing specs, and survey.md names them, but those deltas belong to the change that builds each one.

## Impact

Files under `openspec/changes/survey-decaid-skins/` only. No code, dependency, setting or user-visible change.
