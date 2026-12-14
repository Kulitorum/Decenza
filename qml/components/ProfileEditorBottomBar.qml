import QtQuick
import Decenza

// The profile editors' bottom bar: title, read-only and modified marks, frame
// count, stop target, and Done.
BottomBar {
    id: bar

    required property ProfileEditorSession session
    property bool modified: false
    // Counteracts the keyboard shift, so the bar stays at the screen bottom.
    property real keyboardOffset: 0
    property string doneAccessibleName: TranslationManager.translate("profileEditor.finishEditing", "Finish editing profile")

    readonly property var profile: session.profile

    transform: Translate { y: bar.keyboardOffset }
    title: bar.profile ? bar.profile.title : TranslationManager.translate("profileEditor.profile", "Profile")
    onBackClicked: bar.session.handleBack()

    Text {
        text: TranslationManager.translate("profileEditor.readOnly", "Read-Only")
        color: Theme.warningColor
        font: Theme.bodyFont
        visible: bar.session.sourceReadOnly
    }

    Tr {
        key: "profileeditor.status.modified"
        fallback: "• Modified"
        color: Theme.modifiedIndicatorColor
        font: Theme.bodyFont
        visible: bar.modified && !bar.session.sourceReadOnly
    }

    Rectangle { width: 1; height: Theme.scaled(30); color: bar.contentColor; opacity: 0.3; visible: !!bar.profile }

    Text {
        text: bar.profile ? (bar.profile.steps ? bar.profile.steps.length : 0) + " " + TranslationManager.translate("profileEditor.frames", "frames") : ""
        color: bar.contentColor
        font: Theme.bodyFont
    }

    Rectangle { width: 1; height: Theme.scaled(30); color: bar.contentColor; opacity: 0.3; visible: !!bar.profile }

    Text {
        readonly property bool hasWeight: !!bar.profile && bar.profile.target_weight > 0
        readonly property bool hasVolume: !!bar.profile && bar.profile.target_volume > 0
        text: {
            if (!bar.profile) return ""
            var parts = []
            if (hasWeight) parts.push(bar.profile.target_weight.toFixed(0) + TranslationManager.translate("units.grams", "g"))
            if (hasVolume) parts.push(bar.profile.target_volume.toFixed(0) + TranslationManager.translate("units.ml", "ml"))
            return parts.length > 0 ? parts.join(" / ") : TranslationManager.translate("profileEditor.off", "off")
        }
        // One target set takes its colour; both set stays neutral.
        color: hasWeight && !hasVolume ? Theme.weightColor
             : hasVolume && !hasWeight ? Theme.flowColor
             : bar.contentColor
        font: Theme.bodyFont
    }

    AccessibleButton {
        id: doneButton
        text: TranslationManager.translate("profileEditor.doneButton", "Done")
        accessibleName: bar.doneAccessibleName
        onClicked: bar.session.handleBack()
        background: Rectangle {
            implicitWidth: Math.max(Theme.scaled(80), doneText.implicitWidth + Theme.scaled(32))
            implicitHeight: Theme.scaled(36)
            radius: Theme.scaled(6)
            color: doneButton.down || doneButton.isPressed ? Qt.darker(Theme.primaryContrastColor, 1.1) : Theme.primaryContrastColor
        }
        contentItem: Text {
            id: doneText
            text: doneButton.text
            font.pixelSize: Theme.scaled(14)
            font.family: Theme.bodyFont.family
            color: Theme.primaryColor
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }
}
