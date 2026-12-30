## Why

A scanner can read every digit in a vertical roast stamp and still omit the date when both month and day are at most twelve.

## What Changes

- Inspect vertical stamps. Prefer explicit date formats, then roasting location and language, then the device's regional day/month order.
- Keep the suggested date editable. The regional fallback can misread an imported bag with no local clues.

## Capabilities

### Modified Capabilities

- `change-beans-dialog` allows the scanner to resolve day/month order for explicit roast dates.

## Impact

The shared coffee photo prompt sends the day/month order alone. It needs no location permission or additional model request.
