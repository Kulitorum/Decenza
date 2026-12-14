import QtQuick

// Root type for a Repeater/DelegateModel delegate that code OUTSIDE it reaches into (a
// sibling's key handler, a DropArea). `Repeater.itemAt(i)` and `drag.source` are untyped, so
// member reads on an anonymous delegate compile and throw only at runtime; this type makes
// them a checked `as RepeaterDelegateItem` cast.
Item {
    // The LIVE position after any drag reorder: `DelegateModel.itemsIndex`, or a plain
    // Repeater's `index`. Required because it feeds `items.move()` and selected-preset
    // settings, where a default -1 would read as "nothing selected", not a wiring bug.
    required property int itemIndex

    // The child keyboard navigation focuses; the root never takes focus. Null in the
    // reorder-only delegates (FavoritesListView, LayoutEditorZone, ScreensaverEditorPopup),
    // so callers go through a guarded helper.
    property Item focusTarget: null
}
