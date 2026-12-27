import QtQuick
import QtQuick.Layouts
import Decenza
import "ValueText.js" as ValueText

// What the latest reply would change on the next shot, for the AI window. The app decides what
// is offered and applies it (AdvisorNextShot).
Rectangle {
    id: strip

    required property Flickable chat  // above the strip, in the same column
    property real _chatHeight: 0

    readonly property var offer: ConversationSession.state.nextShot ?? ({})
    readonly property var changes: offer.changes ?? []
    readonly property int changeCount: changes.length
    readonly property var alreadySet: offer.alreadySet ?? []
    readonly property bool canUndo: offer.canUndo ?? false
    readonly property bool available: offer.available ?? false

    // Watching canUndo would miss a second update, and here it may not have updated yet.
    onChangeCountChanged: {
        if (changeCount === 0 && (offer.canUndo ?? false))
            AccessibilityManager.announce(updatedText.text)
    }

    // The strip takes its height from the chat, after the chat has scrolled to the new reply.
    Connections {
        target: strip.chat
        function onHeightChanged() {
            const chat = strip.chat
            if (chat.contentY + strip._chatHeight >= chat.contentHeight - 1)
                chat.contentY = Math.max(0, chat.contentHeight - chat.height)
            strip._chatHeight = chat.height
        }
    }

    function label(field: string): string {
        if (field === "grind")
            return TranslationManager.translate("postshotreview.carry.grind", "Grind")
        if (field === "dose")
            return TranslationManager.translate("postshotreview.carry.dose", "Dose")
        if (field === "rpm")
            return TranslationManager.translate("grind.quickSelect.rpmLabel", "RPM")
        return TranslationManager.translate("nextShot.stopAt", "Stop at")
    }

    // Non-breaking within a value, so a narrow window wraps between values.
    function describe(values: var): string {
        return values.map(row => (label(row.field) + " " + ValueText.nextShotChange(row)).replace(/ /g, "\u00a0"))
                   .join(" · ")
    }

    visible: changeCount > 0 || canUndo || alreadySet.length > 0
    implicitHeight: rows.implicitHeight + 2 * Theme.scaled(4)
    radius: Theme.scaled(4)
    color: Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.15)
    border.color: Theme.primaryColor
    border.width: 1

    ColumnLayout {
        id: rows
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Theme.scaled(8)
        anchors.rightMargin: Theme.scaled(8)
        spacing: 0

        Text {
            Layout.fillWidth: true
            visible: strip.alreadySet.length > 0
            text: TranslationManager.translate("nextShot.alreadySet", "Your next shot is already set to this:")
                + " " + strip.describe(strip.alreadySet)
            textFormat: Text.PlainText
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        RowLayout {
            visible: strip.canUndo
            spacing: Theme.spacingSmall

            Text {
                id: updatedText
                Layout.fillWidth: true
                text: TranslationManager.translate("nextShot.updated", "Next shot updated")
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
            AccessibleButton {
                text: TranslationManager.translate("nextShot.undo", "Undo")
                accessibleName: TranslationManager.translate("nextShot.undo.accessible", "Undo the next shot update")
                enabled: strip.available
                onClicked: ConversationSession.request("undoNextShot")
            }
        }

        RowLayout {
            visible: strip.changeCount > 0
            spacing: Theme.spacingSmall

            Text {
                Layout.fillWidth: true
                text: strip.describe(strip.changes)
                textFormat: Text.PlainText
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
            AccessibleButton {
                text: TranslationManager.translate("postshotreview.carry.apply", "Update next shot")
                accessibleName: text
                primary: true
                enabled: strip.available
                onClicked: ConversationSession.request("updateNextShot", { offerId: strip.offer.offerId })
            }
        }
    }
}
