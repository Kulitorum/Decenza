# Tasks

## 1. Schema

- [x] 1.1 Migration per design.md (clear dangling links, backfill by kind with `sameBean`, create finished bags, guarded drop), one transaction
- [x] 1.2 Remove the three rows from `kCols` and the fields from `Recipe`; `ensureTableStatic` keeps the schema-41 shape
- [x] 1.3 `tst_dbmigration`: identity-only recipe links a finished bag; two identity-only recipes of one bean share one created bag; unmatched one wakes when a matching bag is added; a recipe with no stored drink type whose shots mostly used tea bags, or with no profile and a hot-water block, gets a tea bag; a finished same-Bean-Base-id bag wins over an open name match; a dangling link with an identity is relinked, one without is cleared; columns gone on upgraded and fresh databases

## 2. Storage

- [x] 2.1 Inventory and single reads join the bag and attach the `bag` map; `stale` is "linked bag not in inventory"
- [x] 2.2 Remove write-time bean resolution and `resolveOpenBagStatic`; the bean keys are refused; keep the unknown-`bagId` guards
- [x] 2.3 `sameBean` as one C++ helper over candidate rows, shared by `successorBagStatic` (canonical-first order kept), wake-on-restock (through the stale bag row) and the migration
- [x] 2.4 Bag delete clears `recipes.bag_id` in the same transaction; `bagRemoved` drives a recipe inventory refresh and active-cache reconcile
- [x] 2.5 Import: dedup on name + profile with the ordering in design.md, never matching a row this import already inserted or matched; legacy source rows read with an explicit select and given a bag only on insert
- [x] 2.6 Promote-from-shot (`recipepromotion.cpp`, wizard `prefillFromShot`) and `applyCommunitySuggestion` send only `bagId`
- [x] 2.7 `recipewiringcontroller`: "has a bean" is `bagId > 0`
- [x] 2.8 `tst_recipestorage`: rename shows on read; restock after renaming a finished bag; restock never crosses kind; different Bean Base ids with the same names never match; bag delete unlinks; restore after a roll does not duplicate; an archived and an active same-named recipe imported into an empty database give two recipes

## 3. Surfaces

- [x] 3.1 QML: `CommunitySuggestionsCard._prefill` (`:260-277`) sends a `bag` map describing `_recipeBagId`'s bag (which falls back to the active bag, `:44`), not the card's bean text; card bean line, thumbnail fallback, `RecipesPage` image key, `RecipeSearch.js` haystack and `recipeSortKey("coffee")`, wizard edit prefill, `previewMap` (nest as `bag`), save payload (only `bagId`), the bag-match fallback (`RecipeWizardPage.qml:2154-2158`)
- [x] 3.2 `BrowserRouteHistory._copyRecipePrefill` keeps and validates the `bag` map; test a web clone of a linked recipe
- [x] 3.3 `RecipeEditFields::keys()` loses the three keys; update every user named in design.md; the app/web service path (`validCreateFields`, `validUpdatePatch`) checks for the three keys first and returns an error naming the field and pointing to the bag tools, not the generic `invalidRequest`; test create, update, a precondition update and that diagnostic
- [x] 3.4 MCP `recipe_*`: refuse the bean keys; reads and write responses drop `bean`; `bag` gains `beanBaseId`; the `recipe_create`, `recipe_create_from_shot` and `recipe_clone` responses load the linked bag (today `recipeToJson(..., nullptr)`, `mcptools_recipes.cpp:537,737,789`) so they carry the `bag` object, tested on all three; drop `bagStale`'s identity branch; update tool descriptions and `resources/ai/tools/recipe_create.md`; bump `McpSurfaceVersion`; `tst_mcptools_write` (the three share `McpRecipeJson::createdResponse`, tested over the storage create and clone paths; `create_from_shot` enters through the create path with the field map `tst_recipepromotion` covers)
- [x] 3.5 `RecipesPage.onBagsChanged` also refreshes the recipe inventory
- [x] 3.6 `tst_recipesearch`: search and coffee sort follow a bag rename

## 4. Docs and verification

- [x] 4.1 `docs/CLAUDE_MD/RECIPES.md`: bag-link, stale, relink and transfer-dedup bullets (`:10-12`, `:23`), and that migration-created finished bags can be deleted, leaving their recipes bean-less; the `Recipe` struct comment
- [x] 4.2 Qt Creator build (QML lint gate) and full test suite
- [x] 4.3 Manual check: rename a bag that has recipes; cards, search and sort show the new name

## Workflow follow-up

- Audit with `audit-code`, then archive this change as the PR's last commit
