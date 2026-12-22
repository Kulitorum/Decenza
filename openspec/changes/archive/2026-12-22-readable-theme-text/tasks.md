## 1. Shared rules

- [x] 1.1 Apply `Theme.contentColorOn()` with glass off, and add `textOnFill()`, `primaryTextColor` and `zoneChipHighlightColor()`.
- [x] 1.2 Give the shared button and dialog styles matching destructive and Primary-as-text colours.
- [x] 1.3 Correct the default light palette, with a test that both default palettes' content colours read on Primary.

## 2. Uses

- [x] 2.1 Text on error, warning, success, accent and badge fills.
- [x] 2.2 Primary used as text, icons and links.
- [x] 2.3 Sleep and Quit tiles, Flush and Steam bottom bars, Mini GHC and screensavers.
- [x] 2.4 Misses found in the running app: stepper values, untinted white icons, selected-option captions and radio marks, selected "Heater off" pills, the web client's reconnect text, and the black full-screen and Discuss icons.
- [x] 2.5 Name theme colours by what they affect, explain the selected one, and remove Action Button Content and Success Button.
- [x] 2.6 Audit findings: Purge button, profile editor toggles, selected Auto-Wake day, recipe choice icon, text on Primary through `primaryContentColor`, and the custom widget preview.
- [x] 2.7 Built-in icons on custom widgets, their editor, the icon picker and the layout chips, through `ThemedIcon`, and the web client's Reconnect button.

## 3. Validation

- [x] 3.1 Build passes, including the QML diagnostics gate, and the full test suite passes.
- [x] 3.2 In the running app with glass off, check the home page and Settings in the default light and dark themes.
- [x] 3.3 Check a STOP button, and Purge after it, in the running app in the default light and dark themes.

## Workflow follow-up

- Archive with `openspec archive readable-theme-text --yes` as the PR's final commit.
