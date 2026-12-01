# Proposal

## Why

A recipe stores its bag as `bag_id` and also keeps its own copy of the bean identity (`beanbase_id`, `roaster_name`, `coffee_name`). Nothing updates that copy after the link is made, so renaming a bag leaves every recipe card showing the old name while the recipe still points at the renamed bag ([#1971](https://github.com/Kulitorum/Decenza/issues/1971)), and restock relinking matches on the stale copy. Equipment already works the way recipes should: the recipe stores only `equipment_id`.

## What Changes

- A recipe stores only `bag_id` for its bean. The three copied columns are removed by a migration.
- Every surface showing, searching, sorting or matching a recipe's bean reads the linked bag: cards, idle pills, recipe search and sort, MCP and web reads (the MCP `bag` object gains `beanBaseId`; the `bean` object goes).
- **Recipe writes name a bean only by `bagId`.** MCP, web and app recipe writes that name `beanBaseId`/`roasterName`/`coffeeName` are refused with a pointer to the bag tools. **BREAKING** for MCP clients that created a recipe by naming a bean in one step; they now pick or create a bag first.
- Recipe import treats a recipe as present when one with the same name and profile exists. A backup restored after renames or rolls does not duplicate recipes; two devices' same-named recipes on the same profile merge into one.
- Roll-on-finish and wake-on-restock share one "same bean" rule. It now requires the same bag kind, and two bags with different Bean Base ids never match by name (today they can); both narrow current behaviour.
- The migration links identity-only recipes to a bag of their kind (tea or coffee, from the drink type, derived when not stored), creating a finished bag when none matches, and clears links to deleted bags.
- Deleting a bag unlinks its recipes; a bag change refreshes recipe views.
- Recipe display names are untouched.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `recipe-model`: the bag link is the only bean data; writes name a bean only by bag; the migration and import rules.
- `recipe-bag-lifecycle`: roll-on-finish and restock share `sameBean` (with kind); deleting a bag unlinks its recipes.
- `coffee-bag-model`: the active bag's successor uses `sameBean`.
- `recipe-list-organization`: recipe search matches the linked bag's roaster and coffee.

## Impact

- `src/history/recipestorage.{h,cpp}`: `Recipe` and `kCols`, the inventory and single reads (join the bag), import dedup, restock matching, removal of write-time bean resolution.
- `src/history/coffeebagstorage.cpp`: `sameBean` shared with `successorBagStatic`; bag delete clears recipe links.
- `src/history/shothistorystorage.cpp`: the migration.
- `src/core/recipeeditfields.h` and its users (`recipeservicesource.cpp`, `recipeservice.cpp`, `recipestorage.cpp:773`); `recipepromotion.cpp`; `recipewiringcontroller.cpp`; `maincontroller.cpp` (`applyCommunitySuggestion`).
- `src/mcp/mcptools_recipes.cpp`, `resources/ai/tools/recipe_create.md`; `McpSurfaceVersion` bump.
- QML: `RecipeCardText.js`, `RecipeDrinkCard.qml`, `RecipeSearch.js`, `RecipesPage.qml`, `RecipeWizardPage.qml`, `BrowserRouteHistory.js`.
- Tests: `tst_recipestorage`, `tst_recipesearch`, `tst_mcptools_write`, `tst_recipepromotion`, `tst_recipewiringcontroller`, `tst_recipeservicesource`, `tst_dbmigration`.
- Docs: `docs/CLAUDE_MD/RECIPES.md`. No manual change: the manual never described the copy.
