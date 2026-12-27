import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza
import "ValueText.js" as ValueText

// After "Update next shot", the changes only the user can make. They are already on the next shot:
// OK just says the grinder and the dose now match.
DecenzaDialog {
    id: root

    required property bool onHomeScreen
    readonly property var reminder: onHomeScreen ? ConversationSession.nextShotReminder : []
    property var _changes: []  // outlives the reminder while the dialog fades out

    function label(field: string): string {
        if (field === "grind")
            return TranslationManager.translate("nextShot.reminder.grind", "Set the grinder:")
        if (field === "rpm")
            return TranslationManager.translate("nextShot.reminder.rpm", "Set the grinder RPM:")
        return TranslationManager.translate("nextShot.reminder.dose", "Weigh out:")
    }

    logName: "Next shot reminder"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.dialogWidth + 2 * padding, parent ? parent.width * 0.9 : Theme.dialogWidth)
    closePolicy: Popup.NoAutoClose
    title: TranslationManager.translate("nextShot.reminder.title", "Before your next shot")
    onReminderChanged: {
        if (reminder.length > 0) {
            _changes = reminder
            open()
        } else {
            close()
        }
    }
    onOpened: {
        okButton.forceActiveFocus()
        AccessibilityManager.announce(changesText.Accessible.name, true)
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
            id: changesText
            Layout.fillWidth: true
            text: root._changes.map(change => root.label(change.field) + " " + ValueText.nextShotChange(change)).join("\n")
            textFormat: Text.PlainText
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: root.title + ". " + text
        }
        AccessibleButton {
            id: okButton
            Layout.alignment: Qt.AlignHCenter
            text: TranslationManager.translate("common.button.ok", "OK")
            accessibleName: text
            primary: true
            onClicked: ConversationSession.request("acknowledgeNextShot")
        }
    }
}
