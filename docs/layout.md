# Dynamic layout

The idle page renders the user's layout through the same QML components on native and Wasm. Start with [Shared UI](CLAUDE_MD/SHARED_UI.md) for build registration and service contracts.

## Data and editing

[SettingsNetwork](../src/core/settings_network.cpp) stores the JSON in `layout/configuration`. See `defaultLayoutJson()` for the current zones, default contents and schema. Each zone holds ordered items. An item's `type` selects its implementation and `id` distinguishes instances of the same type. Preserve instance IDs when moving or reordering.

[LayoutService](../src/remote/layoutservice.h) exposes `layoutConfiguration`, the revision and zone and item accessors. [IdlePage](../qml/pages/IdlePage.qml) reads the configuration. When calling an invokable from a binding, track the configuration property so edits invalidate the binding.

[SettingsLayoutTab](../qml/pages/settings/SettingsLayoutTab.qml) coordinates selection and editing. [LayoutEditorZone](../qml/pages/settings/LayoutEditorZone.qml) handles zone interactions and chip moves. [LayoutWrite](../qml/components/layout/LayoutWrite.qml) submits operations with the expected revision and matches the completion to the pending request.

## Rendering

[LayoutItemDelegate](../qml/components/layout/LayoutItemDelegate.qml) selects the item, loads it and binds the zone styling, model data and compact state. Declare `required property var modelData` explicitly in a delegate with required properties. The loaded widget fills its loader. Its implicit size flows back to the parent layout.

- Automatic sizing uses compact items in top and bottom bars, `statusBar` and `lowerMidBar`. Explicit `compact` or `large` overrides the automatic choice.
- [LayoutBarZone](../qml/components/layout/LayoutBarZone.qml) and [LayoutCenterZone](../qml/components/layout/LayoutCenterZone.qml) handle spacing and alignment. Center sizing accounts for auto-sized items, spacers and zone scale.
- Large built-in action tiles can render as [CustomItem](../qml/components/layout/items/CustomItem.qml) via `LayoutActions.compiledTile()`. Derive support for new tile types from that function. [Consolidating the existing dispatch](plans/2026-12-28-audit-follow-ups.md#compiled-layout-tiles) is pending. Check compact and large rendering when changing an action widget.
- When positioning a popup relative to its width, avoid deriving that width from children whose size depends on the popup position. See [QML Gotchas](CLAUDE_MD/QML_GOTCHAS.md) for binding and text pitfalls.

## Adding widgets

1. Register the QML source for both clients. Add the loader mapping in `LayoutItemDelegate.qml` and a `widgetCatalogTable()` row in [layoutcatalog.cpp](../src/core/layoutcatalog.cpp). The catalog supplies the palette, labels and widget library. Check the center zone's sizing rules for the new type.
2. Declare per-instance option keys in `readoutOptionSchema()`. For a non-text display default, update `displayModeDefaults()` and read `defaultDisplayModeForType()` in the item. This keeps the options indicator and [ReadoutOptionsPopup](../qml/components/layout/ReadoutOptionsPopup.qml) consistent.
3. For gestures, declare `longPressAction` and `doubleclickAction` in the schema. Define the reserved navigation action in `gestureReservedDestination()`, empty if a tap already opens the page. A stored `"none"` explicitly silences the gesture. An unset value allows the reserved action.

## Actions

Add a row with ID, translation key, fallback label and contexts to `layoutActionTable()`. Set `inPicker=false` for a legacy ID that still needs a label. Implement dispatch once in [LayoutActions.execute()](../qml/components/layout/LayoutActions.qml). Use `runGestureOrReserved` for gesture dispatch and `hasGesture` to enable double-click handling, taking the type from `modelData.type`. See `tst_customwidgethtml` for catalog, dispatch and gesture coverage.

See [Custom widget text](text-widget.md) for formatting and variables.
