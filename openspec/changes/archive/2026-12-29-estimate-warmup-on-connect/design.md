## Context

The first state on a connection can match the last state before disconnect. A Sleep value before the first report can also be a default value.

## Goals / Non-Goals

Show remaining time without learning from partial measurements. Keep the complete-wake median, half-warm startup delay and refill behavior unchanged.

## Decisions

- Use the first actual state report per connection. Limit estimation to idle group heating, excluding steam and later reheating during the session.
- On the first valid sample, interpolate the latest covering curve from the ten saved runs. Subtract the crossing time from the duration. The initial warm-up delay belongs only to a fresh wake.
- Count down using sample timestamps. Only a warm-up started by a reported wake can collect and save readings.

## Risks / Trade-offs

An estimate can expire before Ready. Show Heating alone then, or if no saved segment spans the temperature. No extrapolation.
