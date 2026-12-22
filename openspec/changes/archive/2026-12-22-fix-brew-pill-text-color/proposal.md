## Why

With glass chrome off, the Grind, Ratio and Temp quick-select pills draw their value in the theme's Primary colour on a Surface fill. The default light theme's Primary is a pale tile fill (`#d1daee`), so the value is nearly invisible on white (1.4:1). A custom theme with similar Surface and Primary colours has the same problem ([#2289](https://github.com/Kulitorum/Decenza/issues/2289)).

## What Changes

- The pill value uses the theme's Text colour with glass off, as it already does with glass on. Accent bar zones keep the Primary value, because their pill is filled with the zone's text colour.
- The spec's "transparent over a background image" wording is corrected to the glass fill the pills have shipped with since #1554, and the Temp pill is named beside Grind and Ratio.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `layout-brew-widgets`: the pills' fill and value colours.

## Impact

`Theme.qml` gains `zoneChipTextColor()`, used by `GrindField.qml`, `RatioQuickSelectItem.qml` and `TempQuickSelectItem.qml`. In the default dark theme the value changes from blue to white. No new setting.
