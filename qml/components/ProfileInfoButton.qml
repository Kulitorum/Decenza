import QtQuick
import Decenza

// An (i) button beside a profile name; the parent handles clicked().

Item {
    id: root

    property string profileFilename: ""
    property string profileName: ""

    property real buttonSize: Theme.scaled(28)

    width: buttonSize
    height: buttonSize

    signal clicked()

    Rectangle {
        id: button
        anchors.fill: parent
        radius: width / 2
        color: mouseArea.pressed ? Qt.darker(Theme.surfaceColor, 1.15) :
               mouseArea.containsMouse ? Theme.surfaceColor : "transparent"
        border.width: 1
        border.color: mouseArea.containsMouse || mouseArea.pressed ? Theme.borderColor : "transparent"

        Behavior on color { ColorAnimation { duration: 100 } }
        Behavior on border.color { ColorAnimation { duration: 100 } }

        Accessible.role: Accessible.Button
        Accessible.name: TranslationManager.translate("profileinfo.button.accessible",
            "Profile info for") + " " + (root.profileName || root.profileFilename)
        Accessible.focusable: true
        Accessible.onPressAction: mouseArea.clicked(null)

        Text {
            anchors.centerIn: parent
            text: "i"
            font.pixelSize: Theme.scaled(14)
            font.bold: true
            font.italic: true
            // No family: inherits Decenza Sans. A generic alias like "serif" makes
            // Qt run a full font-alias sweep (~45 ms, with a warning), then fall
            // back to a host font.
            color: Theme.primaryTextColor
            Accessible.ignored: true
        }

        MouseArea {
            id: mouseArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor

            onClicked: root.clicked()
        }
    }

    // Focus indicator
    Rectangle {
        anchors.fill: button
        anchors.margins: -Theme.focusMargin
        visible: root.activeFocus || button.activeFocus
        color: "transparent"
        border.width: Theme.focusBorderWidth
        border.color: Theme.focusColor
        radius: button.radius + Theme.focusMargin
    }
}
