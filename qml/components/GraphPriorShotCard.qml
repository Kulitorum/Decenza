import QtQuick
import QtQuick.Layouts
import Decenza

// Which earlier shot the live graph draws behind the running one, in the live view selector
// and the Extraction View settings card.
ColumnLayout {
    id: card

    required property PreferenceWrite writer
    // GraphPreferences::priorShotChoices(), in the order of the dropdown's model.
    readonly property list<string> choices: ["off", "best", "previous"]

    Layout.fillWidth: true
    spacing: Theme.scaled(6)

    GraphOptionHeader {
        id: header
        label: TranslationManager.translate("graph.options.priorShot", "Earlier Shot")
        description: TranslationManager.translate("graph.options.priorShotDesc",
            "Draw an earlier shot behind the live curves.")
    }

    StyledComboBox {
        Layout.fillWidth: true
        accessibleLabel: header.label
        enabled: card.writer.ready
        model: [TranslationManager.translate("common.off", "Off"),
                TranslationManager.translate("graph.options.bestPriorShot", "Best Prior Shot"),
                TranslationManager.translate("graph.options.previousShot", "Previous Shot")]
        currentIndex: Math.max(0, card.choices.indexOf(card.writer.displayedValue("priorShot",
            SettingsPreferencesService.preferences["graph.priorShot"])))
        onActivated: (index) => card.writer.submit("priorShot", card.choices[index])
    }
}
