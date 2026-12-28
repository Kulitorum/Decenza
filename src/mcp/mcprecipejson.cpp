#include "mcprecipejson.h"

#include "mcpbagjson.h"

#include "../core/recipeeditfields.h"
#include "../core/settings.h"
#include "../core/settings_dye.h"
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

} // namespace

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

QJsonObject recipeToJson(const Recipe& r, Settings* settings, qint64 shotCount,
                         const QHash<QString, QString>& bevByTitle)
{
    QJsonObject o;
    o["id"] = r.id;
    o["name"] = r.name;
    o["profileTitle"] = r.profileTitle;
    // Legacy rows (pre-migration-28) have no stored drink type.
    if (!r.drinkType.isEmpty()) {
        o["drinkType"] = r.drinkType;
    } else {
        QString bev;
        if (!r.profileJson.isEmpty())
            bev = QJsonDocument::fromJson(r.profileJson.toUtf8())
                      .object().value(QStringLiteral("beverage_type")).toString();
        // Installed profiles embed no JSON — the main-thread-captured catalog
        // snapshot supplies their beverage_type (else tea derives as espresso).
        if (bev.isEmpty())
            bev = bevByTitle.value(r.profileTitle.trimmed().toLower());
        o["drinkType"] = Recipe::deriveDrinkType(r, bev);
    }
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
    if (shotCount >= 0)
        o["shotCount"] = shotCount;
    const QString lastUsed = isoFromEpoch(r.lastUsedEpoch);
    if (!lastUsed.isEmpty())
        o["lastUsed"] = lastUsed;
    const QString created = isoFromEpoch(r.createdEpoch);
    if (!created.isEmpty())
        o["created"] = created;
    o["isActive"] = settings
        && settings->dye()->activeRecipeId() == static_cast<int>(r.id);
    return o;
}

QJsonObject failureResponse(const QString& reason, const QString& fallback)
{
    if (reason == QLatin1String("nameInUse"))
        return QJsonObject{{"error", "That name is already in use by another active recipe — choose a different name"}};
    if (const QJsonObject waterFailure = WaterAmount::validationResponse(reason); !waterFailure.isEmpty())
        return waterFailure;
    return QJsonObject{{"error", fallback}};
}

QJsonObject createdResponse(qint64 recipeId, const QVariantMap& recipe, Settings* settings,
                            const QString& failureMessage)
{
    if (recipeId > 0)
        return recipeToJson(Recipe::fromVariantMap(recipe), settings);
    return failureResponse(recipe.value(QStringLiteral("error")).toString(), failureMessage);
}

QString recipeArgsError(const QJsonObject& args)
{
    if (args.contains("temperatureOverrideC"))
        return "temperatureOverrideC was replaced by tempOffsetC — a SIGNED DELTA in Celsius against the recipe's profile (recipe-relative-temp-offset). Rejected rather than silently dropped: an absolute written into the delta field would corrupt the recipe's temperature.";
    // No real offset is this large, and every likely brew temperature is larger.
    constexpr double kMaxOffsetC = 50.0;
    if (qAbs(args.value("tempOffsetC").toDouble()) > kMaxOffsetC)
        return "tempOffsetC is a signed change in Celsius against the recipe's profile, such as -3, not an absolute temperature.";
    if (const QString retired = RecipeEditFields::retiredBeanKeyError(args.toVariantMap()); !retired.isEmpty())
        return retired;
    if (args.contains("yieldG") && args.contains("yieldRatio"))
        return "yieldG and yieldRatio are mutually exclusive — a recipe holds ONE yield anchor (an absolute gram target OR a ratio of the dose). Send exactly one; writing it replaces the other automatically.";
    if (const QString type = args.value("drinkType").toString(); !type.isEmpty() && !Recipe::isKnownDrinkType(type))
        return QString("Unknown drinkType '%1' — one of espresso, "
                       "filter, americano, long_black, latte, latte_hotwater, tea, tea_hotwater").arg(type);
    return {};
}

} // namespace McpRecipeJson
