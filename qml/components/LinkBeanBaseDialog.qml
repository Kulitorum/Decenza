import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// "Link to Bean Base" for a SINGLE shot: pick the canonical coffee and hand it
// back; the caller writes only that shot's bean-base snapshot. Unlike
// ChangeBeansDialog it creates no bag and never touches the active bag.
DecenzaDialog {
    id: root
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.scaled(520), parent ? parent.width * 0.95 : Theme.scaled(520))
    modal: true
    closePolicy: Dialog.CloseOnEscape
    padding: 0

    // Roaster + coffee, prefilled and searched on open.
    property string seedQuery: ""

    // `entry` has Bean Base blob-shaped keys.
    signal entryPicked(var entry)

    function openWith(query) {
        root.seedQuery = query
        root.open()
    }

    onOpened: {
        linkBar.prefillAndSearch(root.seedQuery)
    }

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    contentItem: KeyboardAwareContainer {
        id: keyboardContainer
        inOverlay: true
        implicitWidth: root.width
        implicitHeight: mainColumn.implicitHeight
        textFields: [linkBar.textField]

        ColumnLayout {
            id: mainColumn
            width: keyboardContainer.width
            spacing: Theme.scaled(14)

            Accessible.role: Accessible.Dialog
            Accessible.name: trLinkTitle.text

            // Header: title + Cancel
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(16)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(12)
                spacing: Theme.scaled(8)

                Tr {
                    id: trLinkTitle
                    Layout.fillWidth: true
                    key: "beanbase.link.title"
                    fallback: "Link to Bean Base"
                    font: Theme.titleFont
                    color: Theme.textColor
                    Accessible.ignored: true  // announced via the dialog name
                }

                HideKeyboardButton {
                    Layout.alignment: Qt.AlignVCenter
                }

                AccessibleButton {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredHeight: Theme.scaled(38)
                    leftPadding: Theme.scaled(14)
                    rightPadding: Theme.scaled(14)
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: root.close()
                }
            }

            // Subtitle: states that no bag is created.
            Tr {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                key: "beanbase.link.subtitle"
                fallback: "Attach the coffee's Bean Base record to this shot. Only this shot is updated — no bag is created."
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
                Accessible.ignored: true
            }

            BeanBaseSearchBar {
                id: linkBar
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)
                onEntrySelected: function(entry) {
                    root.entryPicked(entry)
                    root.close()
                }
            }
        }
    }
}
