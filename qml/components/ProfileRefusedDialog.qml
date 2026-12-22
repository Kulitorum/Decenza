import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Driven by ProfileManager.profileRefusedUnreadable: the profile uses a step
// setting or value the parser does not understand. The exact key is shown
// because it is the whole diagnosis for a bug report. Either key list may be
// empty (a profile can also be refused for having no steps, or too many).
DecenzaDialog {
    id: root

    property string eventId: ""
    property string profileTitle: ""
    property string profileFilename: ""
    property var unsupportedKeys: []
    property var malformedValues: []
    property bool actionsEnabled: true

    readonly property bool hasKeyDetail: unsupportedKeys.length > 0 || malformedValues.length > 0

    signal dismissRequested(string eventId)

    anchors.centerIn: parent
    width: Theme.dialogWidth + 2 * padding
    modal: true
    dim: true
    padding: Theme.dialogPadding
    closePolicy: Dialog.NoAutoClose
    browserBackDismissible: false

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 2
        border.color: Theme.errorColor
    }

    onOpened: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            AccessibilityManager.announce(Theme.toAccessibleText(
                titleText.text + ". " + bodyText.text
                + (root.hasKeyDetail ? " " + detailText.text : "")))
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        // Header (icon + title)
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.scaled(50)
            Layout.topMargin: Theme.scaled(10)

            RowLayout {
                anchors.left: parent.left
                anchors.leftMargin: Theme.scaled(20)
                anchors.right: parent.right
                anchors.rightMargin: Theme.scaled(20)
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.scaled(12)

                // implicitWidth/Height: a RowLayout child (Quick.layout-positioning).
                Rectangle {
                    implicitWidth: Theme.scaled(32)
                    implicitHeight: Theme.scaled(32)
                    radius: Theme.scaled(16)
                    color: Theme.errorColor

                    Text {
                        anchors.centerIn: parent
                        text: "!"
                        font.pixelSize: Theme.scaled(18)
                        font.bold: true
                        color: Theme.textOnFill(Theme.errorColor)
                        Accessible.ignored: true
                    }
                }

                Text {
                    id: titleText
                    text: TranslationManager.translate("profileRefused.title",
                        "Profile Not Loaded")
                    font: Theme.titleFont
                    color: Theme.textColor
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    Accessible.ignored: true
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderColor
            }
        }

        Text {
            id: bodyText
            text: TranslationManager.translate("profileRefused.body",
                      "“%1” uses settings this version of Decenza does not understand, so it was not loaded.")
                      .arg(root.profileTitle.length > 0 ? root.profileTitle : root.profileFilename)
                  + "\n\n"
                  + TranslationManager.translate("profileRefused.whyRefused",
                      "Loading it anyway would brew a different shot than the profile describes, without saying so. Your previously selected profile is still active.")
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(20)
            Accessible.ignored: true
        }

        // Selectable so the key list can be pasted into a bug report.
        TextEdit {
            id: detailText
            visible: root.hasKeyDetail
            text: {
                var parts = []
                if (root.unsupportedKeys.length > 0)
                    parts.push(TranslationManager.translate("profileRefused.unsupportedKeys",
                        "Unrecognised settings: %1").arg(root.unsupportedKeys.join(", ")))
                if (root.malformedValues.length > 0)
                    parts.push(TranslationManager.translate("profileRefused.malformedValues",
                        "Values that could not be read: %1").arg(root.malformedValues.join(", ")))
                return parts.join("\n")
            }
            readOnly: true
            selectByMouse: true
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: TextEdit.Wrap
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(14)
            Accessible.role: Accessible.StaticText
            Accessible.name: Theme.toAccessibleText(text)
        }

        Text {
            text: TranslationManager.translate("profileRefused.pleaseReport",
                "Please report this so support for it can be added — include the details above.")
            font: Theme.subtitleFont
            color: Theme.textSecondaryColor
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(14)
            Accessible.ignored: true
        }

        // Buttons. Don't override background/contentItem: Button.down stays false
        // on AccessibleButton (its touchArea accepts the press), so press styling
        // would be lost.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(20)
            Layout.bottomMargin: Theme.scaled(20)
            spacing: Theme.scaled(12)

            Item { Layout.fillWidth: true }

            AccessibleButton {
                primary: true
                text: TranslationManager.translate("profileRefused.reportButton", "Report Issue")
                accessibleName: TranslationManager.translate("profileRefused.reportAccessible",
                    "Report this profile problem on GitHub")
                onClicked: Qt.openUrlExternally("https://github.com/Kulitorum/Decenza/issues/new")
            }

            AccessibleButton {
                text: TranslationManager.translate("common.button.close", "Close")
                accessibleName: TranslationManager.translate("common.accessibility.dismissDialog",
                    "Dismiss dialog")
                enabled: root.actionsEnabled
                onClicked: root.dismissRequested(root.eventId)
            }
        }
    }
}
