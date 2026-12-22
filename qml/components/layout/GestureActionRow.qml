// One gesture-selector row, used by both editors (layout-widget-gesture-overrides).
//
// `reserved`: the gesture keeps the widget's page reachable, so it is shown and explained
// but not editable — rather than hidden, which would read as "nothing here".

import QtQuick
import QtQuick.Layouts
import Decenza

Rectangle {
    id: row

    // "Click:" / "Long:" / "DblClk:"
    required property string gestureLabel
    // "" when unset.
    required property string actionId
    // Resolved by the owner, which knows whether to expand a parameterized action.
    required property string actionLabel
    // "Long press action" etc.
    property string accessibleLabel: gestureLabel
    property bool reserved: false
    // Already translated ("Opens Steam").
    property string reservedLabel: ""

    signal picked()

    Layout.fillWidth: true
    Layout.preferredHeight: Theme.scaled(28)
    radius: Theme.scaled(4)
    color: Theme.backgroundColor
    border.color: row.reserved ? Theme.borderColor
                               : (row.actionId ? Theme.primaryColor : Theme.borderColor)
    border.width: 1
    opacity: row.reserved ? 0.6 : 1.0

    Accessible.role: Accessible.Button
    Accessible.name: row.accessibleLabel + ", "
                     + (row.reserved ? row.reservedLabel : row.actionLabel)
    Accessible.description: row.reserved
        ? TranslationManager.translate("gesturerow.accessible.reserved",
              "Reserved so this widget's page stays reachable. Clear the other gesture to free it.")
        : ""
    // Focusable even when reserved: a screen-reader user must still hear which page it
    // opens and why it is locked. Only the press action is suppressed.
    Accessible.focusable: true
    Accessible.onPressAction: if (!row.reserved) row.picked()

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.scaled(4)
        anchors.rightMargin: Theme.scaled(4)

        Text {
            text: row.gestureLabel
            color: Theme.textSecondaryColor
            font: Theme.captionFont
            Accessible.ignored: true
        }
        Text {
            Layout.fillWidth: true
            text: row.reserved ? row.reservedLabel : row.actionLabel
            color: row.reserved ? Theme.textSecondaryColor
                                : (row.actionId ? Theme.primaryTextColor : Theme.textColor)
            font: Theme.captionFont
            elide: Text.ElideRight
            Accessible.ignored: true
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: !row.reserved
        onClicked: row.picked()
    }
}
