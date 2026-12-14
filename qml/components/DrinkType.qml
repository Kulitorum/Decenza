pragma Singleton
import QtQuick
import Decenza
import "DrinkTypeCatalog.js" as DrinkTypeCatalog

// Drink-type labels and icons (recipes-bag-links-ui-polish). Long labels ("Latte /
// Cappuccino") are only for the wizard's drink-type picker; every other surface uses short ones.
QtObject {

    function shortLabel(t) {
        return DrinkTypeCatalog.shortLabel(t, function(key, fallback) {
            return TranslationManager.translate(key, fallback)
        })
    }

    function longLabel(t) {
        return DrinkTypeCatalog.longLabel(t, function(key, fallback) {
            return TranslationManager.translate(key, fallback)
        })
    }

    function icon(t) { return DrinkTypeCatalog.icon(t) }

    // For surfaces that show more than one glyph; only Latte + Water has two.
    function icons(t) {
        if (t === "latte_hotwater")
            return ["qrc:/icons/steam.svg", "qrc:/icons/water.svg"]
        return [icon(t)]
    }

    // Fallback for legacy rows with no stored drinkType, from the milk/water blocks only;
    // the storage layer derives the full precedence on writes.
    function fromRecipeMap(r) {
        var t = (r && r.drinkType) || ""
        if (t !== "")
            return t
        var milk = false, water = false, order = ""
        // Warned, not ignored: the stale card's re-point picker chooses tea vs coffee bags on it.
        try {
            if (r && r.steamJson) milk = !!JSON.parse(r.steamJson).hasMilk
        } catch (e) { WebDebugLogger.warn("Recipes", "DrinkType", ["bad steam JSON on recipe", (r && r.name) || "?", e].map(String).join(" ")) }
        try {
            if (r && r.hotWaterJson) {
                let w = JSON.parse(r.hotWaterJson)
                water = !!w.hasWater
                order = w.order || ""
            }
        } catch (e) { WebDebugLogger.warn("Recipes", "DrinkType", ["bad hot-water JSON on recipe", (r && r.name) || "?", e].map(String).join(" ")) }
        if ((!r || !r.profileTitle || String(r.profileTitle).trim() === "") && water)
            return "tea_hotwater"
        if (milk && water)
            return "latte_hotwater"
        if (milk)
            return "latte"
        if (water)
            return order === "before" ? "long_black" : "americano"
        return "espresso"
    }
}
