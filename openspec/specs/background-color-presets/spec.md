# background-color-presets Specification

## Purpose

Defines the curated catalogue of built-in background colours and the independent catalogue of
patterns drawn over them, how a selection persists (`Settings.theme.backgroundPreset`), and how
the readable foreground — text, icons, borders, card/dialog/inset fills — is derived from the
chosen colour rather than taken from the theme, so a preset stays legible under any theme and in
either light or dark mode. Also covers how the semantic palette is nudged to clear a contrast
floor against the page, the mutual exclusivity of a preset and a background image, the cases in
which a later explicit background choice clears the preset, and the sectioned background chooser
that presents all of it.

## Requirements

### Requirement: Built-in background catalogue
The app SHALL ship two curated tables as its single source of truth: background COLOURS and
PATTERNS. Each colour SHALL carry a stable id, a translation key with an English fallback name
and one colour value, and colours SHALL be ordered darkest to lightest. Each pattern SHALL carry
a stable id, a name, a tileable asset, an opacity, an authored tile size, and the measured ink
coverage of its artwork.

#### Scenario: Tables are well-formed
- **WHEN** the tables are read
- **THEN** every id is unique and non-empty, every colour value parses, and every pattern names
  an asset that exists in the compiled resources with an opacity and coverage in range

#### Scenario: Ordered dark to light
- **WHEN** the colour order is inspected
- **THEN** the first colour is darker than the last, so the chooser reads as a ramp

#### Scenario: The catalogue spans the usable range
- **WHEN** the lightness of every colour is measured
- **THEN** there is at least one deep option, at least one light option, and several between
  them — the catalogue SHALL NOT collapse into a cluster at each extreme

#### Scenario: Catalogues are reachable from QML
- **WHEN** QML reads `Settings.theme.backgroundPresets` and `Settings.theme.backgroundPatterns`
- **THEN** it receives every entry of each, in table order

### Requirement: A pattern is an independent second axis
The app SHALL store the pattern separately from the colour, so that any pattern can be applied
over any colour. A pattern SHALL be drawn over whatever flat colour is showing, and SHALL NOT be
drawn over a background image or a shot chart. Where a pattern cannot apply, the chooser SHALL
disable the pattern row with its reason visible rather than accept a selection that does nothing.
The stored pattern SHALL be retained while disabled, so returning to a colour restores it.

#### Scenario: Any pattern over any colour
- **WHEN** the user selects a colour and, separately, a pattern
- **THEN** the pattern is drawn over that colour, for any combination of the two

#### Scenario: A pattern without a colour
- **WHEN** a pattern is selected and no colour preset is
- **THEN** the pattern is drawn over the theme's own background colour

#### Scenario: No pattern over an image
- **WHEN** a background image is active
- **THEN** no pattern is drawn

#### Scenario: No pattern over a shot chart
- **WHEN** a shot-chart background is active
- **THEN** no pattern is drawn, because texture over data is noise on top of information

#### Scenario: The pattern row is disabled, not inert
- **WHEN** a shot-chart background is highlighted in the chooser
- **THEN** the pattern row is visibly disabled, rather than accepting taps that have no effect

#### Scenario: The pattern survives a detour through a shot background
- **WHEN** the user has a pattern set, switches to a shot-chart background, and later returns to
  a colour
- **THEN** the previously chosen pattern is applied again

#### Scenario: Patterns are visible but do not cost legibility
- **WHEN** the luminance shift each pattern imposes is measured as its opacity weighted by its
  ink coverage
- **THEN** derived text still clears 4.5:1 against every colour shifted by the densest pattern

### Requirement: Preset selection and persistence
The app SHALL expose the selected preset as `Settings.theme.backgroundPreset`, a string holding
a catalogue id, where the empty string means no preset is selected. The value SHALL persist
across restarts, and an id that is not in the catalogue SHALL be treated as no preset.

