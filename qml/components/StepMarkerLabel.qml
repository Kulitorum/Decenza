import QtQuick
import "GraphUtils.js" as GraphUtils
import "ProfileStepText.js" as ProfileStepText

// A step's name reading up the plot, with what ended the step beside it. No app singletons, for
// ShotGraphView: `style` is Theme or a ShotGraphStyle.
Item {
    id: label

    required property var style
    required property string name
    required property var ending  // ProfileStepText.reached(), or null
    required property int pixelSize
    // A long name gives way to the ending when the plot is too short for both.
    required property real maxLength
    property color nameColor: Qt.alpha(label.style.textColor, 0.8)
    property bool nameBold: false

    readonly property real endingRoom: label.ending ? endingText.implicitWidth + label.style.scaled(6) : 0

    width: nameText.width + label.endingRoom
    height: nameText.height
    rotation: -90
    transformOrigin: Item.TopLeft

    Rectangle {
        anchors.fill: parent
        anchors.margins: label.style.scaled(-2)
        color: GraphUtils.labelPlate(label.style)
        radius: label.style.scaled(2)
    }

    Text {
        id: nameText
        textFormat: Text.PlainText
        text: label.name
        width: label.ending ? Math.min(implicitWidth, label.maxLength - label.endingRoom) : implicitWidth
        elide: Text.ElideRight
        font.pixelSize: label.pixelSize
        font.bold: label.nameBold
        color: label.nameColor
        Accessible.ignored: true
    }

    // Bold: the pressure and weight curves are only 3 to 4:1 on the plate, by theme.
    Text {
        id: endingText
        visible: !!label.ending
        anchors.right: parent.right
        text: label.ending?.text ?? ""
        font.pixelSize: label.pixelSize
        font.bold: true
        color: ProfileStepText.quantityColor(label.ending?.quantity ?? "", label.style)
        Accessible.ignored: true
    }
}
