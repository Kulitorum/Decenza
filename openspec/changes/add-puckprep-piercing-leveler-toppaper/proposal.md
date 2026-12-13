# Proposal

## Why

Issue #2420 asks to record the S-Works Porcupress in equipment. Puck prep has no flag for piercing the bed, and none for a leveler or a paper filter on top of the puck, so shots using them cannot say so.

## What Changes

- Three puck-prep flags: `piercing` (labelled "Puck piercing (Porcupress, Hog)", so any needle-piercing tool fits), `leveler` and `topPaperFilter`.
- A leveler counts as light distribution; piercing and the top filter do not move the rollup.
- The MCP equipment tool accepts the three flags.
- The spec's "Shaker without WDT" scenario said `light`; the code has always said `thorough`, as the requirement text itself does. The delta corrects the scenario.

## Capabilities

### New Capabilities

### Modified Capabilities
- `equipment-package-model`: the flag list and the distribution rule.
- `mcp-server`: the flag names MCP exposes.

## Impact

`src/core/puckprep.h` (the one flag table), the MCP equipment schema and its tool doc, `McpSurfaceVersion`. No migration: flags are stored as a canonical string.
