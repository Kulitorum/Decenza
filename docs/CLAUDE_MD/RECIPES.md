# Recipes

Start with [RecipeEditFields](../../src/core/recipeeditfields.h) for editable fields
and [RecipeStorage](../../src/history/recipestorage.h) for persistence. Native,
Wasm and [MCP](../../src/mcp/mcptools_recipes.cpp) use the same
[host service](../../src/remote/recipeservicesource.cpp).

## Activation

1. `MainController::activateRecipe` requests the recipe and linked bag together.
   Resolve the profile by exact trimmed title, then its saved JSON. A missing
   title on a card can still have a usable snapshot. Report a load failure
   before changing the remaining setup.
2. Apply the linked bag, equipment and drink blocks. Resolve dose before a
   ratio target. A profile-less hot-water recipe leaves the loaded profile,
   dose, yield and temperature alone.
3. Wait for the matching `recipeActivated` result, including queued writes.
   Deliver the failure reason before the terminal signal.
   [RecipeSelectionModel](../../src/controllers/recipeselectionmodel.h) owns
   deferred starts. Another selection or host context change invalidates them.

For a same-recipe reactivation check the in-memory row first. Reloading during
a write can revert the user’s latest edit. A changed bag link requires fresh
resolution. [RecipeWiringController](../../src/controllers/recipewiringcontroller.cpp)
applies changed fields and prevents feedback from activation.

## Which changes persist?

| Change | Effect |
|---|---|
| Dose, grind or RPM | Write through to the active recipe. Tea skips the grind stamp. Grind belongs to the recipe’s grinder, independent of the linked bag. |
| Yield or temperature dial | Session override. Explicit Update persists to the selected baseline owner. |
| Switch a profile, bag, equipment package, pitcher or vessel | Deactivate on divergence from an ingredient the recipe owns. Re-selecting the same ingredient leaves it active. |
| Edit a preset or measure milk | Keep the recipe active. Stored steam and water blocks are snapshots. Change them through the wizard or MCP recipe update. |

[BrewBaseline](../../src/core/brewbaseline.h) selects a yield from recipe, bag,
then profile. Take **value and mode from the same source**. [YieldSpec](../../src/core/yieldspec.h)
stores either an absolute target or a ratio. Keep the chosen anchor when the
dose changes. [`latchForShot`](../../src/controllers/profilemanager.cpp) freezes
the dose and target weight in grams at shot start. Setup edits affect the next shot.
Preserve deliberate live adjustments through `bumpTargetWeight`.
[BrewBaselineArmer](../../src/controllers/brewbaselinearmer.cpp) handles reloads
and edits, including which session overrides survive.

Recipe temperature is an offset from the profile. Use the host’s effective
baseline and override flags for highlights, Clear and Update. A
[recipe card](../../qml/components/RecipeDrinkCard.qml) displays its own profile’s
steps with that offset, even while a different profile is loaded.

## Bag lifecycle and editing

A recipe links a specific bag. A finished bag triggers an inventory warning
without blocking activation. On finish or restock, storage can relink to another bag of
the same bean. It skips a target already containing the same profile and drink
type. Manual relinking preserves grind.

Keep drafts local and send the editable snapshot as a precondition. Preserve a
stale draft on conflict. Correlate creation replies by request token, including
errors. Archive a recipe referenced by shots. Deletion checks belong inside the
storage transaction. See [service behavior](SHARED_UI.md) and
[storage tests](../../tests/tst_recipestorage.cpp).

## Added water

[DrinkSequenceController](../../src/controllers/drinksequencecontroller.cpp)
coordinates a profile and active water block without milk. The blocks set the order.
The label is for display. The controller automatically requests the second
step once. For a long black, only water started by the recipe can arm espresso.
Skip affects one drink. Finish espresso settling before the water tare.

[RecipeWaterState](../../src/controllers/recipewaterstate.h) separates the next
setup, pending drink plan and actual pour. A ratio uses target espresso yield.
Accepted target edits can update pending water. Measured-weight notifications
do not express user intent. Capture the water target at actual HotWater entry.
Reject unsupported amounts with `invalidWaterAmount`.

Keep the vessel specification in `hot_water_json` and the outcome in
[ShotWaterResult](../../src/history/shotwaterresult.h). A result may arrive
before or after shot save. Preserve measured weight versus integrated volume
and the resolved target from the start of the pour.

## Shot history

Drink blocks and yield provenance are snapshots. Recipe identity is a reference.
List queries left-join the current recipe name, type and archive state. Qualify
`shots.` columns to avoid ambiguity. Avoid a per-row lookup in recycled delegates.
Recipe names live outside `shots_fts`. Check [recipe search](../../tests/tst_recipesearch.cpp)
for text and `recipe:` behavior.

[Promotion](../../src/history/recipepromotion.cpp) uses saved intent, including the
original yield anchor. A later dose correction must not invent a ratio. For
transfer and ID remapping see [data migration](DATA_MIGRATION.md#what-rides-inside-shots).
