pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// The settings search index reads the title and keywords where the card is placed.
SettingsCard {
    id: card

    readonly property var lights: write.snapshot

    signal failed(string message)

    spacing: Theme.scaled(8)

    MachineFeatureWrite {
        id: write
        feature: "lights"
        onFailed: message => card.failed(message)
    }

    Repeater {
        model: [
            { light: "frontAwake", heading: TranslationManager.translate("lights.awake", "While awake"),
              shortLabel: TranslationManager.translate("lights.front", "Front light"),
              label: TranslationManager.translate("lights.frontAwake", "Front light colour while awake") },
            { light: "rearAwake", heading: "",
              shortLabel: TranslationManager.translate("lights.rear", "Rear light"),
              label: TranslationManager.translate("lights.rearAwake", "Rear light colour while awake") },
            { light: "frontAsleep", heading: TranslationManager.translate("lights.asleep", "While asleep"),
              shortLabel: TranslationManager.translate("lights.front", "Front light"),
              label: TranslationManager.translate("lights.frontAsleep", "Front light colour while asleep") },
            { light: "rearAsleep", heading: "",
              shortLabel: TranslationManager.translate("lights.rear", "Rear light"),
              label: TranslationManager.translate("lights.rearAsleep", "Rear light colour while asleep") }
        ]

        ColumnLayout {
            id: row

            required property var modelData

            Layout.fillWidth: true
            visible: card.lights.known === true
            spacing: Theme.scaled(4)

            Text {
                Layout.fillWidth: true
                visible: text.length > 0
                text: row.modelData.heading
                color: Theme.textColor
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.scaled(14)
                font.bold: true
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.Heading
                Accessible.name: text
            }

            ColorSwatch {
                Layout.fillWidth: true
                enabled: write.ready
                displayName: row.modelData.shortLabel
                showHex: false
                colorValue: card.lights[row.modelData.light] ?? "transparent"
                // The visible name needs its heading.
                Accessible.name: row.modelData.label
                onClicked: picker.choose(row.modelData.light, row.modelData.label, colorValue)
            }
        }
    }

    Text {
        Layout.fillWidth: true
        visible: card.lights.known !== true
        text: TranslationManager.translate("lights.unknown", "The machine's colours are unknown: it has not reported all four.")
        color: Theme.warningColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(14)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    AccessibleButton {
        visible: card.lights.known !== true
        enabled: write.ready
        text: TranslationManager.translate("lights.readAgain", "Read again")
        accessibleName: TranslationManager.translate("lights.readAgain.accessible", "Read the light colours again")
        onClicked: write.submit("read", {})
    }

    Text {
        Layout.fillWidth: true
        text: TranslationManager.translate("lights.switchFollows", "The switch on the front takes the front light's colour.")
        color: Theme.textSecondaryColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(12)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    DecenzaDialog {
        id: picker

        property string light: ""
        property string label: ""
        property color savedColor: "transparent"

        function choose(name: string, title: string, saved: color): void {
            light = name
            label = title
            savedColor = saved
            open()
        }

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(420), parent ? parent.width * 0.95 : Theme.scaled(420))
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        padding: Theme.spacingLarge

        onOpened: {
            editor.setColor(savedColor)
            saveButton.forceActiveFocus()
        }
        // Also after a save: the lights go back to the saved colours for the machine's state.
        onClosed: MachineFeaturesService.execute("lights", "endPreview")

        background: Rectangle {
            color: Theme.dialogBackgroundColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMedium

            Text {
                Layout.fillWidth: true
                text: picker.label
                color: Theme.textColor
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.scaled(18)
                font.bold: true
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.Heading
                Accessible.name: text
            }

            ColorEditor {
                id: editor
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(140)
                // At the end of a drag, not during it: older firmware may save every colour shown.
                onColorCommitted: value => MachineFeaturesService.execute("lights", "preview",
                    { light: picker.light, color: Theme.colorToHex(value) })
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                AccessibleButton {
                    id: cancelButton
                    Layout.fillWidth: true
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    KeyNavigation.tab: saveButton
                    KeyNavigation.backtab: saveButton
                    onClicked: picker.close()
                }

                AccessibleButton {
                    id: saveButton
                    Layout.fillWidth: true
                    primary: true
                    enabled: write.ready
                    text: TranslationManager.translate("common.button.save", "Save")
                    accessibleName: TranslationManager.translate("lights.save.accessible", "Save this colour")
                    KeyNavigation.tab: cancelButton
                    KeyNavigation.backtab: cancelButton
                    onClicked: {
                        write.submit("save", { light: picker.light, color: Theme.colorToHex(editor.color) })
                        picker.close()
                    }
                }
            }
        }
    }
}