#### Scenario: Default state
- **WHEN** the app starts with no background preset ever chosen
- **THEN** `backgroundPreset` is the empty string and every background-dependent colour resolves
  exactly as it did before presets existed

#### Scenario: Selection persists
- **WHEN** the user selects a preset and restarts the app
- **THEN** the same preset is still active

#### Scenario: Unknown id degrades gracefully
- **WHEN** the stored `backgroundPreset` names an id that is not in the catalogue
- **THEN** the app renders as though no preset were selected, rather than rendering a blank or
  undefined background

### Requirement: A preset supplies the background colour, independent of mode
An active preset SHALL supply the app's flat background colour, taking precedence over the
active theme's own background colour. The colour SHALL NOT depend on `isDarkMode`: every preset
is available under every theme, and a light/dark switch SHALL change neither the selection nor
the colour.

#### Scenario: Preset overrides the theme background colour
- **WHEN** a preset is active
- **THEN** `Theme.backgroundColor` resolves to the preset's colour, and every page drawn on it
  uses that colour

#### Scenario: A mode switch changes nothing about the preset
- **WHEN** the app switches between light and dark mode while a preset is active
- **THEN** the same preset is still selected and still renders the same colour

#### Scenario: Clearing restores the theme colour
- **WHEN** the user selects "None"
- **THEN** `Theme.backgroundColor` resolves to the active theme's background colour again

### Requirement: Foreground colours are derived from the preset
Because a preset is a known colour and may be anywhere from near-black to near-white, the app
SHALL derive the readable foreground from it rather than taking it from the palette. While a
preset is active, `textColor`, `textSecondaryColor`, `iconColor`, `borderColor`, the card and
dialog fills and the inset fill SHALL all be computed from the preset colour. All other palette
roles SHALL continue to come from the user's theme, subject to the contrast floor in the next
requirement.

#### Scenario: Text follows the background, not the theme
- **WHEN** a light preset is active under a dark theme
- **THEN** page and card text render dark, not light, and remain legible

#### Scenario: Every preset is legible
- **WHEN** the derived text and secondary text are measured against the preset colour and
  against the derived card fill, for every preset in the catalogue
- **THEN** every WCAG contrast ratio is at least 4.5:1

#### Scenario: Every card is visible
- **WHEN** the derived card fill is compared with the preset colour for every preset, at both
  card strengths the app uses
- **THEN** the perceptual lightness difference is at least 2 L*, so a card never dissolves into
  the page

#### Scenario: A custom text colour is overridden
- **WHEN** the user has set a custom text colour and then selects a preset
- **THEN** the derived colour is used instead, because no single stored colour can be readable
  across the whole catalogue

### Requirement: Palette colours that carry meaning stay readable on the page
The semantic palette (primary, accent, warning, error, success, modified and simulation) SHALL NOT be derived from the preset. Each colour SHALL instead move along its own axis by the smallest step that reaches a 4.5:1 contrast ratio against the page, and be left untouched where it already clears that floor. The reference page SHALL be the preset colour as the DENSEST pattern renders it, so changing pattern never repaints the palette.

#### Scenario: A warning is visible on a pale preset
- **WHEN** a light preset is active
- **THEN** the warning, error, success, accent and primary colours each measure at least 4.5:1
  against the page, both bare and under the densest pattern

#### Scenario: A dark preset leaves the palette alone
- **WHEN** a preset is active against which a palette colour already clears 4.5:1
- **THEN** that colour is returned unchanged, so existing dark themes do not shift

#### Scenario: The hue survives the adjustment
- **WHEN** a palette colour is adjusted for a preset
- **THEN** its hue moves by no more than 3 degrees and it stays saturated, so an amber warning
  reads as amber rather than as black

#### Scenario: Chart series are exempt from the page floor
- **WHEN** a chart series colour is evaluated
- **THEN** it is read against the chart's own surface and is not adjusted to the page contrast floor

