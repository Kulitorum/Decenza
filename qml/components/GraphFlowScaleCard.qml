pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Flow scale for the flow, weight-flow and flow-goal traces.
ColumnLayout {
    id: flowScaleCard

    PreferenceWrite {
        id: graphPreferenceWrite
        domain: "graph"
        onFailed: function(message) { preferenceError.show(message) }
    }
    StatusToast { id: preferenceError; parent: Overlay.overlay; error: true }

    Layout.fillWidth: true
    spacing: Theme.scaled(2)

    GraphOptionHeader {
        label: TranslationManager.translate("graph.options.flowScale", "Flow Scale")
        description: TranslationManager.translate("graph.options.flowScaleDesc",
            "Magnify flow, weight flow and the flow goal. Pressure is unchanged.")
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.scaled(4)
        spacing: Theme.spacingSmall

        Repeater {
            model: [1, 2, 3]

            Rectangle {
                id: option
                required property int modelData

                readonly property bool isActive: graphPreferenceWrite.displayedValue("flowMultiplier",
                    SettingsPreferencesService.preferences["graph.flowMultiplier"] ?? 2) === modelData
                // Reads "1x" in every locale that uses Latin digits, and stays a single
                // string for those that do not.
                readonly property string optionLabel:
                    TranslationManager.translate("graph.options.flowScaleOption", "%1x").arg(modelData)

                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(40)
                radius: Theme.cardRadius
                color: isActive ? Theme.primaryColor : Theme.backgroundColor
                border.color: isActive ? Theme.primaryColor : Theme.borderColor
                border.width: 1

                Accessible.ignored: true

                Text {
                    anchors.centerIn: parent
                    text: option.optionLabel
                    color: option.isActive ? Theme.primaryContentColor : Theme.textColor
                    font.family: Theme.bodyFont.family
                    font.pixelSize: Theme.bodyFont.pixelSize
                    Accessible.ignored: true
                }

                AccessibleMouseArea {
                    anchors.fill: parent
                    accessibleName: option.optionLabel
                    accessibleItem: option
                    accessibleRole: Accessible.RadioButton
                    accessibleChecked: option.isActive
                    enabled: graphPreferenceWrite.ready
                    onAccessibleClicked: graphPreferenceWrite.submit("flowMultiplier", option.modelData)
                }
            }
        }
    }
}
