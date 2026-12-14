import QtQuick
import Decenza

// Base type for every widget under layout/items/: the type LayoutItemDelegate casts
// `loader.item` to, so the properties it sets are checked at lint time.
//
// Adding a widget: root it at this type and register it in the three places CLAUDE.md lists
// (CMakeLists.txt, LayoutItemDelegate's switch, widgetCatalogTable()).
Item {
    // Set by the delegate from the zone the widget landed in.
    property bool isCompact: false

    property var modelData: ({})

    // Zone style propagation (composable-brew-bar).
    property color zoneTextColor: Theme.textColor
    // Transparent = unset, use Theme. Set only by LayoutPreview, when previewing an
    // unapplied background colour.
    property color zoneFillOverride: "transparent"
    property bool zoneValueBold: false
    property string zoneStyle: "standard"
}
