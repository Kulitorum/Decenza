import Decenza

// The Step Endings switch, in the live view selector and the graph options menu.
GraphPreferenceToggleCard {
    preference: "showStepEndings"
    label: TranslationManager.translate("graph.options.stepEndings", "Step Endings")
    description: TranslationManager.translate("graph.options.stepEndingsDesc", "What ended each step and the shot")
}
