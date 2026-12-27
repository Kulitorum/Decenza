import QtQuick
import QtQuick.Layouts
import Decenza

// A labelled checkbox card (extraction view selector, graph options menu).
Rectangle {
    id: card

    required property string label
    property string description: ""
    required property bool checked

    signal toggled(bool enabled)

    Layout.fillWidth: true
    // Grows when a translated description wraps.
    Layout.preferredHeight: Math.max(Theme.scaled(48), cardRow.implicitHeight + Theme.scaled(8))
    radius: Theme.cardRadius
    color: Theme.backgroundColor

    // The AccessibleMouseArea below speaks for the card; announcing this too reads it twice.
    Accessible.ignored: true

    RowLayout {
        id: cardRow
        anchors.fill: parent
        anchors.leftMargin: Theme.spacingMedium
        anchors.rightMargin: Theme.spacingMedium
        spacing: Theme.spacingMedium

        GraphOptionHeader {
            label: card.label
            description: card.description
        }

        Rectangle {
            Layout.preferredWidth: Theme.scaled(20)
            Layout.preferredHeight: Theme.scaled(20)
            Layout.alignment: Qt.AlignVCenter
            radius: Theme.scaled(4)
            color: card.checked ? Theme.primaryColor : "transparent"
            border.color: card.checked ? Theme.primaryColor : Theme.textSecondaryColor
            border.width: Theme.scaled(2)

            ThemedIcon {
                anchors.centerIn: parent
                source: "qrc:/icons/tick.svg"
                iconSize: Theme.scaled(14)
                color: Theme.primaryContentColor
                visible: card.checked
                Accessible.ignored: true
            }
        }
    }

    AccessibleMouseArea {
        anchors.fill: parent
        accessibleName: card.label
        accessibleItem: card
        accessibleRole: Accessible.CheckBox
        accessibleChecked: card.checked
        onAccessibleClicked: card.toggled(!card.checked)
    }
}
