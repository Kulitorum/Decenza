import QtQuick
import "PillFit.js" as PillFit

// A most-recently-used pill list: bags, equipment or recipes. Activating a pill
// moves it to the front of the next inventory, which would repack the row under
// the user's finger, so an open row keeps the order it is showing (#1673).
QtObject {
    property var items: []
    // From close until the next inventory: that one is taken in true MRU order,
    // even if the row has already reopened.
    property bool _releasePending: false

    function adopt(next: var, rowOpen: bool): void {
        items = rowOpen && !_releasePending ? PillFit.keepOrder(items, next, "id") : next
        _releasePending = false
    }
    // Call on close, before requesting the inventory again.
    function release(): void {
        _releasePending = true
    }
}
