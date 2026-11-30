# Tasks

## 1. Schema

- [ ] 1.1 Add the next migration: backfill `bag_id` for identity-only recipes, matching only bags of the recipe's kind (`tea`/`tea_hotwater` → tea, else coffee) and creating with that kind (canonical id, then case-insensitive roaster + coffee; open before finished; `last_used DESC, id DESC`), creating a finished bag when none matches; drop `beanbase_id`/`roaster_name`/`coffee_name` guarded by `columnPresent`; stamp; one transaction
- [ ] 1.2 Remove the three rows from `kCols` and the fields from `Recipe`; leave `ensureTableStatic` creating the schema-41 shape
- [ ] 1.3 `tst_dbmigration`: identity-only recipe links a finished bag; unmatched one gets a created finished bag and wakes when a matching bag is added; a tea recipe never links a coffee bag; linked recipe unchanged; columns gone on an upgraded and on a fresh database

## 2. Storage

- [ ] 2.1 Inventory and single-recipe reads join `coffee_bags` and attach the `bag` map; `stale` is "linked bag not in inventory" only
- [ ] 2.2 Save-time normalisation: bean input keys resolve to an open bag's id and are stripped; `resolveOpenBagStatic` takes an identity
- [ ] 2.3 Wake-on-restock matches through the stale recipe's own bag row
- [ ] 2.4 Bag delete clears `recipes.bag_id` in the same transaction; after commit, emit `RecipeStorage::recipesChanged` and reconcile the active-recipe cache when its bag was the deleted one
- [ ] 2.5 Import: dedup on name + profile + remapped `bag_id` (two recipes on different bags of one bean both import; a repeat import stays idempotent); a pre-change source row with identity and no mapped bag resolves a destination bag of the recipe's kind by identity
- [ ] 2.6 Promote-from-shot links `shots.bag_id`
- [ ] 2.7 `recipewiringcontroller`: "has a bean" is `bagId > 0`
- [ ] 2.8 `tst_recipestorage`: rename shows on read; restock after renaming a finished bag wakes its recipe; deleting a bag unlinks; bean inputs resolve and are not stored

## 3. Surfaces

- [ ] 3.1 QML: `RecipeCardText.beanLine`, `RecipeDrinkCard` thumbnail fallback, `RecipesPage` image key, `RecipeSearch.js` search haystack and `recipeSortKey("coffee")` (`RecipeSearch.js:37`), and `RecipeWizardPage` edit prefill read `recipe.bag`
- [ ] 3.2 `tst_recipesearch`: search and the coffee sort follow a bag rename
- [ ] 3.6 A bag change refreshes recipe views: `RecipesPage.onBagsChanged` (`qml/pages/RecipesPage.qml:190`, today `BagService.requestInventory()` only) also requests the recipe inventory, so a rename from MCP, web or another page shows on resident cards, search and sort
- [ ] 3.3 MCP `recipe_*`: remove the `bean` object and add `beanBaseId` to the `bag` object (`mcptools_recipes.cpp:156-162`), asserted in the MCP tests; input descriptions say the bean resolves to a bag; bump `McpSurfaceVersion` if the surface fingerprint moves; update `tst_mcptools_write`
- [ ] 3.5 Split `RecipeEditFields::keys()` into the editable fields and the optional bean inputs (`beanBaseId`/`roasterName`/`coffeeName`), so `validCreateFields` (`src/remote/recipeservicesource.cpp:40-53`, which requires every key) stops requiring them; cover it in its tests. Then stop sending bean keys alongside a `bagId`: the wizard's save payload (`RecipeWizardPage.qml:972-974`) and `applyCommunitySuggestion` when it has a bag (`maincontroller.cpp:1532-1534`); the wizard's `previewMap` (`:445-447`), which feeds the summary card, nests them as a `bag` map so the card's `recipe.bag` reads still show the bean
- [ ] 3.4 Web recipe pages (shared QML in Wasm): confirm the card and search read the same `bag` map through the remote recipe service

## 4. Docs and verification

- [ ] 4.1 `docs/CLAUDE_MD/RECIPES.md`: rewrite the bag-link bullet (no bean identity on the recipe) and the stale and relink bullets that cite it; fix the `Recipe` struct comment
- [ ] 4.2 Build in Qt Creator (QML lint gate included) and run the full test suite
- [ ] 4.3 Manual check: rename a bag that has recipes; the cards and search show the new name

## Workflow follow-up

- Audit with `audit-code`, then archive this change as the PR's last commit
