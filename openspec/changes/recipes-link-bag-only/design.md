# Design

## Context

`recipes` has `bag_id` plus `beanbase_id`, `roaster_name`, `coffee_name` (`kCols` in `recipestorage.cpp`). Activation and the stale state already read the bag through `bag_id`. The copies are read by the card bean line (`RecipeCardText.beanLine` → `BagName.fullName(recipe)`), the thumbnail fallback, `RecipeSearch.js`, the MCP `bean` object, the wizard's edit prefill, `recipewiringcontroller`'s "has a bean" test, restock relinking (`recipestorage.cpp:1813`), import dedup (`:1986`), and `resolveOpenBagStatic`. They are written by save-time normalisation (`:684`, `:865`) and promote-from-shot.

Equipment is the model to copy: `recipes.equipment_id` only, with recipes repointed when a package forks (`equipmentstorage.cpp:1908`).

## Goals / Non-Goals

**Goals:** one bean source for a recipe (its bag); no stored copy that can drift; no visible change for recipes whose bag was never renamed.

**Non-Goals:** versioned bags and removing the bean copies on shots (a separate change); renaming recipes when their bag is renamed.

## Decisions

**Drop the columns rather than leave them unused.** SQLite 3.54.1 (bundled with Qt) supports `ALTER TABLE … DROP COLUMN`, and no index or view references the three columns (the only recipe index is `idx_recipes_inventory(archived, last_used)`). A column left in place gets read again by the next person who sees it; the `yield_g` precedent was a column whose meaning changed, not a copy of another table. The migration runs after the backfill, in one transaction with the version stamp. `kCols` loses the three rows, so no reader or writer can name them, even though `ensureTableStatic` still creates them for the schema-41 baseline.

**Reads carry the bag, not bean fields.** `Recipe` loses `beanBaseId`/`roasterName`/`coffeeName`. The inventory and single-recipe reads `LEFT JOIN coffee_bags` on `bag_id` and attach a `bag` map (`id`, `roasterName`, `coffeeName`, `beanBaseId`, `inInventory`), absent when there is no bag row. QML reads `recipe.bag.*`; `BagName.fullName(recipe.bag)` already accepts a bag map. Alternative considered: keep the flat keys on the read map, filled from the join. Rejected: it keeps names that look like recipe-owned fields, which is how the copy was mistaken for live data in the first place.

**"Has a bean" is `bagId > 0`.** Stale becomes "linked bag not in inventory"; the identity-without-bag branch of `stale` is deleted.

**One resolver.** `resolveBagForIdentityStatic(identity, kind, openOnly)` replaces `resolveOpenBagStatic`: canonical id, else case-insensitive roaster + coffee; only bags of `kind`; open before finished unless `openOnly`; then `last_used DESC, id DESC`. The write path, the migration, import and wake-on-restock all call it, so the matching rule exists once.

**Bean inputs on writes are resolved, never stored.** `recipeeditfields.h` keeps `beanBaseId`/`roasterName`/`coffeeName` as accepted input keys for MCP and web. When a create has them and no `bagId`, the resolver picks an open bag of the recipe's kind, and the keys are removed before the column mapping; no open bag → no link, reported in the response. An update merges the given keys over its current bag's identity before resolving, and when nothing resolves it keeps the existing link and says so, so a partial edit such as a coffee-name typo never unlinks a recipe. A write with both `bagId` and bean keys uses `bagId` and ignores the bean keys.

**Restock matching goes through the old bag row.** A stale recipe's linked bag row still exists (finished bags are kept), so wake-on-restock selects `recipes JOIN coffee_bags old ON old.id = recipes.bag_id WHERE old.in_inventory = 0` and compares `old`'s identity with the restocked bag. Roll-on-finish already compares bag to bag and is unchanged.

**Bag delete clears links in the same write.** `requestDeleteBagImpl` runs `UPDATE recipes SET bag_id = NULL WHERE bag_id = :id` before the delete, in one transaction. Today such a recipe keeps a dangling id and falls back to its copy; without the copy, clearing is the honest state.

**Import.** Dedup identity becomes case-insensitive name + profile title + archived flag + the bean identity (roaster + coffee) of each side's bag, read through the bag. Not the raw `bag_id`: a destination recipe moves between bags (roll-on-finish, wake-on-restock, re-point), so a backup restored after a roll would duplicate it. Active names are unique (`recipestorage.cpp:693,919,1067`), so two same-named recipes on two bags of one bean differ by the archived flag; two archived ones merge, as today. A source database from before this change still has the three columns: the importer reads them with an explicit trailing select when present (as `srcHasLegacyTemp` does, `recipestorage.cpp:1940-1948`), and a row with no mapped bag but a stored identity resolves a destination bag of its kind, creating a finished one when none matches, exactly as the migration does.

**Promote-from-shot links `shots.bag_id`.** No identity copy; a shot with no bag promotes a bean-less recipe. Both promote paths (`recipepromotion.cpp:51-54` and the wizard's `prefillFromShot`, `RecipeWizardPage.qml:838-846`) stop sending the shot's bean keys, which would otherwise resolve to some open bag.

**MCP.** Reads and write responses drop the `bean` object; write responses (`mcptools_recipes.cpp:537,737,789`) also build the `bag` object and report a named bean that matched no bag, and the existing `bag` display object (`mcptools_recipes.cpp:156-162`, today roaster, coffee, roast date and status) gains `beanBaseId`, which until now only `bean` carried (`:117-122`). One object, not a flat second copy. `bagStale`'s identity-only branch (`:169-175`) goes, since a recipe without a bag has no bean. The `beanBaseId`/`roasterName`/`coffeeName` input descriptions say "names a bean; resolved to its open bag". The input descriptions change, so `McpSurfaceVersion` is bumped.

## Risks / Trade-offs

- [A recipe with a copied identity and no matching bag] → Today the restock query includes `bag_id IS NULL` recipes with an identity (`recipestorage.cpp:1788-1801`), so a later matching bag wakes them. The migration keeps that by creating a finished bag with the identity; the recipe stays stale and wake-on-restock matches it through that bag.
- [Two bags share an identity, so the backfill must pick one] → Open before finished, then `last_used DESC, id DESC`, the order `resolveOpenBagStatic` uses (`recipestorage.cpp:1600`). The user can re-point from the card.
- [A third-party client still sends bean fields expecting them stored] → They are resolved to a bag instead; the read shows the bag. MCP clients reload schemas on each connection.

## Migration Plan

Next free migration in `ShotHistoryStorage::runMigrations()` (55 at time of writing): (1) for each recipe with `bag_id IS NULL` (or pointing at a missing row) and a non-empty identity, clear a `bag_id` naming a deleted bag; set `bag_id` to a matching bag of the recipe's kind, derived from its drink type (`tea`/`tea_hotwater` → tea, else coffee; bag kind is immutable, `coffee-bag-model`) (canonical id first, then case-insensitive roaster + coffee; open before finished; then `last_used DESC, id DESC`), creating a finished bag of that kind and identity when none matches; (2) drop the three columns, each guarded by `columnPresent` (precedent: the `coffee_bags` grinder-column drop, `shothistorystorage.cpp:804-817`); (3) stamp the version. One transaction; failure leaves the previous version and retries next launch.

A fresh install runs `RecipeStorage::ensureTableStatic` inside the schema-41 baseline (`shothistorystorage.cpp:492`) and then the whole chain, and `tests/data/db/schema41.db`'s `recipes` table carries the three columns. So `ensureTableStatic` keeps creating them (it is the schema-41 shape the equivalence test holds), and the guarded drop removes them on every path.
