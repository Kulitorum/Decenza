import Decenza

// The Step Endings switch, in the live view selector and the graph options menu.
GraphOptionToggleCard {
    id: stepEndingsCard

    required property PreferenceWrite writer

    label: TranslationManager.translate("graph.options.stepEndings", "Step Endings")
    description: TranslationManager.translate("graph.options.stepEndingsDesc", "What ended each step and the shot")
    enabled: stepEndingsCard.writer.ready
    checked: stepEndingsCard.writer.displayedValue("showStepEndings",
        SettingsPreferencesService.preferences["graph.showStepEndings"] === true)
    onToggled: (enabled) => stepEndingsCard.writer.submit("showStepEndings", enabled)
}
