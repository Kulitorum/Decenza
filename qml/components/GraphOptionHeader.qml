import QtQuick
import QtQuick.Layouts
import Decenza

// The name and description of a graph option. Ignored by screen readers: the control speaks.
ColumnLayout {
    id: header

    required property string label
    property string description: ""

    Layout.fillWidth: true
    spacing: Theme.scaled(2)

    Text {
        text: header.label
        color: Theme.textColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.bodyFont.pixelSize
        Layout.fillWidth: true
        Accessible.ignored: true
    }

    Text {
        text: header.description
        visible: header.description.length > 0
        color: Theme.textSecondaryColor
        font: Theme.captionFont
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        Accessible.ignored: true
    }
}
