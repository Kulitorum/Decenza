# Proposal

## Why

A recipe stores its bag as `bag_id` and also keeps its own copy of the bean identity (`beanbase_id`, `roaster_name`, `coffee_name`). Nothing updates that copy after the link is made, so renaming a bag leaves every recipe card showing the old name while the recipe still points at the renamed bag ([#1971](https://github.com/Kulitorum/Decenza/issues/1971)). Restock relinking also matches on the stale copy, so a renamed bag stops matching its own recipes. Equipment already works the way recipes should: the recipe stores only `equipment_id` and follows the package.

## What Changes

- A recipe stores only `bag_id` for its bean. The `beanbase_id`, `roaster_name` and `coffee_name` columns are removed from `recipes` by a migration.
- Every surface that showed or matched a recipe's bean reads the linked bag instead: recipe cards, idle pills, recipe search, the MCP and web recipe reads, and the duplicate check on import.
- A recipe has a bean exactly when it has a bag link. A recipe with no bag is bean-less and never stale.
- Wake-on-restock matches the restocked bag against the identity of each stale recipe's own (finished) bag row, not a copy.
- Deleting a bag clears `bag_id` on recipes linked to it, in the same write. A bag can only be deleted while it has no shots.
- MCP and web recipe writes still accept `beanBaseId`/`roasterName`/`coffeeName` as a way to name a bean: they resolve to an open bag's id at save time and are not stored. Reads return the bean only through the existing `bag` object, which gains `beanBaseId`; the separate MCP `bean` object is removed.
- Promote-from-shot links the shot's own `bag_id`.
- The migration first links any recipe that has a copied identity but no bag to a bag of that identity (open first, else finished, most recently used first). When none exists it creates a finished bag with that identity, so the recipe stays stale and the next matching bag wakes it. Then it drops the columns.
- Recipe display names are untouched: a name is user text, not bag data.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `recipe-model`: "Recipes link a specific bag" no longer keeps a bean identity on the recipe; the bag link is the only bean data.
- `recipe-bag-lifecycle`: wake-on-restock matches on the stale recipe's linked bag row, and a deleted bag unlinks its recipes.
- `recipe-list-organization`: recipe search matches the linked bag's roaster and coffee.

## Impact

- `src/history/recipestorage.{h,cpp}`: `Recipe` struct and `kCols`, inventory query (join the bag), save-time normalisation, `resolveOpenBagStatic`, restock relink matching, import dedup.
- `src/history/coffeebagstorage.cpp`: bag delete clears recipe links.
- `src/history/shothistorystorage.cpp`: new migration (backfill links, drop three columns).
- `src/history/recipepromotion.cpp`, `src/controllers/recipewiringcontroller.cpp`, `src/core/recipeeditfields.h`.
- `src/mcp/mcptools_recipes.cpp`: reads drop the `bean` object (the `bag` object carries the bean); write inputs resolve to a bag; `McpSurfaceVersion` bump if the schema text changes.
- QML: `RecipeCardText.js`, `RecipeDrinkCard.qml`, `RecipeSearch.js`, `RecipesPage.qml`, `RecipeWizardPage.qml` (prefill from the bag, not the recipe).
- Tests: `tst_recipestorage`, `tst_recipesearch`, `tst_mcptools_write`, `tst_recipepromotion`, `tst_recipewiringcontroller`, `tst_recipeservicesource`, `tst_dbmigration`.
- Docs: `docs/CLAUDE_MD/RECIPES.md` (the bag-link bullet). No user-manual change: the manual never described the copy.
