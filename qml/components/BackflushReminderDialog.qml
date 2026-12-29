import QtQuick
import QtQuick.Layouts
import Decenza

// Either answer keeps it away until the machine next wakes, on every screen.
HomeReminderDialog {
    id: root

    required property bool onHomeScreen
    readonly property bool due: onHomeScreen && MaintenanceService.snapshot.backflushDue === true
        && ConversationSession.nextShotReminder.length === 0

    logName: "Backflush reminder"
    title: TranslationManager.translate("backflush.reminder.title", "Time to backflush")
    onDueChanged: {
        if (due) {
            reminderText = TranslationManager.translate("backflush.reminder.text",
                "You have made %1 shots since the last cleaning.").arg(MaintenanceService.snapshot.shotsSinceCleaning)
            open()
        } else {
            close()
        }
    }
    mainButton: runButton
    buttons: [
        AccessibleButton {
            Layout.fillWidth: true
            text: TranslationManager.translate("backflush.reminder.later", "Later")
            accessibleName: text
            onClicked: MaintenanceService.execute("answerBackflushReminder")
        },
        AccessibleButton {
            id: runButton
            Layout.fillWidth: true
            primary: true
            text: TranslationManager.translate("backflush.runNow", "Run now")
            accessibleName: text
            onClicked: {
                MaintenanceService.execute("answerBackflushReminder")
                AppShell.backflushRequested()
            }
        }
    ]
}
