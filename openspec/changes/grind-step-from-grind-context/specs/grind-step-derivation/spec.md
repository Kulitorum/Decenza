## MODIFIED Requirements

### Requirement: The grind step SHALL be derived from the live database, not a cache
The grind picker's `grindContext` request SHALL derive its `grindStep` and `rpmStep` from the shot history on each request. It SHALL NOT read, populate or depend on the async distinct-value cache, or on `distinctCacheReady()`. The derivation runs on a background thread for each request.

#### Scenario: A cache invalidation does not change the answer

- **GIVEN** a grinder whose history supports a step of `0.25`
- **WHEN** the distinct-value cache is invalidated
- **THEN** the next request SHALL still return `0.25`, with no intervening signal and no re-request

#### Scenario: The value is correct on the first read after startup

- **GIVEN** a freshly initialized storage
- **WHEN** the step is requested immediately, with no waiting for other background work
- **THEN** it SHALL return the derived step, not a value meaning "not loaded yet"

### Requirement: The widget and the AI payload SHALL agree by construction

The step shown in the grind picker and the `stepSize` reported in `dialing_get_context` SHALL come
from the same function over the same rows, so they cannot diverge.

#### Scenario: Both paths report the same step

- **GIVEN** a grinder whose history supports a step of `0.25`
- **WHEN** the picker reads the grind context's `grindStep` and the payload reads
  `queryGrinderContext().stepSize`
- **THEN** both SHALL be `0.25`

## REMOVED Requirements

### Requirement: A history too thin to derive SHALL report zero
**Reason**: Only the removed `grindStepForGrinder()` and `grindRpmStepForGrinder()` reported `0`; the grind picker falls back instead.
**Migration**: See "A history too thin to derive SHALL fall back".

## ADDED Requirements

### Requirement: A history too thin to derive SHALL fall back

A grinder with fewer than two distinct numeric settings defines no step. The picker's `grindStep`
SHALL then come from the pooled history of every grinder, and SHALL be `1.0` when that is thin too.
Its `rpmStep` SHALL be `50` when the grinder's RPM history is thin.

#### Scenario: One distinct setting falls back to the pooled history

- **GIVEN** a grinder with exactly one distinct numeric setting, and other history stepping by `0.1`
- **WHEN** the step is requested for that grinder
- **THEN** it SHALL be `0.1`

#### Scenario: A grinder with no RPM history steps by 50

- **GIVEN** a grinder with no recorded RPMs
- **WHEN** the RPM step is requested
- **THEN** it SHALL be `50`
