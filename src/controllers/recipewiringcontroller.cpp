#include "recipewiringcontroller.h"

#include "../core/brewbaseline.h"
#include "../core/drinktypes.h"
#include "../history/recipestorage.h"  // Recipe:: divergence statics

#include <algorithm>

void RecipeWiringController::onRecipeUpdated(qint64 recipeId, bool success) {
    if (recipeId != m_dial.activeRecipeId())
        return;
    // Skip the re-read for our own write-through stamps — the cache
    // already holds those values. Decrement even on a FAILED stamp, or the
    // leaked count would swallow the next external edit's refresh.
    if (m_pendingRecipeSelfWrites > 0) {
        m_pendingRecipeSelfWrites--;
        return;
    }
    if (success) {
        // An external edit (wizard/MCP/web). Flag the re-read so recipeReady
        // mirrors the new grind/rpm onto the live dial — the Shot Plan binds
        // to Settings.dye, not the recipe cache.
        m_refreshDialFromRecipeEdit = true;
        m_store.requestRecipe(recipeId);
    }
}

void RecipeWiringController::onRecipeChanged(qint64 recipeId) {
    // The snapshot that preceded this notice already refreshed the cache;
    // a re-read would apply the same row twice.
    if (m_rowsRefreshedFromSnapshot.remove(recipeId))
        return;
    if (recipeId != m_dial.activeRecipeId())
        return;
    m_refreshDialFromRecipeEdit = true;
    m_store.requestRecipe(recipeId);
}

void RecipeWiringController::onRecipeChangedWithSnapshot(qint64 recipeId,
                                                         const QVariantMap& recipe) {
    if (recipeId != m_dial.activeRecipeId())
        return;
    m_refreshDialFromRecipeEdit = false;
    m_rowsRefreshedFromSnapshot.insert(recipeId);
    refreshFromRow(recipeId, recipe, true);
}

void RecipeWiringController::onRecipeReady(qint64 recipeId, const QVariantMap& recipe) {
    if (recipeId != m_dial.activeRecipeId())
        return;
    const bool refreshDial = m_refreshDialFromRecipeEdit;
    m_refreshDialFromRecipeEdit = false;
    refreshFromRow(recipeId, recipe, refreshDial);
}

void RecipeWiringController::refreshFromRow(qint64 recipeId, const QVariantMap& recipe,
                                            bool refreshDial) {
    if (recipe.isEmpty() || recipe.value("archived").toBool()) {
        m_effects.deactivate();
        return;
    }
    // A row naming a profile that is not the loaded one no longer describes
    // what the machine will brew. This is the ONLY place the startup restore
    // can be caught: ProfileManager's constructor loads the profile inline,
    // while this row arrives from the async read at the tail of
    // setupRecipeConnections(), after the mismatch watcher returned early on
    // an empty m_activeRecipe. Three shots on 2026-07-28 were recorded against
    // a recipe whose profile they never ran, exactly here.
    //
    // Must run BEFORE m_activeRecipe is assigned and before setActiveRecipe
    // below, or a recipe about to be dropped first arms the dose ladder's
    // top rung with its own dose.
    //
    // Also fires for an external edit (composer/MCP/web) that re-points the
    // recipe at another profile. Activation returns via recipeActivationReady.
    if (Recipe::profileDiverged(recipe.value(QStringLiteral("profileTitle")).toString(),
                                m_state.currentProfileTitle())) {
        m_effects.deactivateForProfileDivergence(
            recipeId, recipe.value(QStringLiteral("profileTitle")).toString(),
            m_state.currentProfileTitle());
        return;
    }
    // The pitcher and vessel are ingredients too, reconciled in the same two
    // windows. Nothing else can: the live watchers only see the USER change
    // a selection.
    {
        const bool pitcherGone = m_state.steamPitcherDiverged(
            recipe.value(QStringLiteral("steamJson")).toString());
        const bool vesselGone = m_state.waterVesselDiverged(
            recipe.value(QStringLiteral("hotWaterJson")).toString());
        if (pitcherGone || vesselGone) {
            m_effects.deactivateForIngredientDivergence(recipeId, pitcherGone);
            return;
        }
    }
    const auto generation = m_effects.beginRecipeRefresh();
    const qint64 resolvedBagId = m_activeRecipe.value(
        QStringLiteral("resolvedBagId"), m_dial.activeBagId()).toLongLong();
    // What the row changes reaches the live setup; a rename or bag relink leaves a
    // manually chosen pitcher and a dialed dose, temperature or yield alone.
    const auto changed = [previous = m_activeRecipe, &recipe](std::initializer_list<const char*> fields) {
        return previous.isEmpty()
            || std::any_of(fields.begin(), fields.end(), [&](const char* field) {
                   return previous.value(QLatin1String(field)) != recipe.value(QLatin1String(field));
               });
    };
    const bool steamChanged = changed({"steamJson"});
    const bool doseChanged = changed({"doseG"});
    const bool temperatureChanged = changed({"profileTitle", "tempOffsetC"});
    const bool yieldChanged = changed({"profileTitle", "yieldMode", "yieldValue"});
    const bool designedBrew = !BrewBaseline::brewDesign(m_activeRecipe).isEmpty();
    m_activeRecipe = recipe;
    m_activeRecipe.insert(QStringLiteral("resolvedBagId"), resolvedBagId);
    const bool designsBrew = !BrewBaseline::brewDesign(m_activeRecipe).isEmpty();
    // Claim the dose rung from the row we just read (dose-source-precedence).
    // The ONLY path that arms it on the startup restore or re-arms it after an
    // external edit; without it a profile load would stamp its own dose over
    // the recipe's doseG. Profile-less (tea) recipes claim it with 0, as
    // activation does: their leaf dose is not a shot dose.
    const double doseG = designsBrew ? m_activeRecipe.value(QStringLiteral("doseG")).toDouble() : 0.0;
    m_dial.setActiveRecipe(static_cast<int>(recipeId), doseG);
    if (refreshDial && doseChanged && doseG > 0)
        m_dial.setDose(doseG);
    m_effects.publishRefreshedRecipe(steamChanged);
    // An edited temperature or yield replaces the one dialed over it
    // (add-yield-ratio-anchor), or the plan reads the recipe as an override of itself.
    //
    // Only on an actual external edit — our own stamps return in
    // onRecipeUpdated, so a write-through can't wipe the user's dialed tweak.
    // A recipe that is and was hot water only leaves the espresso setup alone;
    // one that just lost its profile hands it back to the bag and profile.
    const bool applyBrew = refreshDial && (designedBrew || designsBrew);
    m_effects.resetBrewToBaseline(applyBrew && temperatureChanged, applyBrew && yieldChanged);

    // Mirror an edited grind/rpm onto the live dial, as applyActivatedRecipe's
    // grind push does: grind-less drink types (tea) and an empty grind leave
    // it untouched. The cache is already updated, so the resulting stamp hits
    // stampActiveRecipe's equality guard and does NOT loop into another write.
    if (refreshDial
        && DrinkTypes::hasGrind(m_activeRecipe.value(QStringLiteral("drinkType")).toString())) {
        const QString grind = m_activeRecipe.value(QStringLiteral("grindPinned")).toString();
        if (!grind.isEmpty()) {
            m_dial.setGrinderSetting(grind);
            const qint64 rpm = m_activeRecipe.value(QStringLiteral("rpmPinned")).toLongLong();
            if (rpm > 0)
                m_dial.setGrinderRpm(static_cast<int>(rpm));
        }
    }
    m_effects.finishRecipeRefresh(generation);
}

