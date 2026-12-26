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
        color: Qt.alpha(Theme.iconColor, mouseArea.pressed ? 0.25 : mouseArea.containsMouse ? 0.12 : 0)

        Behavior on color { ColorAnimation { duration: 100 } }

        Accessible.role: Accessible.Button
        Accessible.name: TranslationManager.translate("profileinfo.button.accessible",
            "Profile info for") + " " + (root.profileName || root.profileFilename)
        Accessible.focusable: true
        Accessible.onPressAction: mouseArea.clicked(null)

        ColoredIcon {
            anchors.fill: parent
            source: "qrc:/icons/info.svg"
            iconWidth: root.buttonSize
            iconHeight: root.buttonSize
            iconColor: Theme.iconColor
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
