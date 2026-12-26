import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Graph display options shared by the shot detail, review and comparison pages.
DecenzaDialog {
    id: optionsDialog

    PreferenceWrite {
        id: graphPreferenceWrite
        domain: "graph"
        onFailed: function(message) { preferenceError.show(message) }
    }
    StatusToast { id: preferenceError; parent: Overlay.overlay; error: true }

    title: TranslationManager.translate("graph.options.title", "Graph Options")
    modal: true
    anchors.centerIn: parent
    // parent (Overlay.overlay, from GraphOptionsButton) is null until the button is in a window.
    width: parent ? Math.min(parent.width * 0.85, Theme.scaled(360)) : Theme.scaled(360)
    padding: 0

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    header: null
    footer: null

    contentItem: ColumnLayout {
        spacing: Theme.spacingSmall

        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.spacingMedium
            text: optionsDialog.title
            color: Theme.textColor
            font: Theme.subtitleFont
            Accessible.ignored: true  // Dialog.title announces it
        }

        GraphOptionToggleCard {
            SettingsSearch.route: "graphOptions"
            SettingsSearch.title: TranslationManager.translate("espresso.viewSelector.advancedCurves", "Advanced Curves")
            SettingsSearch.keywords: ["graph", "chart", "curves", "resistance", "conductance"]
            Layout.leftMargin: Theme.spacingMedium
            Layout.rightMargin: Theme.spacingMedium
            label: TranslationManager.translate("espresso.viewSelector.advancedCurves", "Advanced Curves")
            description: TranslationManager.translate("espresso.viewSelector.advancedCurvesDesc",
                                                      "Resistance, Conductance, Darcy R, Mix temp")
            enabled: graphPreferenceWrite.ready
            checked: graphPreferenceWrite.displayedValue("advancedMode",
                SettingsPreferencesService.preferences["graph.advancedMode"] === true)
            onToggled: (enabled) => graphPreferenceWrite.submit("advancedMode", enabled)
        }

        GraphStepEndingsCard {
            SettingsSearch.route: "graphOptions"
            SettingsSearch.title: TranslationManager.translate("graph.options.stepEndings", "Step Endings")
            SettingsSearch.keywords: ["graph", "chart", "step", "phase", "frame", "exit", "pressure", "flow", "weight", "time"]
            Layout.leftMargin: Theme.spacingMedium
            Layout.rightMargin: Theme.spacingMedium
            Layout.topMargin: Theme.spacingSmall
            writer: graphPreferenceWrite
        }

        GraphFlowScaleCard {
            SettingsSearch.route: "graphOptions"
            SettingsSearch.title: TranslationManager.translate("graph.options.flowScale", "Flow Scale")
            SettingsSearch.keywords: ["graph", "chart", "flow", "scale", "magnify"]
            Layout.leftMargin: Theme.spacingMedium
            Layout.rightMargin: Theme.spacingMedium
            Layout.topMargin: Theme.spacingSmall
            Layout.bottomMargin: Theme.spacingMedium
        }
    }
}
