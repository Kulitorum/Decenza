#include "mcprecipejson.h"

#include "mcpbagjson.h"

#include "../controllers/profilemanager.h"
#include "../core/recipeeditfields.h"
#include "../core/wateramount.h"
#include "../history/coffeebagstorage.h"
#include "../history/recipestorage.h"

#include <QDateTime>
#include <QJsonDocument>

namespace McpRecipeJson {

namespace {

// Water preset "flowRate" is stored in tenths of mL/s; the MCP surface uses
// mL/s (flowMlPerSec), matching the water_vessel tool (mcptools_presets.cpp).
constexpr double kWaterFlowScale = 10.0;

QString isoFromEpoch(qint64 epochSecs)
{
    if (epochSecs <= 0)
        return QString();
    QDateTime dt = QDateTime::fromSecsSinceEpoch(epochSecs);
    return dt.toOffsetFromUtc(dt.offsetFromUtc()).toString(Qt::ISODate);
}

// Stored with the water vessel's NATIVE field names so it round-trips through
// the vessel preset API; the MCP surface uses water_vessel's names, so an LLM
// can carry values between the two without a 10x flow error.
QJsonObject hotWaterBlockToMcp(const QJsonObject& native)
{
    QJsonObject o;
    if (native.contains("hasWater"))    o["hasWater"]    = native["hasWater"];
    if (native.contains("vesselName"))  o["vesselName"]  = native["vesselName"];
    if (native.contains("volume"))      o["volumeMl"]    = native["volume"];
    if (native.contains("mode"))        o["mode"]        = native["mode"];
    if (native.contains("flowRate"))    o["flowMlPerSec"] = native["flowRate"].toDouble() / kWaterFlowScale;
    if (native["temperatureC"].toDouble() > 0) o["temperatureC"] = native["temperatureC"];
    if (native.contains("order"))       o["order"]       = native["order"];
    if (native.contains("amountMode")) o["amountMode"] = native["amountMode"];
    if (native.contains("waterToEspressoRatio")) o["waterToEspressoRatio"] = native["waterToEspressoRatio"];
    if (native.contains("resolvedTargetG")) o["resolvedTargetG"] = native["resolvedTargetG"];
    return o;
}

} // namespace

QJsonObject hotWaterBlockFromMcp(const QJsonObject& mcp)
{
    QJsonObject o;
    if (mcp.contains("hasWater"))     o["hasWater"]   = mcp["hasWater"];
    if (mcp.contains("vesselName"))   o["vesselName"] = mcp["vesselName"];
    if (mcp.contains("volumeMl"))     o["volume"]     = mcp["volumeMl"].toInt();
    if (mcp.contains("mode"))         o["mode"]       = mcp["mode"];
    if (mcp.contains("flowMlPerSec")) o["flowRate"]   = qRound(mcp["flowMlPerSec"].toDouble() * kWaterFlowScale);
    if (mcp.contains("temperatureC")) o["temperatureC"] = mcp["temperatureC"];
    if (mcp.contains("order"))        o["order"]      = mcp["order"];
    if (mcp.contains("amountMode")) o["amountMode"] = mcp["amountMode"];
    if (mcp.contains("waterToEspressoRatio")) o["waterToEspressoRatio"] = mcp["waterToEspressoRatio"];
    return o;
}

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
    QJsonObject grind;
    if (!r.grindPinned.isEmpty()) {
        grind["value"] = r.grindPinned;
        if (r.rpmPinned > 0)
            grind["rpm"] = r.rpmPinned;
    }
    if (!r.bag.isEmpty()) {
        const QJsonObject full = McpBagJson::bagToJson(CoffeeBag::fromVariantMap(r.bag), nullptr);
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
    if (!grind.isEmpty())
        o["grind"] = grind;

    if (!r.steamJson.isEmpty()) {
        QJsonObject steam = QJsonDocument::fromJson(r.steamJson.toUtf8()).object();
        if (steam["temperatureC"].toDouble() <= 0) steam.remove("temperatureC");  // 0 is unset
        if (!steam.isEmpty())
            o["steam"] = steam;
    }
    if (!r.hotWaterJson.isEmpty()) {
        const QJsonObject water = QJsonDocument::fromJson(r.hotWaterJson.toUtf8()).object();
        if (!water.isEmpty())
            o["hotWater"] = hotWaterBlockToMcp(water);
    }
    if (r.archived)
        o["archived"] = true;
    if (r.createdFromShotId > 0)
        o["createdFromShotId"] = r.createdFromShotId;
    if (r.clonedFromRecipeId > 0)
        o["clonedFromRecipeId"] = r.clonedFromRecipeId;
    if (row.contains("shotCount"))
        o["shotCount"] = row.value("shotCount").toLongLong();
    const QString lastUsed = isoFromEpoch(r.lastUsedEpoch);
    if (!lastUsed.isEmpty())
        o["lastUsed"] = lastUsed;
    const QString created = isoFromEpoch(r.createdEpoch);
    if (!created.isEmpty())
        o["created"] = created;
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