bool RecipeWiringController::shouldDeactivateOnBagChange(bool applyingRecipe) const {
    if (applyingRecipe || m_activeRecipe.isEmpty())
        return false;
    if (m_activeRecipe.value("bagId").toLongLong() <= 0)
        return false;
    return m_dial.activeBagId()
        != m_activeRecipe.value(QStringLiteral("resolvedBagId")).toLongLong();
}

bool RecipeWiringController::shouldDeactivateOnEquipmentChange(bool applyingRecipe) const {
    if (applyingRecipe || m_activeRecipe.isEmpty())
        return false;
    const qint64 recipeEq = m_activeRecipe.value("equipmentId").toLongLong();
    return recipeEq > 0 && m_dial.activeEquipmentId() != recipeEq;
}

// No applyingRecipe argument: MainController's currentProfileChanged watcher
// returns on it before calling this, because activation seeds the brew itself.
bool RecipeWiringController::shouldDeactivateOnProfileChange(
    const QString& loadedProfileTitle) const {
    return !m_activeRecipe.isEmpty()
        && Recipe::profileDiverged(m_activeRecipe.value("profileTitle").toString(),
                                   loadedProfileTitle);
}

// namesProfile, NOT !profileDiverged — the latter is also true for a
// profile-less recipe, which would drop every tea recipe on any profile
// deletion.
bool RecipeWiringController::shouldDeactivateOnProfileDeleted(
    bool applyingRecipe, const QString& deletedTitle) const {
    if (applyingRecipe || m_activeRecipe.isEmpty())
        return false;
    return Recipe::namesProfile(m_activeRecipe.value("profileTitle").toString(), deletedTitle);
}

bool RecipeWiringController::shouldDeactivateOnPitcherChange(bool applyingRecipe) const {
    if (applyingRecipe || m_activeRecipe.isEmpty())
        return false;
    return m_state.steamPitcherDiverged(m_activeRecipe.value(QStringLiteral("steamJson")).toString());
}

void RecipeWiringController::stampActiveRecipe(bool applyingRecipe, const QString& field,
                                               const QVariant& value) {
    if (applyingRecipe || m_activeRecipe.isEmpty())
        return;
    const qint64 recipeId = m_dial.activeRecipeId();
    if (recipeId <= 0)
        return;
    if (m_activeRecipe.value(field) == value)
        return;  // echo of our own apply, or no actual change
    m_activeRecipe.insert(field, value);
    m_pendingRecipeSelfWrites++;
    m_store.requestUpdateRecipe(recipeId, {{field, value}});
}
