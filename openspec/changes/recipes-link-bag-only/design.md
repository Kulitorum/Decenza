# Design

Rules are in the specs. This records the decisions behind them.

## Context

`recipes` has `bag_id` plus `beanbase_id`, `roaster_name`, `coffee_name` (`kCols` in `recipestorage.cpp`). Activation and the stale state already read the bag through `bag_id`. The copies are read by the card bean line, thumbnail fallback, search and coffee sort (`RecipeSearch.js:25,37`), the MCP `bean` object, wizard prefill, the "has a bean" test (`recipewiringcontroller.cpp:181-183`), restock relinking (`recipestorage.cpp:1813-1825`), import dedup (`:1955-1968`) and `resolveOpenBagStatic`. They are written by save-time normalisation (`:684`, `:865`), promote-from-shot and `applyCommunitySuggestion`.

## Decisions

**Drop the columns.** `kCols` loses the three rows so no reader or writer can name them. `RecipeStorage::ensureTableStatic` keeps creating them because it is part of the schema-41 baseline (`shothistorystorage.cpp:492`; `tests/data/db/schema41.db` holds them); the migration drops them guarded by `columnPresent` (migration 52's pattern, `:804-817`).

**Reads carry the bag.** The inventory and single reads `LEFT JOIN coffee_bags` and attach a `bag` map (`id`, `roasterName`, `coffeeName`, `beanBaseId`, `inInventory`). QML reads `recipe.bag.*`. Rejected: flat keys filled from the join, which look recipe-owned, the confusion behind #1971.

**Writes name a bean only by bag.** The three keys leave `RecipeEditFields::keys()`; every user of that list follows (`validCreateFields`, `validUpdatePatch`, `normalizeEditableSnapshot` in `recipeservicesource.cpp`; `projectSnapshot`/`hasExactSnapshot` in `recipeeditfields.h`; `Recipe::editableSnapshot`; `RecipeService::editableSnapshot`; the `expectedEditable` check at `recipestorage.cpp:775`). Refusing the keys, rather than ignoring them, stops an old client silently getting a bean-less recipe. The guards that drop an unknown `bagId` on create and update (`recipestorage.cpp:686-690,870-880`) stay. This removes write-time bean→bag resolution, which two audits found ambiguous (partial updates, stale canonical ids). MCP clients use `bag action=list` or `bag action=create` first; the tool descriptions and `resources/ai/tools/recipe_create.md` say so.

**One "same bean" rule.** `sameBean(a, b)`: same kind, and equal Bean Base id when both have one, else case-insensitive roaster + coffee (the documented roll-on-finish rule; different Bean Base ids never match by name). It is one C++ helper evaluated over candidate rows on every path (successor, restock, migration), so SQL `LOWER()`'s ASCII-only folding never makes paths disagree (`recipestorage.cpp:1362-1363`); successor candidates keep today's canonical-first order (`coffeebagstorage.cpp:1133-1156`). Roll-on-finish (`successorBagStatic`) and wake-on-restock both use it, and #2285 reuses it; today the two paths use different SQL and neither checks kind. Restock asks "does the stale recipe's own bag hold the same bean as the restocked bag", joining through the stale bag row (finished rows are kept).

**Import dedup on name + profile.** Active names are unique on create, rename and clone (`recipestorage.cpp:693,919,1067`), so a backup of the same device matches its recipes whatever happened to bags since. Matching orders by same archived state, then active, then highest id, replacing the current `LIMIT 1` with no order (`:1975-1993`, `LIMIT 1` at `:1988`), and never matches a row this import inserted (the query runs against `destDb`, which includes them), so a source holding an archived and an active recipe of one name keeps both. Known limits, as today: a recipe renamed or moved to another profile since the backup is inserted again; two devices' same-named recipes on the same profile merge (shots keep their own bags; the recipe's card counts and name then cover both). A legacy source row's bag is resolved only on the insert branch, so a matched row never leaves an orphan bag; legacy columns are read with an explicit trailing select when present (the `srcHasLegacyTemp` pattern, `:1940-1948`).

**Promote-from-shot links `shots.bag_id`.** `recipepromotion.cpp:51-54` and the wizard's `prefillFromShot` (`RecipeWizardPage.qml:838-846`) stop sending bean keys; a shot with no bag gives a bean-less recipe. `applyCommunitySuggestion` with no card bag and no active bag likewise gives a bean-less recipe that is still named after the coffee.

**Kind.** The migration and legacy import use tea when the recipe's stored drink type is `tea` or `tea_hotwater`. With none stored they cannot derive one from an installed profile, since no profile catalog exists on that thread (`recipestorage.cpp:945-947`), so they take the kind of the bags the recipe's shots used, then the embedded `profile_json`'s beverage type, else coffee.

**Bag delete unlinks.** `requestDeleteBagImpl` clears `recipes.bag_id` before the delete in one transaction; `MainController` connects `CoffeeBagStorage::bagDeleted` to a recipe inventory refresh and the active-recipe cache reconcile. Bags the migration creates are finished with no shots, so they can be deleted; that leaves their recipes bean-less, which RECIPES.md notes.

**Views follow bag changes.** `RecipesPage.onBagsChanged` (`:190`) also requests the recipe inventory. The browser clone path's sanitizer (`BrowserRouteHistory._copyRecipePrefill`) keeps the nested `bag` map, and the wizard's `previewMap` nests its bean as `bag`.

**MCP.** Reads and write responses drop `bean`; the `bag` object gains `beanBaseId`; `bagStale`'s identity branch (`mcptools_recipes.cpp:168-174`) goes; `McpSurfaceVersion` is bumped.

## Migration Plan

Next free migration (55 at time of writing), one transaction: treat `bag_id` naming a deleted bag as no bag; for each recipe with no bag and a stored identity, link a bag of its kind for which `sameBean` holds (open before finished, then `last_used DESC, id DESC`), creating a finished bag of that kind and identity when none does, so wake-on-restock can still find it; clear any remaining dangling `bag_id` (no identity to link by); drop the three columns guarded by `columnPresent`; stamp the version.
