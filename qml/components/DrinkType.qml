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

    // The stored type, or for a legacy row without one, what its profile and blocks make.
    function fromRecipeMap(r) {
        if (!r)
            return "espresso"
        return r.drinkType || RecipeContext.recipeDrinkType(r,
            ProfileService.profileCatalogInfoForTitle(r.profileTitle || "").beverageType || "")
    }
}