### Requirement: A preset is a colour, not an image
A preset SHALL NOT be stored as a background image, and SHALL NOT be encoded as a sentinel value
standing for some other kind of background. While a preset is active and no image is set,
`Settings.theme.backgroundImagePath` SHALL remain empty, so the bookkeeping that clears that
setting when its backing file is deleted stays correct. Every value in `backgroundPreset` SHALL
resolve to a catalogue colour or to nothing.

#### Scenario: The image path stays empty
- **WHEN** a preset is active and no background image is set
- **THEN** `backgroundImagePath` is empty

#### Scenario: No sentinel presets
- **WHEN** a non-colour background such as a shot chart is active
- **THEN** it is not represented by a reserved id in `backgroundPreset`

### Requirement: A later explicit background choice clears the preset
Because a preset overrides the theme's own background colour, an explicit later choice of that
colour SHALL win. Applying a named theme, or changing the theme's background colour through the
theme editor, SHALL clear the active preset. A shot-chart background does not override the
theme's background colour in the same way, and SHALL NOT be cleared by a theme change.

#### Scenario: Applying a theme clears the preset
- **WHEN** a preset is active and the user applies a named light or dark theme
- **THEN** the preset is cleared and the newly applied theme's background colour is shown

#### Scenario: Editing the background colour clears the preset
- **WHEN** a preset is active and the theme's background colour is changed to a different value
  through the theme editor
- **THEN** the preset is cleared and the edited colour takes effect immediately

#### Scenario: A light/dark mode switch does not clear the preset
- **WHEN** a preset is active and the app switches between light and dark mode
- **THEN** the preset stays selected

#### Scenario: A theme change keeps a shot-chart background
- **WHEN** a shot-chart background is active and the user applies a different theme
- **THEN** the shot chart is still the background, drawn on the new theme's canvas

### Requirement: Preset rendering
The app SHALL render an active preset as its resolved flat colour plus, where the catalogue entry
specifies one, a subtle pattern drawn above that colour: the named monochrome asset tiled at the
entry's opacity and tinted with the theme's text colour. The same rendering component SHALL be
used for the live page background, the chooser's tiles, and the chooser's preview panel.

#### Scenario: Solid preset
- **WHEN** a preset whose overlay kind is `none` is active
- **THEN** the page background is that preset's resolved colour with no overlay

#### Scenario: Patterned preset
- **WHEN** a preset whose overlay kind is `tile` is active
- **THEN** the page background is that preset's resolved colour with the named asset tiled above
  it at the catalogue opacity, tinted so it reads correctly in both light and dark mode

#### Scenario: Preview matches the result
- **WHEN** the user highlights a preset in the chooser
- **THEN** the preview panel shows the same rendering the page background will use once applied

### Requirement: Sectioned background chooser
The background chooser SHALL present its options in labelled sections: "Colours & patterns"
containing the "None" tile followed by the catalogue presets, a "Shot" section containing the two
last-shot entries, and "Images" containing personal uploads and cached stock images. Highlighting
any tile SHALL update the preview only; the selection SHALL be committed only when the user
applies it, and discarded on cancel. Each tile SHALL be announced by its translated name.

#### Scenario: Presets appear first
- **WHEN** the user opens the background chooser
- **THEN** the "Colours & patterns" section is shown above the other sections, with "None"
  first among the presets

#### Scenario: The shot entries are offered together
- **WHEN** the user opens the background chooser
- **THEN** Last Shot and Last Shot (Advanced) appear together in their own labelled section

#### Scenario: Highlight previews without saving
- **WHEN** the user highlights a preset and then cancels
- **THEN** the previously active background is still in effect

#### Scenario: A highlighted shot entry previews as it will render
- **WHEN** the user highlights a shot-chart entry
- **THEN** the preview shows the page as it will look with that background, including the forced
  glass chrome

#### Scenario: Apply commits the highlighted tile
- **WHEN** the user highlights a preset and applies it
- **THEN** that preset becomes active app-wide

