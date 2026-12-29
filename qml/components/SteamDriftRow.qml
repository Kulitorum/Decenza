import QtQuick
import QtQuick.Layouts
import Decenza

// One reading on the Steam Health card, with a bar from the clean baseline toward the warning.
ColumnLayout {
    id: driftRow

    required property string label
    required property string range
    required property real progress
    required property real warnProgress

    // Halfway to the warning is where the AI tools say to watch it, too.
    function driftColor(normal: color): color {
        return progress >= warnProgress ? Theme.errorColor
            : progress >= warnProgress / 2 ? Theme.warningColor : normal
    }

    Layout.fillWidth: true
    spacing: Theme.scaled(4)

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacingMedium

        Text {
            text: driftRow.label
            color: driftRow.driftColor(Theme.textColor)
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(14)
            font.bold: true
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        Item { Layout.fillWidth: true }

        Text {
            text: driftRow.range
            color: Theme.textSecondaryColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(11)
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.scaled(6)
        radius: Theme.scaled(3)
        color: Theme.backgroundColor

        Rectangle {
            width: parent.width * driftRow.progress
            height: parent.height
            radius: Theme.scaled(3)
            color: driftRow.driftColor(Theme.primaryColor)
        }
    }
}
