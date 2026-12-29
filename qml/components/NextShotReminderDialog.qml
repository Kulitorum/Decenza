import QtQuick
import QtQuick.Layouts
import Decenza
import "ValueText.js" as ValueText

// After "Update next shot", the changes only the user can make. They are already on the next shot:
// OK just says the grinder and the dose now match.
HomeReminderDialog {
    id: root

    required property bool onHomeScreen
    readonly property var reminder: onHomeScreen ? ConversationSession.nextShotReminder : []

    function label(field: string): string {
        if (field === "grind")
            return TranslationManager.translate("nextShot.reminder.grind", "Set the grinder:")
        if (field === "rpm")
            return TranslationManager.translate("nextShot.reminder.rpm", "Set the grinder RPM:")
        return TranslationManager.translate("nextShot.reminder.dose", "Weigh out:")
    }

    logName: "Next shot reminder"
    title: TranslationManager.translate("nextShot.reminder.title", "Before your next shot")
    onReminderChanged: {
        if (reminder.length > 0) {
            reminderText = reminder.map(change => label(change.field) + " " + ValueText.nextShotChange(change)).join("\n")
            open()
        } else {
            close()
        }
    }
    mainButton: okButton
    buttons: AccessibleButton {
        id: okButton
        Layout.alignment: Qt.AlignHCenter
        text: TranslationManager.translate("common.button.ok", "OK")
        accessibleName: text
        primary: true
        onClicked: ConversationSession.request("acknowledgeNextShot")
    }
}
