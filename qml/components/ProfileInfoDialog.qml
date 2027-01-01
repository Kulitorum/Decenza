import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Profile Info for the selected profile, with the values this shot is set to. A dialog, so Brew
// Settings stays open behind it with its unsaved changes.
DecenzaDialog {
    id: root

    property alias brewTemperatureC: info.brewTemperatureC
    property alias brewWeightG: info.brewWeightG
    property var previewProfile: null
    readonly property var profile: previewProfile || ProfileService.currentProfileSummary

    title: TranslationManager.translate("profileinfo.title", "Profile Info")
    header: null
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.scaled(700), (parent ? parent.width : Theme.scaled(700)) * 0.95)
    height: (parent ? parent.height : Theme.scaled(700)) * 0.9
    modal: true
    closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
    padding: Theme.spacingMedium
    topPadding: padding

    onAboutToShow: info.load()
    onOpened: closeButton.forceActiveFocus()
    // Or each change in Brew Settings would redraw the hidden graph.
    onClosed: info.loadedProfile = null

    background: Rectangle {
        color: Theme.backgroundColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacingSmall

        ProfileInfoView {
            id: info
            Layout.fillWidth: true
            Layout.fillHeight: true
            useCurrentProfile: !root.previewProfile
            profileFilename: root.profile.filename || ""
            profileName: root.profile.title || ""
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingMedium

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("profileinfo.brewValues",
                    "Temperature and stop weight are the ones set in Brew Settings.")
                font: Theme.labelFont
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
            }

            AccessibleButton {
                id: closeButton
                text: TranslationManager.translate("common.button.close", "Close")
                accessibleName: text
                onClicked: root.close()
            }
        }
    }
}
