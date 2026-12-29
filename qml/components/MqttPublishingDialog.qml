pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Decenza

DecenzaDialog {
    id: categoriesDialog
    parent: Controls.Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.scaled(680), parent ? parent.width * 0.94 : Theme.scaled(680))
    height: Math.min(implicitHeight, parent ? parent.height * 0.94 : Theme.scaled(540))
    title: TranslationManager.translate("mqtt.categories.title", "Choose what to publish")
    required property list<string> keys
    required property list<string> defaults
    required property string selection
    required property bool canSave
    property var draft: []
    readonly property bool conflict: original !== selection
    property string original: ""
    browserUnloadDirty: draft.join(",") !== original
    onAboutToShow: {
        original = selection
        draft = original ? original.split(",") : []
        categoryScroll.contentY = 0
    }
    readonly property var labels: ({
        machine: TranslationManager.translate("mqtt.categories.machine", "Machine status"),
        temperatures: TranslationManager.translate("mqtt.categories.temperatures", "Temperatures"),
        telemetry: TranslationManager.translate("mqtt.categories.telemetry", "Live telemetry and target weight"),
        water: TranslationManager.translate("mqtt.categories.water", "Water level"),
        profiles: TranslationManager.translate("mqtt.categories.profiles", "Profiles and recipes"),
        events: TranslationManager.translate("mqtt.categories.events", "Shot events"),
        lastShot: TranslationManager.translate("mqtt.categories.lastShot", "Last shot"),
        counters: TranslationManager.translate("mqtt.categories.counters", "Shot counters"),
        battery: TranslationManager.translate("mqtt.categories.battery", "Battery diagnostics"),
        coffee: TranslationManager.translate("mqtt.categories.coffee", "Coffee and grinder"),
        brews: TranslationManager.translate("mqtt.categories.brews", "Recent brews"),
        visualizer: TranslationManager.translate("mqtt.categories.visualizer", "Visualizer links")
    })
    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
    }
    contentItem: ColumnLayout {
        spacing: Theme.scaled(8)
        Text {
            Layout.fillWidth: true
            text: categoriesDialog.conflict
                  ? TranslationManager.translate("mqtt.categories.conflict", "Publishing choices changed elsewhere. Cancel and reopen to review them.")
                  : TranslationManager.translate("mqtt.categories.help", "Unchecking a category clears its retained data when connected. Availability stays on. Command permissions stay the same.")
            wrapMode: Text.WordWrap
            color: Theme.textSecondaryColor
            font: Theme.bodyFont
        }
        Flickable {
            id: categoryScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: categoryGrid.implicitHeight
            contentHeight: categoryGrid.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Controls.ScrollIndicator.vertical: Controls.ScrollIndicator {}
            GridLayout {
                id: categoryGrid
                width: categoryScroll.width
                columns: width >= Theme.scaled(500) ? 2 : 1
                rowSpacing: 0
                Repeater {
                    model: categoriesDialog.keys
                    delegate: Controls.CheckBox {
                        id: choice
                        required property string modelData
                        objectName: "mqtt_" + modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.minimumHeight: Theme.scaled(44)
                        text: categoriesDialog.labels[modelData] ?? modelData
                        Accessible.name: text
                        font: Theme.bodyFont
                        contentItem: Text {
                            leftPadding: choice.indicator.width + choice.spacing
                            text: choice.text
                            font: choice.font
                            color: Theme.textColor
                            wrapMode: Text.WordWrap
                            verticalAlignment: Text.AlignVCenter
                            Accessible.ignored: true
                        }
                        checked: categoriesDialog.draft.indexOf(modelData) >= 0
                        onToggled: {
                            categoriesDialog.draft = categoriesDialog.keys.filter(function(key) {
                                return key === choice.modelData ? choice.checked
                                    : categoriesDialog.draft.indexOf(key) >= 0
                            })
                        }
                        onActiveFocusChanged: {
                            if (!activeFocus) return
                            if (y < categoryScroll.contentY)
                                categoryScroll.contentY = y
                            else if (y + height > categoryScroll.contentY + categoryScroll.height)
                                categoryScroll.contentY = y + height - categoryScroll.height
                        }
                    }
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: width >= Theme.scaled(520) ? 4 : 2
            AccessibleButton {
                Layout.fillWidth: true
                objectName: "mqtt.categories.all"
                text: TranslationManager.translate("mqtt.categories.all", "Select all")
                accessibleName: text
                onClicked: categoriesDialog.draft = categoriesDialog.keys.slice()
            }
            AccessibleButton {
                Layout.fillWidth: true
                objectName: "mqtt.categories.defaults"
                text: TranslationManager.translate("mqtt.categories.defaults", "Restore defaults")
                accessibleName: text
                onClicked: categoriesDialog.draft = categoriesDialog.defaults.slice()
            }
            AccessibleButton {
                Layout.fillWidth: true
                objectName: "common.cancel"
                text: TranslationManager.translate("common.cancel", "Cancel")
                accessibleName: text
                onClicked: categoriesDialog.reject()
            }
            AccessibleButton {
                Layout.fillWidth: true
                objectName: "common.save"
                text: TranslationManager.translate("common.save", "Save")
                accessibleName: text
                primary: true
                enabled: categoriesDialog.canSave && !categoriesDialog.conflict
                onClicked: categoriesDialog.accept()
            }
        }
    }
}
