## Why

Several text colours were paired with fills they cannot be read on. The default light theme drew blue on red for "Scale not found" and the STOP buttons (1.4:1), white on pale blue for action buttons (1.4:1), and used that pale blue as text and icon colour in about 100 places. The dark theme drew white on amber (1.9:1). Text was only corrected when glass or a background colour was active.

## What Changes

- Text and icons on a coloured fill switch to black or white when the theme's own colour is below 3:1 on it, whatever the glass setting. Error, warning, success and badge fills now use this rule.
- Primary used as text, an icon or a link goes through `Theme.primaryTextColor`: Primary where it reads on Surface, otherwise Primary Contrast.
- The default light theme's Primary Contrast becomes `#2c5fc0`, a blue it already uses.
- Quit and the large Sleep tile use Button Disabled, as compact Sleep does, instead of a fixed grey.
- The Flush and Steam bottom bars use the bar's own content colour, as Hot Water does.
- Overridden Ratio and Temp values are adjusted to read on their pill with glass off.
- Screensaver text and lights stay white in every theme.
- **Settings → Themes** names each colour by what it affects (Primary becomes "Buttons & Selection", Primary Contrast "Text on Buttons"), and the editor explains the selected one. Stored colour keys are unchanged.
- Action Button Content is removed: Sleep, Quit and the Mini GHC use Primary Contrast, as the other home tiles do. Success Button is removed: nothing used it.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `background-color-presets`: readable text on fills, and Primary as text.
- `layout-brew-widgets`: the pills' override highlight.

## Impact

`Theme.qml`, the shared button and dialog styles, and the pages that paired these colours. Two theme colours are removed; saved themes that carry them still load. A custom theme that set Action Button Content apart from Primary Contrast sees those buttons change. Renamed labels show in English until translated. Default dark keeps its blue text and white-on-blue buttons; its text on amber, green and pale badges becomes black. Custom themes change only where text was below 3:1.
