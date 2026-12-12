## Context

A separate recipe callback and shot-start permission can disagree with the visible pitcher.

## Goals / Non-Goals

Use the live pitcher for every target write. Preserve steam operations and temporary shutdowns.

## Decisions

Apply the saved pitcher through the existing preset path. In recipe mode use the built-in off entry when no usable pitcher resolves. Store an optional `waitForShot` boolean in the steam JSON. The heater policy tracks which delayed recipe is active. The first espresso start releases its delay without granting a steam operation. Rearm after sleep, disconnect or switching to another delayed recipe. Preserve the release through same-recipe edits and steam sessions. Profile uploads and wake already use the same policy.

## Risks / Trade-offs

With recipe control on, leaving a real pitcher selected keeps the boiler warm even without an active recipe. Explain Heater off in the settings and manual.
