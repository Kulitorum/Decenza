import QtQuick
import Decenza
import "../PillFit.js" as PillFit

// Recipes quick-switch (add-recipes). A tap toggles a pill row that pages through the
// MRU-ordered recipe list; a pill tap activates the recipe through RecipeService's single
// activation path. With zero recipes a plain tap goes straight to the Recipes page.
PresetWidgetItem {
    id: root

    presetMode: "recipes"
    iconSource: "qrc:/icons/espresso.svg"
    label: TranslationManager.translate("idle.button.recipes", "Recipes")
    hint: TranslationManager.translate("idle.accessible.recipes.hint", "Tap to toggle recipe pills. Double-tap or long-press for the recipe list.")

    property var inventoryRecipes: []
    // Set while the close-time re-request is in flight — see onInventoryReady.
    property bool _orderLiftPending: false

    readonly property var _recipePills: inventoryRecipes.map(r => HomePresetActions.recipePill(r))
    readonly property var visibleRecipes: pager.slice(inventoryRecipes)
    pager.pills: _recipePills
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    Component.onCompleted: RecipeService.requestInventory()

    Connections {
        target: RecipeService
        function onInventoryReady(recipes) {
            // Hold the open popup's order (#1673), as BeansItem does.
            const freeze = root.popup.visible && !root._orderLiftPending
            root._orderLiftPending = false
            root.inventoryRecipes = freeze ? PillFit.keepOrder(root.inventoryRecipes, recipes, "id") : recipes
            root.pager.clamp()
        }
        function onRecipesChanged() {
            RecipeService.requestInventory()
        }
    }

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.inventoryRecipes.length === 0) {
            AppShell.recipesRequested()
        } else if (root.isCompact) {
            if (!root.popup.visible && !HomePresetActions.selectPreparationMode("espresso"))
                return
            root.popup.visible ? root.popup.close() : root.popup.open()
        } else if (root.idlePage) {
            root.idlePage.togglePresetFunction("recipes")
        }
    }

    onPopupClosed: {
        _orderLiftPending = true
        RecipeService.requestInventory()
    }
    onPopupOpened: {
        var selected = visibleRecipes.find(r => r.id === MachineControlService.selectedRecipeId)
        announce(visibleRecipes.map(r => r.name), selected ? selected.name : "",
                 TranslationManager.translate("idle.accessible.recipes", "recipes"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.pager.slice(root._recipePills)
        selectedIndex: root.visibleRecipes.findIndex(r => r.id === MachineControlService.selectedRecipeId)
        pageCount: root.pager.pageCount
        pageIndex: root.pager.pageIndex
        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousRecipes", "Previous recipes")
        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextRecipes", "Next recipes")
        onPageChangeRequested: delta => root.pager.turn(delta)
        onPresetSelected: index => {
            var recipe = root.visibleRecipes[index]
            if (!recipe) return
            HomePresetActions.tapRecipe(recipe.id)
            root.popup.close()
        }
    }
}
