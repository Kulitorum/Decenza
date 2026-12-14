pragma Singleton
import QtQuick
import Decenza // without this, Theme is undefined here

// Per-instance color override for readout widgets whose schema (layoutcatalog.cpp) includes
// "color". "default"/unset keeps the widget's own, possibly dynamic, color; a named value
// forces a static tint from the semantic chart colors, so custom themes apply.
QtObject {
    id: widgetColor

    // Display order; "default" leads as the non-destructive option.
    readonly property var choices: {
        return [
            { value: "default", label: TranslationManager.translate("layoutEditor.colorDefault", "Default") },
            { value: "white",   label: TranslationManager.translate("layoutEditor.colorWhite", "White") },
            { value: "green",   label: TranslationManager.translate("layoutEditor.colorGreen", "Green") },
            { value: "red",     label: TranslationManager.translate("layoutEditor.colorRed", "Red") },
            { value: "blue",    label: TranslationManager.translate("layoutEditor.colorBlue", "Blue") },
            { value: "orange",  label: TranslationManager.translate("layoutEditor.colorOrange", "Orange") }
        ]
    }

    // `fallback` is the widget's natural color, used for "default"/unset/unknown.
    function resolve(name, fallback) {
        switch (name) {
        case "white":  return Theme.textColor
        case "green":  return Theme.pressureColor
        case "red":    return Theme.temperatureColor
        case "blue":   return Theme.flowColor
        case "orange": return Theme.warningColor
        default:       return fallback
        }
    }

    function isOverride(name) {
        switch (name) {
        case "white": case "green": case "red": case "blue": case "orange": return true
        default: return false
        }
    }

    // "default" has no fixed color, so its swatch is a neutral dot.
    function swatch(name) {
        return name === "default" ? Theme.textSecondaryColor
                                  : resolve(name, Theme.textSecondaryColor)
    }
}
