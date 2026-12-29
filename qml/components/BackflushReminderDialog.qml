import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Either answer keeps it away until the machine next wakes, on every screen.
DecenzaDialog {
    id: root

    required property bool onHomeScreen
    readonly property bool due: onHomeScreen && MaintenanceService.snapshot.backflushDue === true
        && ConversationSession.nextShotReminder.length === 0
    property int _shots: 0  // outlives the reset while the dialog fades out

    logName: "Backflush reminder"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.dialogWidth + 2 * padding, parent ? parent.width * 0.9 : Theme.dialogWidth)
    closePolicy: Popup.NoAutoClose
    title: TranslationManager.translate("backflush.reminder.title", "Time to backflush")
    onDueChanged: {
        if (due) {
            _shots = MaintenanceService.snapshot.shotsSinceCleaning
            open()
        } else {
            close()
        }
    }
    onOpened: {
        runButton.forceActiveFocus()
        AccessibilityManager.announce(message.Accessible.name, true)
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
            id: message
            Layout.fillWidth: true
            text: TranslationManager.translate("backflush.reminder.text",
                "You have made %1 shots since the last cleaning.").arg(root._shots)
            textFormat: Text.PlainText
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: root.title + ". " + text
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(12)

            AccessibleButton {
                Layout.fillWidth: true
                text: TranslationManager.translate("backflush.reminder.later", "Later")
                accessibleName: text
                onClicked: MaintenanceService.execute("answerBackflushReminder")
            }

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
        }
    }
}
