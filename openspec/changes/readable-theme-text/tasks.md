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

## 3. Validation

- [x] 3.1 Build passes, including the QML diagnostics gate, and the full test suite passes.
- [x] 3.2 In the running app with glass off, check the home page and Settings in the default light and dark themes.
- [ ] 3.3 Check a STOP button in the running app. It uses the same rule and fill as "Scale not found", which was checked.

## Workflow follow-up

- Archive with `openspec archive readable-theme-text --yes` as the PR's final commit.