#### Scenario: Screen reader announces preset names
- **WHEN** a screen reader focuses a preset tile
- **THEN** it announces the preset's translated name, and whether it is currently selected

#### Scenario: Empty image library no longer empties the chooser
- **WHEN** the user has no personal uploads and no cached stock images
- **THEN** the chooser still offers the full "Colours & patterns" section, and the existing
  caching-disabled explanation applies only to the "Images" section

### Requirement: The background sources are mutually exclusive
The app SHALL treat the background as ONE choice among a colour preset, a background image and a
shot chart, and SHALL record which of them is active explicitly rather than inferring it from
which keys happen to be populated. Selecting any source SHALL clear the others. At most one
SHALL be active at any time.

#### Scenario: Preset replaces an image
- **WHEN** a background image is active and the user applies a preset
- **THEN** the preset becomes active and `backgroundImagePath` becomes empty

#### Scenario: Image replaces a preset
- **WHEN** a preset is active and the user applies a background image
- **THEN** the image becomes active and `backgroundPreset` becomes empty

#### Scenario: A shot chart replaces either
- **WHEN** a preset or an image is active and the user applies a shot-chart background
- **THEN** the shot chart becomes active and both `backgroundPreset` and `backgroundImagePath`
  become empty

#### Scenario: Either replaces a shot chart
- **WHEN** a shot-chart background is active and the user applies a preset or an image
- **THEN** that becomes the active source and the shot chart is no longer drawn

#### Scenario: Two sources are never both active
- **WHEN** any background is applied
- **THEN** exactly one source is recorded as active, so no renderer has to choose between two

#### Scenario: An existing install keeps its background
- **WHEN** the app starts with a background chosen before this change
- **THEN** the active source is derived from the stored keys — a preset if one is set, an image
  if a path is set, otherwise none — and the user sees no change

### Requirement: Text reads on the fill behind it
Text and icons on a coloured fill SHALL use the theme's content colour for that fill where it measures at least 3:1 against it, and black or white, whichever contrasts more, otherwise. This SHALL hold with or without glass chrome or a background preset. Error, warning, success and badge fills have no content colour of their own and SHALL start from Primary Contrast.

#### Scenario: Error fill in the default light theme
- **WHEN** a STOP button or the "Scale not found" warning is shown in the default light theme
- **THEN** its text SHALL be white, not the theme's blue

#### Scenario: A button whose fill changes
- **WHEN** the STOP button turns into Purge and its fill changes from Error to Primary
- **THEN** its text SHALL be chosen for Primary

#### Scenario: A readable theme colour is kept
- **WHEN** the theme's content colour measures at least 3:1 on the fill
- **THEN** it SHALL be used as set

### Requirement: Primary used as text is readable
Primary used as text, an icon or a link SHALL be drawn in Primary where it measures at least 3:1 against Surface, and in Primary Contrast otherwise, subject to the same 3:1 rule.

#### Scenario: Pale Primary
- **WHEN** the default light theme is active, whose Primary is a pale tile fill
- **THEN** links and values SHALL use its blue Primary Contrast

#### Scenario: Default dark theme
- **WHEN** the default dark theme is active
- **THEN** links and values SHALL stay in Primary

### Requirement: Theme colours are named by what they affect
The theme editor SHALL label each colour by what it affects and SHALL NOT show internal colour keys. It SHALL explain what the selected colour affects. Every colour offered SHALL affect something in the app.

#### Scenario: Selecting a colour
- **WHEN** the user selects the colour stored as `primaryColor`
- **THEN** the editor SHALL be headed with its label, "Buttons & Selection", and say which parts of the app use it

#### Scenario: A saved theme with a removed colour
- **WHEN** a saved theme still carries `actionButtonContentColor` or `successButtonColor`
- **THEN** it SHALL load with its other colours intact, and the removed ones SHALL have no effect
