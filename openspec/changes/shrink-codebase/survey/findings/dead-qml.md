# Dead QML survey

Searches (all word-boundary `\bname\b`, comment-only hits discounted): tree = qml/ (excl. third_party, SettingsSearchEntries.js), src/, tests/, tools/ (scan.py, scan2.py in this dir). CMake lists not counted as use.

| location | kind | lines removable | searches run | confidence | note |
|---|---|---|---|---|---|
| qml/components/library/LibraryItemCard.qml:148-171 | qml function | 25 | `\bresolveContent\b` qml,src,tests,tools -> 1 (decl) | high | read; sample-variable substitution, no caller |
| qml/components/SharedAppNavigation.qml:275-290 | qml function x3 | 15 | `goToPressureEditor|goToFlowEditor|goToAdvancedEditor` qml,src,tests,docs,openspec; also `"goTo"` string dispatch -> only decls | high | `pressureEditorPage`/`flowEditorPage`/`profileEditorPage` Components stay (used elsewhere) |
| qml/components/BrowserRouteHistory.js:499-509 | js function | 12 | `isStackPrefix` qml,src,tests,tools -> 1 | high | read |
| qml/main.qml:3116-3121 | qml function | 7 | `announceNavigation` qml,src,tests -> 1 | high | includes its comment |
| qml/components/ShotPlanText.qml:52-55,126 | property x3 | 5 | `_tempOverride`, `_yieldOverride`, `_color` incl `on_XxxChanged` -> 1 each | high | read |
| qml/components/BrowserRouteHistory.js:495-497 | js function | 4 | `sameStack` qml,src,tests,tools -> 1 | high | read |
| qml/components/ValueInput.qml:1138-1140 | qml function | 4 | `gearToLabelIndex` -> 1 | high | sibling `labelIndexToGear` is used |
| qml/components/ShotMapScreensaver.qml:66-68 | qml function | 4 | `\bfetchShots\b` qml,src,tests -> decl only (tools/qt-gc-diagnostics hit is a separate synthetic QML) | high | |
| qml/Theme.qml:1069,1094,1095,1098,1103,1111,1112 | property x7 | 7 | `smallMargin settingsColumnMin settingsColumnMax gaugeSize chartFontSize buttonDefault buttonHover` qml,src,tests,tools -> 1 each | medium | not checked for `Theme["..."]` dynamic lookup |
| qml/components/BrewDialog.qml:79,80,99,115 | property x4 | 4 | `_yieldRecipeRequestId _yieldBagRequestId _profileErrorText equipmentRpmCapable` -> 1 each | medium | |
| qml/components/library/LibraryItemCard.qml:96,98,100-102 | property x3 | 5 | `itemBgColor itemEmojiIsSvg itemHasAction` -> 1 each | medium | |
| qml/components/ShotMapScreensaver.qml:35-36 | property x2 | 2 | `mapMinLat mapMaxLat` -> 1 | medium | |
| qml/pages/HotWaterPage.qml:240 | property | 1 | `editingVesselIndex` -> 1 | medium | |
| qml/components/FlipClockScreensaver.qml:31 | property | 1 | `cardDarkColor` -> 1 | medium | |
| qml/pages/RecipeWizardPage.qml:245 | qml function | 1 | `drinkTypeIcon\b` -> 1 (`drinkTypeIcons` is used) | high | |
| qml/pages/settings/SettingsFirmwareTab.qml:51 | property | 1 | `stateIdle` -> 1 | medium | one of an enum mirror set; remove only if siblings go too |

## Ruled OUT
- Files: every one of 362 non-third-party .qml files has >=1 real use (scan2.py lists 99 with exactly one; single uses read for: CurrentPageBackground, SharedCardTapArea, WaterRatioDialog, EquipmentInfoDialog, NativeEquipmentInventoryStyle, FlowEditorPage, PressureEditorPage, CrtOverlay, UpgradeFloorNotice (src/main.cpp qrc load), RecipeField, RecipeResolver, SearchKeywordChip, GraphRightAxisLabels (HistoryShotGraph.qml:759), PortalStatusIndicator, DonateOption). FavoritesRowAction is used only as a cast type (`item as FavoritesRowAction`, FavoritesListView.qml:241) and as documented root type of delegates; not dead. Zero dead files.
- JS: of 17 .js files only sameStack and isStackPrefix lack callers.
- Properties holding inline objects (`property Connections x: Connections {}`, `Binding`, `Timer`, `Image`, `default property alias`): live objects, not dead.
- CrtShaderEffect.qml resWidth/resHeight: shader uniforms (shaders/crt.frag:10-11).
- GrindSuggestionRequest `_requestKey` (on_RequestKeyChanged), LastShotChartSource `historyStateKey`, webclient/Main.qml `currentNavigationContext`: have onXxxChanged handlers.
- SettingsCalibrationTab.qml:194 `_profile`: single use but comment says it exists to make a binding depend on a signal; left alone.
- Commented-out code blocks of 5+ lines: none (only `// Usage:` doc comments in SharedKeyboardAwareContainer, ThemedIcon, AutoRangingAxis, ConversationOverlay).
- `visible:false`/`enabled:false` constants: `enabled: false` only in LastShotChartRenderer (pass-through of input, intentional). No never-loaded Component/`property Component` found (id with <=1 use: none).

## Totals
- High confidence: 77 lines (25+15+12+7+5+4+4+4+1)
- Medium (script only): 22 lines
