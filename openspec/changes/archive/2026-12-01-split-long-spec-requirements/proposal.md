# Proposal

## Why

`openspec validate --specs --strict` fails on `main` for two specs. Each failure is a requirement whose text runs past 500 characters because it states two behaviours, which strict mode treats as an error.

## What Changes

Three requirements are split into two each. Every SHALL statement keeps its wording; each half takes the scenarios that test it. No behaviour changes.

- `build-config` "Debug Builds Are Instrumented By Default": the UBSan mode moves to its own requirement.
- `grinder-ugs-calibration` "A valid anchor pair SHALL count as one within-batch pair": when the key publishes moves to its own requirement.
- `grinder-ugs-calibration` "The recipe wizard SHALL suggest a calibrated starting grind": what "Use" does moves to its own requirement.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `build-config`: one requirement split in two.
- `grinder-ugs-calibration`: two requirements each split in two.

## Impact

Specs only. No code, tests or manual changes.
