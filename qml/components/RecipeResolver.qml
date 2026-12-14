import QtQuick
import Decenza

// Live-resolves a recipe's identity map by id (add-recipes). A shot-linked recipe
// can only be archived, never deleted, so the row always resolves. `recipe` is ({})
// until it lands and when there is no recipe. `_resolvedId` makes only a real id
// change re-request, not every shot reassignment.
Item {
    id: resolver
    property int sourceRecipeId: -1
    property var recipe: ({})
    property int _resolvedId: -1

    onSourceRecipeIdChanged: {
        if (sourceRecipeId > 0 && sourceRecipeId !== _resolvedId) {
            _resolvedId = sourceRecipeId
            recipe = ({})
            RecipeService.requestRecipe(sourceRecipeId)
        } else if (sourceRecipeId <= 0) {
            _resolvedId = -1
            recipe = ({})
        }
    }

    Connections {
        target: RecipeService
        function onStateChanged() {
            if (RecipeService.ready && resolver.sourceRecipeId > 0)
                RecipeService.requestRecipe(resolver.sourceRecipeId)
        }
        function onRecipeReady(recipeId, r) {
            if (recipeId === resolver._resolvedId)
                resolver.recipe = r
        }
    }
}
