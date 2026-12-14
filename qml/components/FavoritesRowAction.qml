import QtQuick

// Root type for a FavoritesListView trailing-action delegate; nest the control inside it.
// FavoritesListView binds these three in `onLoaded` behind a checked cast, so a delegate
// rooted at the wrong type warns at load instead of rendering an inert button.
Item {
    // A QVariantMap, never a QObject. Null until the row is populated.
    property var row: null

    // Changes as rows are dragged.
    property int rowIndex: -1

    property bool selected: false
}
