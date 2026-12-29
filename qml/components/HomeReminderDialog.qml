import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// A reminder over Home that stays until it is answered. The user of it sets `reminderText`, then opens it.
DecenzaDialog {
    id: root

    // Set rather than bound, so it outlives its source while the dialog fades out.
    property string reminderText
    required property Item mainButton
    property alias buttons: buttonRow.data

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.dialogWidth + 2 * padding, parent ? parent.width * 0.9 : Theme.dialogWidth)
    closePolicy: Popup.NoAutoClose
    onOpened: {
        mainButton.forceActiveFocus()
        AccessibilityManager.announce(messageText.Accessible.name, true)
    }

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }
    contentItem: ColumnLayout {
        spacing: Theme.scaled(16)

        Text {
            id: messageText
            Layout.fillWidth: true
            text: root.reminderText
            textFormat: Text.PlainText
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: root.title + ". " + text
        }

        RowLayout {
            id: buttonRow
            Layout.fillWidth: true
            spacing: Theme.scaled(12)
        }
    }
}
