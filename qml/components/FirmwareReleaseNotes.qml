import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// The release-notes block both firmware update dialogs show: a heading over a bounded,
// scrollable, screen-reader-focusable view. Notes come from a vendor's server, so they are
// shown as plain text.
ColumnLayout {
    id: root
    property string notes: ""
    property bool loading: false

    spacing: Theme.scaled(8)

    Text {
        Layout.fillWidth: true
        text: TranslationManager.translate("connections.hdsReleaseNotes", "Release notes")
        color: Theme.textColor
        font.pixelSize: Theme.bodyFont.pixelSize
        font.bold: true
        Accessible.ignored: true
    }

    ScrollView {
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.scaled(160)
        clip: true

        TextArea {
            readOnly: true
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            font.pixelSize: Theme.bodyFont.pixelSize
            text: root.loading
                ? TranslationManager.translate("connections.hdsReleaseNotesLoading", "Loading release notes…")
                : (root.notes || TranslationManager.translate("connections.hdsReleaseNotesUnavailable",
                                                              "Release notes are unavailable right now."))
            color: Theme.textColor
            Accessible.role: Accessible.EditableText
            Accessible.name: TranslationManager.translate("connections.hdsReleaseNotes", "Release notes")
            Accessible.focusable: true
        }
    }
}
