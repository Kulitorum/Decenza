#include "mcprecipejson.h"

#include "mcpbagjson.h"
#include "mcpdrinkblocks.h"
#include "mcptoolregistry.h"

#include "../controllers/profilemanager.h"
#include "../core/recipeeditfields.h"
#include "../core/wateramount.h"
#include "../history/coffeebagstorage.h"
#include "../history/recipestorage.h"

#include <QDateTime>

namespace McpRecipeJson {

QJsonObject recipeToJson(const QVariantMap& row, qint64 activeRecipeId, const ProfileManager* profiles)
{
    const Recipe r = Recipe::fromVariantMap(row);
    QJsonObject o;
    o["id"] = r.id;
    o["name"] = r.name;
    o["profileTitle"] = r.profileTitle;
    // Legacy rows (pre-migration-28) have no stored drink type.
    o["drinkType"] = !r.drinkType.isEmpty() ? r.drinkType
        : RecipeEditFields::drinkType(row, profiles->beverageTypeForTitle(r.profileTitle));
    if (r.bagId > 0)
        o["bagId"] = r.bagId;
    if (r.equipmentId > 0)
        o["equipmentId"] = r.equipmentId;
    if (r.doseG > 0) o["doseG"] = r.doseG;
    // Yield spec (add-yield-ratio-anchor): sparse, mutually exclusive keys;
    // yieldRatio is the dose multiplier (2.0 means 1:2).
    if (r.yieldMode == QLatin1String("absolute") && r.yieldValue > 0)
        o["yieldG"] = r.yieldValue;
    else if (r.yieldMode == QLatin1String("ratio") && r.yieldValue > 0)
        o["yieldRatio"] = r.yieldValue;
    // The temperature is a SIGNED OFFSET against the recipe's profile
    // (recipe-relative-temp-offset) — present only when the recipe pins one.
    if (qAbs(r.tempOffsetC) > 0.05) o["tempOffsetC"] = r.tempOffsetC;

    // Grind always lives on the recipe (fix-recipe-grind-integrity).
    if (!r.grindPinned.isEmpty()) {
        o["grinderSetting"] = r.grindPinned;
        if (r.rpmPinned > 0)
            o["rpm"] = r.rpmPinned;
    }
    if (!r.bag.isEmpty()) {
        const QJsonObject full = McpBagJson::bagToJson(CoffeeBag::fromVariantMap(r.bag), 0);
        QJsonObject bagO;
        for (const char* key : {"bagId", "kind", "roasterName", "coffeeName", "beanBaseId",
                                "roastDate", "inInventory"}) {
            if (full.contains(QLatin1String(key)))
                bagO[QLatin1String(key)] = full.value(QLatin1String(key));
        }
        o["bag"] = bagO;
        if (!bagO.value("inInventory").toBool())
            o["bagStale"] = QStringLiteral(
                "The linked bag is finished (no longer in inventory). The recipe "
                "still activates fully with its own grind; adding a new bag of this "
                "bean relinks it.");
    }
    McpDrinkBlocks::addTo(o, r.steamJson, r.hotWaterJson);
    if (r.archived)
        o["archived"] = true;
    if (r.createdFromShotId > 0)
        o["createdFromShotId"] = r.createdFromShotId;
    if (r.clonedFromRecipeId > 0)
        o["clonedFromRecipeId"] = r.clonedFromRecipeId;
    if (row.contains("shotCount"))
        o["shotCount"] = row.value("shotCount").toLongLong();
    for (const auto& [key, epoch] : {std::pair{"lastUsed", r.lastUsedEpoch}, std::pair{"created", r.createdEpoch}})
        if (epoch > 0)
            o[QLatin1String(key)] = mcpLocalTime(QDateTime::fromSecsSinceEpoch(epoch));
    o["isActive"] = r.id == activeRecipeId;
    return o;
}

QJsonObject failureResponse(const QString& operation, const QString& reason, const QVariantMap& result)
{
    if (const QJsonObject waterFailure = WaterAmount::validationResponse(reason); !waterFailure.isEmpty())
        return waterFailure;
    if (reason == QLatin1String("nameInUse"))
        return {{"error", "That name is already in use by another active recipe — choose a different name"}};
    if (reason == QLatin1String("hasShots"))
        return {{"error", "This recipe has shots, so it can be archived but not deleted"}};
    if (reason == QLatin1String("invalidRequest"))
        return {{"error", "A recipe needs a name, and a profileTitle unless it is hot water only "
                          "(hotWater.hasWater true); an update needs at least one field"}};
    if (const QString title = result.value("missingProfileTitle").toString(); !title.isEmpty())
        return {{"error", QString("The recipe's profile \"%1\" is not installed").arg(title)}};
    return {{"error", QString("Recipe %1 failed: %2").arg(operation, reason)}};
}

} // namespace McpRecipeJson
