// MCP tools for recipes (add-recipes): full CRUD + activation over the
// whole-drink recipe objects (profile + linked bag + equipment + dose/yield/
// temp + the recipe's own grind + steam block).
//
// Conventions (docs/CLAUDE_MD/MCP_SERVER.md): unit-suffixed field names
// (doseG, yieldG, milkWeightG, steamTemperatureC), ISO 8601 timestamps with
// offset, human-readable enums. Grind always lives on the recipe
// (fix-recipe-grind-integrity): reads expose it as {"value", "rpm"} — omitted
// entirely when the recipe has no grind — with no inherited/pinned mode.
//
// Reads run on background threads over the storage statics; mutations go
// through the RecipeStorage instance (one-shot signal connections) so the
// UI's recipesChanged refreshes fire exactly as they do for in-app edits.
// recipe_activate calls MainController's single activation path — the same
// code the idle pill tap runs.

#include "mcprecipejson.h"
#include "mcptoolregistry.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../core/dbutils.h"
#include "../core/settings.h"
#include "../core/settings_dye.h"
#include "../core/recipeeditfields.h"
#include "../core/yieldspec.h"
#include "../core/wateramount.h"
#include "../history/shothistorystorage.h"
#include "../history/coffeebagstorage.h"
#include "../history/recipestorage.h"
#include "../history/recipepromotion.h"
#include "../network/beanbase_blob.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include <QUuid>
#include <optional>

namespace {

using McpRecipeJson::hotWaterBlockFromMcp;
using McpRecipeJson::recipeToJson;

// Run `proceed` once `bagId` names a bag; answer an error instead when it does
// not. Storage drops an unknown bagId and succeeds (the web editor re-sends a
// stored link), but on MCP bagId is the only way to name a bean, so a dropped
// one would report success for a recipe with no bean.
void requireKnownBag(ShotHistoryStorage* shotHistory, qint64 bagId,
                     const std::function<void(QJsonObject)>& respond,
                     const std::function<void()>& proceed)
{
    if (bagId <= 0) {
        proceed();
        return;
    }
    if (!shotHistory || !shotHistory->isReady()) {
        respond(QJsonObject{{"error", "Storage not available"}});
        return;
    }
    const QString dbPath = shotHistory->databasePath();
    QThread* thread = QThread::create([dbPath, bagId, respond, proceed]() {
        bool exists = false;
        const bool opened = withTempDb(dbPath, "mcp_recipe_bag", [&](QSqlDatabase& db) {
            exists = CoffeeBagStorage::loadBagStatic(db, bagId).isValid();
        });
        QMetaObject::invokeMethod(qApp, [opened, exists, bagId, respond, proceed]() {
            if (!opened)
                respond(QJsonObject{{"error", "Could not open shot database"}});
            else if (!exists)
                respond(QJsonObject{{"error", QString("bagId %1 is not a bag (bag action=list)").arg(bagId)}});
            else
                proceed();
        }, Qt::QueuedConnection);
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

// Recipe field map from tool arguments (shared by create and update).
// Only keys present in `args` land in the map.
QVariantMap recipeFieldsFromArgs(const QJsonObject& args)
{
    QVariantMap fields;
    static const QStringList kStringKeys = {
        "name", "profileTitle", "grindPinned", "drinkType"};
    for (const QString& key : kStringKeys) {
        if (args.contains(key))
            fields.insert(key, args[key].toString());
    }
    if (args.contains("bagId"))
        fields.insert("bagId", args["bagId"].toInteger());
    if (args.contains("equipmentId"))
        fields.insert("equipmentId", args["equipmentId"].toInteger());
    if (args.contains("rpmPinned"))
        fields.insert("rpmPinned", args["rpmPinned"].toInteger());
    if (args.contains("doseG"))
        fields.insert("doseG", args["doseG"].toDouble());
    // Yield spec (add-yield-ratio-anchor): the wire keys are sparse and
    // mutually exclusive — writing one IS setting the mode, which implicitly
    // clears the other (one value column + a discriminator; no stale sibling
    // can survive a partial update). Both-present is rejected loudly in the
    // create/update handlers before this runs. 0/negative clears the anchor.
    if (args.contains("yieldG")) {
        const double g = args["yieldG"].toDouble();
        fields.insert("yieldValue", g > 0 ? g : 0.0);
        fields.insert("yieldMode", g > 0 ? QStringLiteral("absolute") : QStringLiteral("none"));
    } else if (args.contains("yieldRatio")) {
        const double ratio = args["yieldRatio"].toDouble();
        fields.insert("yieldValue", ratio > 0 ? YieldSpec::clampRatio(ratio) : 0.0);
        fields.insert("yieldMode", ratio > 0 ? QStringLiteral("ratio") : QStringLiteral("none"));
    }
    if (args.contains("tempOffsetC"))
        fields.insert("tempOffsetC", args["tempOffsetC"].toDouble());
    if (args.contains("steam"))
        fields.insert("steamJson", QString::fromUtf8(
            QJsonDocument(args["steam"].toObject()).toJson(QJsonDocument::Compact)));
    if (args.contains("hotWater"))
        fields.insert("hotWaterJson", QString::fromUtf8(QJsonDocument(
            hotWaterBlockFromMcp(args["hotWater"].toObject())).toJson(QJsonDocument::Compact)));
    return fields;
}

// The steam block's schema, shared by recipe_create and recipe_update.
QJsonObject steamBlockSchema()
{
    return QJsonObject{
        {"type", "object"},
        {"description", "Steam block. hasMilk drives heater intent; the pitcher is snapshotted by value, not by index"},
        {"properties", QJsonObject{
            {"hasMilk", QJsonObject{{"type", "boolean"}}},
            {"milkWeightG", QJsonObject{{"type", "number"}}},
            {"heaterOff", QJsonObject{{"type", "boolean"},
                {"description", "The built-in Heater off entry was chosen; mutually "
                                "exclusive with the pitcher fields"}}},
            {"pitcherName", QJsonObject{{"type", "string"}}},
            {"durationSec", QJsonObject{{"type", "integer"}}},
            {"flow", QJsonObject{{"type", "integer"},
                {"description", "Steam flow in the machine's stored unit (hundredths of mL/s), "
                                "matching the pitcher preset's flow field"}}},
            {"temperatureC", QJsonObject{{"type", "number"}}}
        }}
    };
}

// The hot-water block's schema, shared by recipe_create and recipe_update.
// Hot water is opt-in and the selected water vessel carries the values (there is
// no separate amount) — the block is a by-value vessel snapshot plus the on/off
// flag and a pour order. Stored and returned verbatim, mirroring the steam block.
QJsonObject hotWaterBlockSchema()
{
    return QJsonObject{
        {"type", "object"},
        {"description", "Hot-water block. hasWater turns it on; vessel snapshotted by value; order 'before' or 'after'"},
        {"properties", QJsonObject{
            {"hasWater", QJsonObject{{"type", "boolean"}}},
            {"vesselName", QJsonObject{{"type", "string"}}},
            {"amountMode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"fixed", "ratio"}},
                {"description", "Fixed amount or recipe-only ratio to target espresso yield. Default fixed."}}},
            {"waterToEspressoRatio", QJsonObject{{"type", "number"},
                {"description", "Added water grams per gram of target espresso. Positive; ratio mode only, no volumeMl."}}},
            {"volumeMl", QJsonObject{{"type", "integer"},
                {"description", "Water amount — mL when mode='volume', grams when mode='weight' "
                                "(matches the water_vessel tool's volumeMl)"}}},
            {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"weight", "volume"}}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"},
                {"description", "Hot-water flow in mL/s, matching the water_vessel tool's "
                                "flowMlPerSec field"}}},
            {"temperatureC", QJsonObject{{"type", "number"}}},
            {"order", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"before", "after"}},
                {"description", "'before' = water first (long black), 'after' = water last "
                                "(Americano). Defaults to 'after'."}}}
        }}
    };
}

} // namespace

void registerRecipeTools(McpToolRegistry* registry, ShotHistoryStorage* shotHistory,
                         RecipeStorage* recipeStorage, MainController* mainController,
                         Settings* settings)
{
    // recipe_list — the recipe inventory (MRU order, like the idle pills).
    registry->registerAsyncTool(
        "recipe_list",
        "List the user's recipes. A recipe is the whole drink: profile, linked bag, equipment, "
        "dose/yield/temperature, the recipe's own grind, and "
        "steam block. MRU-ordered; the recipe with isActive=true is what the machine is set up "
        "for right now. A bagStale field flags recipes whose linked bag is finished (they still "
        "activate). Pass includeArchived=true to also list archived recipes.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"includeArchived", QJsonObject{{"type", "boolean"}}}
            }}
        },
        [shotHistory, settings, mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Storage not available"}});
                return;
            }
            const bool includeArchived = args["includeArchived"].toBool();
            const QString dbPath = shotHistory->databasePath();
            const QHash<QString, QString> bevByTitle =
                (mainController && mainController->profileManager())
                    ? mainController->profileManager()->beverageTypeByTitleSnapshot()
                    : QHash<QString, QString>();
            QThread* thread = QThread::create([dbPath, includeArchived, settings, respond, bevByTitle]() {
                QJsonArray recipes;
                const bool opened = withTempDb(dbPath, "mcp_recipes", [&](QSqlDatabase& db) {
                    const auto addAll = [&](bool archived) {
                        const QVector<InventoryRecipe> inventory =
                            RecipeStorage::loadInventoryStatic(db, archived);
                        for (const InventoryRecipe& entry : inventory)
                            recipes.append(recipeToJson(entry.recipe, settings,
                                                        entry.shotCount, bevByTitle));
                    };
                    addAll(false);
                    if (includeArchived)
                        addAll(true);
                });
                QMetaObject::invokeMethod(qApp, [opened, recipes, respond]() {
                    if (!opened) {
                        respond(QJsonObject{{"error", "Could not open shot database"}});
                        return;
                    }
                    respond(QJsonObject{{"recipes", recipes}, {"count", recipes.size()}});
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "read", McpTierCore);

    // recipe_get — one recipe, fully resolved.
    registry->registerAsyncTool(
        "recipe_get",
        "Get one recipe by id, including the recipe's own grind, the linked bag (the bag tool's "
        "fields; inInventory false = finished, flagged via bagStale but never blocking "
        "activation), and the steam block.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}, {"description", "Recipe ID (from recipe_list)"}}}
            }},
            {"required", QJsonArray{"recipeId"}}
        },
        [shotHistory, settings, mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Storage not available"}});
                return;
            }
            const qint64 recipeId = args["recipeId"].toInteger();
            const QString dbPath = shotHistory->databasePath();
            const QHash<QString, QString> bevByTitle =
                (mainController && mainController->profileManager())
                    ? mainController->profileManager()->beverageTypeByTitleSnapshot()
                    : QHash<QString, QString>();
            QThread* thread = QThread::create([dbPath, recipeId, settings, respond, bevByTitle]() {
                QJsonObject result;
                bool found = false;
                const bool opened = withTempDb(dbPath, "mcp_recipe_get", [&](QSqlDatabase& db) {
                    const Recipe r = RecipeStorage::loadRecipeStatic(db, recipeId);
                    if (r.isValid()) {
                        result = recipeToJson(r, settings, -1, bevByTitle);
                        found = true;
                    }
                });
                QMetaObject::invokeMethod(qApp, [opened, found, result, recipeId, respond]() {
                    if (!opened)
                        respond(QJsonObject{{"error", "Could not open shot database"}});
                    else if (!found)
                        respond(QJsonObject{{"error", QString("Recipe %1 not found").arg(recipeId)}});
                    else
                        respond(result);
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "read", McpTierCore);

    // The recipe half of the auto_load tool (target=recipe)
    // (recipe-auto-load) live in mcptools_write.cpp, not here — they only
    // need ShotHistoryStorage + Settings, and keeping them out of this file
    // means they (and the profile half's tests) don't drag in
    // MainController's full closure the way recipe_activate/recipe_archive
    // below do (this file is not linked by any test target as a result).

    // recipe_create — new recipe from explicit fields.
    registry->registerAsyncTool(
        "recipe_create",
        "Create a recipe. Only `name` is always required; `profileTitle` is required unless the recipe "
        "is a profile-less hot-water tea. Bag link, equipment and every parameter are optional. "
        "The recipe's bean is its bag: pass bagId (bag action=list, or action=create first). "
        "Grind lives on the recipe and is optional. "
        "Field rules: get_agent_file topic \"recipe_create\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"name", QJsonObject{{"type", "string"}}},
                {"profileTitle", QJsonObject{{"type", "string"},
                    {"description", "Installed profile title (see profiles_list). Omit only "
                                    "for a hot-water-only recipe (hotWater.hasWater true)"}}},
                {"drinkType", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray{"espresso", "filter", "americano", "long_black",
                                        "latte", "latte_hotwater", "tea", "tea_hotwater"}},
                    {"description", "The drink this recipe makes. Presentation only; derived from the blocks when omitted"}}},
                {"bagId", QJsonObject{{"type", "integer"},
                    {"description", "Coffee bag this recipe is made with (bag action=list); it is the recipe's bean"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}, {"description", "Equipment package id (equipment action=list)"}}},
                {"doseG", QJsonObject{{"type", "number"}}},
                {"yieldG", QJsonObject{{"type", "number"},
                    {"description", "Absolute yield in grams. Replaces any stored yieldRatio; sending both is rejected; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"},
                    {"description", "Yield as a multiple of dose (2.0 = 1:2, clamped 0.5-100). Replaces any stored yieldG; 0 clears"}}},
                {"tempOffsetC", QJsonObject{{"type", "number"},
                    {"description", "Signed temperature delta in Celsius against the recipe's "
                                    "profile (0/omitted = brew at the profile's own temperature)"}}},
                {"grindPinned", QJsonObject{{"type", "string"},
                    {"description", "The recipe's own grind; omitted or empty means no grind"}}},
                {"rpmPinned", QJsonObject{{"type", "integer"},
                    {"description", "The recipe's own grinder rpm (0 = unset)"}}},
                {"steam", steamBlockSchema()},
                {"hotWater", hotWaterBlockSchema()}
            }},
            {"required", QJsonArray{"name"}}
        },
        [shotHistory, recipeStorage, settings, mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!recipeStorage) {
                respond(QJsonObject{{"error", "Recipe storage not available"}});
                return;
            }
            // The retired absolute field fails LOUD: a pre-rename client
            // writing ~90 into the delta column would be a 90° offset.
            if (args.contains("temperatureOverrideC")) {
                respond(QJsonObject{{"error", "temperatureOverrideC was replaced by tempOffsetC — a SIGNED DELTA in Celsius against the recipe's profile (recipe-relative-temp-offset). Rejected rather than silently dropped: an absolute written into the delta field would corrupt the recipe's temperature."}});
                return;
            }
            if (const QString retired = RecipeEditFields::retiredBeanKeyError(args.toVariantMap());
                !retired.isEmpty()) {
                respond(QJsonObject{{"error", retired}});
                return;
            }
            // A recipe holds ONE yield anchor — both keys at once is a
            // contradiction, rejected loudly rather than one silently winning
            // (mirrors the temperatureOverrideC rejection above).
            if (args.contains("yieldG") && args.contains("yieldRatio")) {
                respond(QJsonObject{{"error", "yieldG and yieldRatio are mutually exclusive — a recipe holds ONE yield anchor (an absolute gram target OR a ratio of the dose). Send exactly one; writing it replaces the other automatically."}});
                return;
            }
            QVariantMap fields = recipeFieldsFromArgs(args);
            // Schema enums are advisory to the model — enforce the vocabulary
            // here (a typo'd type silently breaks every exact-match consumer).
            const QString requestedType = fields.value("drinkType").toString();
            if (!requestedType.isEmpty() && !Recipe::isKnownDrinkType(requestedType)) {
                respond(QJsonObject{{"error", QString("Unknown drinkType '%1' — one of espresso, "
                    "filter, americano, long_black, latte, latte_hotwater, tea, tea_hotwater").arg(requestedType)}});
                return;
            }
            const QString waterError = RecipeEditFields::waterError(fields.value("profileTitle").toString(),
                fields.value("hotWaterJson").toString());
            if (!waterError.isEmpty()) {
                respond(QJsonObject{{"error", waterError}});
                return;
            }
            if (!Recipe::saveValidationPasses(fields.value("name").toString(),
                                              fields.value("profileTitle").toString(),
                                              fields.value("hotWaterJson").toString())) {
                respond(QJsonObject{{"error", "name is required, and profileTitle is required "
                                              "unless the recipe has a hot-water block with "
                                              "hasWater true"}});
                return;
            }
            // Derive the drink type when the caller didn't state one (embedded
            // profile JSON supplies beverage_type when present).
            if (fields.value("drinkType").toString().isEmpty()) {
                const Recipe shaped = Recipe::fromVariantMap(fields);
                QString bev;
                if (!shaped.profileJson.isEmpty())
                    bev = QJsonDocument::fromJson(shaped.profileJson.toUtf8())
                              .object().value(QStringLiteral("beverage_type")).toString();
                if (bev.isEmpty() && mainController && mainController->profileManager())
                    bev = mainController->profileManager()->beverageTypeForTitle(shaped.profileTitle);
                fields.insert("drinkType", Recipe::deriveDrinkType(shaped, bev));
            }
            requireKnownBag(shotHistory, fields.value("bagId").toLongLong(), respond,
                [fields, recipeStorage, settings, respond]() mutable {
                // Correlate on a request token: recipeCreated is a broadcast and
                // a concurrent create from another surface must not satisfy (or
                // steal) this listener.
                const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
                fields.insert(QStringLiteral("requestToken"), token);
                auto conn = std::make_shared<QMetaObject::Connection>();
                *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeCreated, qApp,
                    [conn, settings, respond, token](qint64 recipeId, const QVariantMap& recipe) {
                        if (recipe.value(QStringLiteral("requestToken")).toString() != token)
                            return;  // another surface's create
                        QObject::disconnect(*conn);
                        respond(McpRecipeJson::createdResponse(recipeId, recipe, settings,
                                                                   QStringLiteral("Could not create the recipe")));
                    });
                recipeStorage->requestCreateRecipe(fields);
            });
        },
        "settings", McpTierCore);

    // recipe_update — edit fields; only provided keys change.
    registry->registerAsyncTool(
        "recipe_update",
        "Update fields on a recipe. Only provided fields change. grindPinned is the recipe's "
        "own grind ('' clears it). Pass bagId to re-point the recipe "
        "at a different bag (the bag is the recipe's bean; the recipe's grind is "
        "untouched). Pass a steam object to "
        "replace the steam block. Changing the steam/hot-water block or the profile re-derives "
        "drinkType unless you set it explicitly in the same call.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}}},
                {"name", QJsonObject{{"type", "string"}}},
                {"profileTitle", QJsonObject{{"type", "string"}}},
                {"drinkType", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray{"espresso", "filter", "americano", "long_black",
                                        "latte", "latte_hotwater", "tea", "tea_hotwater"}}}},
                {"bagId", QJsonObject{{"type", "integer"},
                    {"description", "Re-point the recipe at this coffee bag (bag action=list)"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}}},
                {"doseG", QJsonObject{{"type", "number"}}},
                {"yieldG", QJsonObject{{"type", "number"},
                    {"description", "Absolute yield in grams. Replaces any stored yieldRatio — the anchor is one field; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"},
                    {"description", "Yield as a multiple of dose (2.0 = 1:2, clamped 0.5-100). Replaces any stored yieldG; 0 clears"}}},
                {"tempOffsetC", QJsonObject{{"type", "number"},
                    {"description", "Signed temperature delta in Celsius against the recipe's "
                                    "profile (0 clears it)"}}},
                {"grindPinned", QJsonObject{{"type", "string"},
                    {"description", "The recipe's own grind ('' clears it)"}}},
                {"rpmPinned", QJsonObject{{"type", "integer"}}},
                {"steam", steamBlockSchema()},
                {"hotWater", hotWaterBlockSchema()}
            }},
            {"required", QJsonArray{"recipeId"}}
        },
        [shotHistory, recipeStorage, mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!recipeStorage) {
                respond(QJsonObject{{"error", "Recipe storage not available"}});
                return;
            }
            const qint64 recipeId = args["recipeId"].toInteger();
            // The retired absolute field fails LOUD (see recipe_create).
            if (args.contains("temperatureOverrideC")) {
                respond(QJsonObject{{"error", "temperatureOverrideC was replaced by tempOffsetC — a SIGNED DELTA in Celsius against the recipe's profile (recipe-relative-temp-offset). Rejected rather than silently dropped: an absolute written into the delta field would corrupt the recipe's temperature."}});
                return;
            }
            if (const QString retired = RecipeEditFields::retiredBeanKeyError(args.toVariantMap());
                !retired.isEmpty()) {
                respond(QJsonObject{{"error", retired}});
                return;
            }
            // One yield anchor per recipe — both keys at once is rejected
            // loudly (see recipe_create).
            if (args.contains("yieldG") && args.contains("yieldRatio")) {
                respond(QJsonObject{{"error", "yieldG and yieldRatio are mutually exclusive — a recipe holds ONE yield anchor (an absolute gram target OR a ratio of the dose). Send exactly one; writing it replaces the other automatically."}});
                return;
            }
            QVariantMap fields = recipeFieldsFromArgs(args);
            const QString requestedType = fields.value("drinkType").toString();
            if (!requestedType.isEmpty() && !Recipe::isKnownDrinkType(requestedType)) {
                respond(QJsonObject{{"error", QString("Unknown drinkType '%1' — one of espresso, "
                    "filter, americano, long_black, latte, latte_hotwater, tea, tea_hotwater").arg(requestedType)}});
                return;
            }
            // Installed profiles embed no JSON: resolve the new title's
            // beverage_type here (main thread) so the storage-side drink-type
            // re-derivation doesn't mis-derive a tea/filter profile as
            // espresso. Transient hint — RecipeStorage strips it.
            if (!fields.value("profileTitle").toString().trimmed().isEmpty()
                && fields.value("drinkType").toString().isEmpty()
                && mainController && mainController->profileManager()) {
                const QString bev = mainController->profileManager()->beverageTypeForTitle(
                    fields.value("profileTitle").toString());
                if (!bev.isEmpty())
                    fields.insert("profileBeverageType", bev);
            }
            if (recipeId <= 0 || fields.isEmpty()) {
                respond(QJsonObject{{"error", "recipeId plus at least one field is required"}});
                return;
            }
            // Clearing the profile is only valid when this same call makes the
            // recipe hot-water-only — otherwise it would strand an unactivatable
            // recipe (profile required unless hot-water block present).
            if (fields.contains("profileTitle")
                && fields.value("profileTitle").toString().trimmed().isEmpty()
                && !Recipe::hotWaterActive(fields.value("hotWaterJson").toString())) {
                respond(QJsonObject{{"error", "profileTitle can only be cleared when the same "
                                              "call sets a hot-water block with hasWater true"}});
                return;
            }
            requireKnownBag(shotHistory, fields.value("bagId").toLongLong(), respond,
                [fields, recipeStorage, recipeId, respond]() {
                auto conn = std::make_shared<QMetaObject::Connection>();
                // recipeUpdateFailed lands just before recipeUpdated and names the
                // cause, so a rename collision reads the same here as in the app.
                auto reasonConn = std::make_shared<QMetaObject::Connection>();
                auto failReason = std::make_shared<QString>();
                *reasonConn = QObject::connect(recipeStorage, &RecipeStorage::recipeUpdateFailed, qApp,
                    [reasonConn, recipeId, failReason](qint64 failedId, const QString& reason) {
                        if (failedId == recipeId)
                            *failReason = reason;
                    });
                *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeUpdated, qApp,
                    [conn, reasonConn, recipeId, respond, failReason](qint64 updatedId, bool success) {
                        if (updatedId != recipeId)
                            return;  // someone else's update
                        QObject::disconnect(*conn);
                        QObject::disconnect(*reasonConn);
                        if (success)
                            respond(QJsonObject{{"updated", true}, {"recipeId", recipeId}});
                        else if (*failReason == QLatin1String("nameInUse"))
                            respond(QJsonObject{{"error", "That name is already in use by another active recipe — choose a different name"}});
                        else if (const auto waterFailure = WaterAmount::validationResponse(*failReason); !waterFailure.isEmpty())
                            respond(waterFailure);
                        else
                            respond(QJsonObject{{"error", QString("Recipe %1 not found or update failed").arg(recipeId)}});
                    });
                recipeStorage->requestUpdateRecipe(recipeId, fields);
            });
        },
        "settings", McpTierCore);

    // recipe_create_from_shot — the promotion path.
    registry->registerAsyncTool(
        "recipe_create_from_shot",
        "Create a recipe from a shot in history (the promotion path: 'that shot was great — save "
        "it as a drink'). Prefills profile, the shot's bag as the recipe's linked bag, "
        "equipment, dose, yield, and temperature from the shot record, and the steam block from "
        "the shot's steam snapshot (falling back to the current steam settings for older "
        "shots). The shot's own recorded grind/rpm become the recipe's grind — the exact "
        "dial that produced the shot.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shotId", QJsonObject{{"type", "integer"}, {"description", "Shot ID (from shots_list)"}}},
                {"name", QJsonObject{{"type", "string"}, {"description", "The new recipe's name"}}},
                {"hasMilk", QJsonObject{{"type", "boolean"},
                    {"description", "Is this a milk drink? Drives steam-heater intent on activation."}}}
            }},
            {"required", QJsonArray{"shotId", "name"}}
        },
        [shotHistory, recipeStorage, mainController, settings](const QJsonObject& args,
                                                               std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady() || !recipeStorage) {
                respond(QJsonObject{{"error", "Storage not available"}});
                return;
            }
            const qint64 shotId = args["shotId"].toInteger();
            const QString name = args["name"].toString().trimmed();
            if (shotId <= 0 || name.isEmpty()) {
                respond(QJsonObject{{"error", "shotId and a non-empty name are required"}});
                return;
            }
            const bool hasMilkProvided = args.contains("hasMilk");
            const bool hasMilk = args["hasMilk"].toBool();
            const QString fallbackSteam = mainController ? mainController->currentSteamSpecJson()
                                                         : QString();
            const QString dbPath = shotHistory->databasePath();
            QThread* thread = QThread::create([dbPath, shotId, name, hasMilkProvided, hasMilk,
                                               fallbackSteam, recipeStorage, settings, respond]() {
                ShotRecord record;
                const bool opened = withTempDb(dbPath, "mcp_recipe_promote", [&](QSqlDatabase& db) {
                    record = ShotHistoryStorage::loadShotRecordStatic(db, shotId, nullptr, Q_FUNC_INFO);
                });
                QMetaObject::invokeMethod(qApp, [opened, record, shotId, name, hasMilkProvided,
                                                 hasMilk, fallbackSteam, recipeStorage, settings,
                                                 respond]() {
                    if (!opened) {
                        respond(QJsonObject{{"error", "Could not open shot database"}});
                        return;
                    }
                    if (record.summary.id <= 0) {
                        respond(QJsonObject{{"error", QString("Shot %1 not found").arg(shotId)}});
                        return;
                    }
                    const std::optional<bool> hasMilkOverride =
                        hasMilkProvided ? std::optional<bool>(hasMilk) : std::nullopt;
                    QVariantMap fields = RecipePromotion::fieldsFromShotRecord(
                        record, name, hasMilkOverride, fallbackSteam);
                    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
                    fields.insert(QStringLiteral("requestToken"), token);

                    auto conn = std::make_shared<QMetaObject::Connection>();
                    *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeCreated, qApp,
                        [conn, settings, respond, token](qint64 recipeId, const QVariantMap& recipe) {
                            if (recipe.value(QStringLiteral("requestToken")).toString() != token)
                                return;  // another surface's create
                            QObject::disconnect(*conn);
                            respond(McpRecipeJson::createdResponse(recipeId, recipe, settings,
                                                                       QStringLiteral("Could not create the recipe")));
                        });
                    recipeStorage->requestCreateRecipe(fields);
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "settings", McpTierCore);

    // recipe_clone — copy + rename (the family-variant workflow).
    registry->registerAsyncTool(
        "recipe_clone",
        "Clone a recipe under a new name (e.g. a family member's variant of the same drink). "
        "Copies every field including the steam block and grind. Provenance points at "
        "the source recipe; the source's golden-shot link is not copied. Follow with "
        "recipe_update to change what differs.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}, {"description", "Source recipe id"}}},
                {"name", QJsonObject{{"type", "string"}, {"description", "The clone's name"}}}
            }},
            {"required", QJsonArray{"recipeId", "name"}}
        },
        [recipeStorage, settings](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!recipeStorage) {
                respond(QJsonObject{{"error", "Recipe storage not available"}});
                return;
            }
            if (const QString retired = RecipeEditFields::retiredBeanKeyError(args.toVariantMap());
                !retired.isEmpty()) {
                respond(QJsonObject{{"error", retired}});
                return;
            }
            const qint64 sourceId = args["recipeId"].toInteger();
            const QString name = args["name"].toString().trimmed();
            if (sourceId <= 0 || name.isEmpty()) {
                respond(QJsonObject{{"error", "recipeId and a non-empty name are required"}});
                return;
            }
            const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeCreated, qApp,
                [conn, settings, respond, token](qint64 recipeId, const QVariantMap& recipe) {
                    if (recipe.value(QStringLiteral("requestToken")).toString() != token)
                        return;  // another surface's create
                    QObject::disconnect(*conn);
                    respond(McpRecipeJson::createdResponse(recipeId, recipe, settings,
                                                               QStringLiteral("Clone failed (source recipe not found?)")));
                });
            recipeStorage->requestCloneRecipe(sourceId, name, token);
        },
        "settings", McpTierCore);

    // recipe_archive — retire (or restore); delete only for unused recipes.
    registry->registerAsyncTool(
        "recipe_archive",
        "Archive a recipe (it leaves the pickers and idle pills but stays readable — shots keep "
        "their provenance; a used recipe can never be hard-deleted, same rule as coffee bags). "
        "Pass restore=true to unarchive. Pass delete=true to permanently delete a recipe that "
        "has no shots (fails if any shot references it).",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}}},
                {"restore", QJsonObject{{"type", "boolean"}, {"description", "Unarchive instead"}}},
                {"delete", QJsonObject{{"type", "boolean"},
                    {"description", "Hard-delete (only recipes with zero shots)"}}}
            }},
            {"required", QJsonArray{"recipeId"}}
        },
        [recipeStorage, mainController, settings](const QJsonObject& args,
                                                  std::function<void(QJsonObject)> respond) {
            if (!recipeStorage) {
                respond(QJsonObject{{"error", "Recipe storage not available"}});
                return;
            }
            const qint64 recipeId = args["recipeId"].toInteger();
            if (recipeId <= 0) {
                respond(QJsonObject{{"error", "Valid recipeId is required"}});
                return;
            }
            const bool restore = args["restore"].toBool();
            const bool hardDelete = args["delete"].toBool();

            // Leaving the recipe you're deleting/archiving: deactivate first
            // so the selection can't point at a hidden/removed row.
            if (!restore && settings && settings->dye()->activeRecipeId() == recipeId
                && mainController)
                mainController->deactivateRecipe();

            if (hardDelete) {
                auto conn = std::make_shared<QMetaObject::Connection>();
                *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeDeleted, qApp,
                    [conn, recipeId, respond](qint64 deletedId, bool success) {
                        if (deletedId != recipeId)
                            return;
                        QObject::disconnect(*conn);
                        if (success)
                            respond(QJsonObject{{"deleted", true}, {"recipeId", recipeId}});
                        else
                            respond(QJsonObject{{"error",
                                "Delete refused — the recipe has shots (archive it instead) or was not found"}});
                    });
                recipeStorage->requestDeleteRecipe(recipeId);
                return;
            }
            auto conn = std::make_shared<QMetaObject::Connection>();
            // A restore can now be REFUSED because an active recipe took the name
            // while this one was archived. Reporting that as "not found" is a lie
            // an assistant acts on — it concludes the recipe was deleted and stops,
            // when the fix is to rename the other one.
            auto reasonConn = std::make_shared<QMetaObject::Connection>();
            auto failReason = std::make_shared<QString>();
            *reasonConn = QObject::connect(recipeStorage, &RecipeStorage::recipeUpdateFailed, qApp,
                [reasonConn, recipeId, failReason](qint64 failedId, const QString& reason) {
                    if (failedId == recipeId)
                        *failReason = reason;
                });
            *conn = QObject::connect(recipeStorage, &RecipeStorage::recipeUpdated, qApp,
                [conn, reasonConn, recipeId, restore, respond, failReason](qint64 updatedId, bool success) {
                    if (updatedId != recipeId)
                        return;
                    QObject::disconnect(*conn);
                    QObject::disconnect(*reasonConn);
                    if (success)
                        respond(QJsonObject{{restore ? "restored" : "archived", true},
                                            {"recipeId", recipeId}});
                    else if (*failReason == QLatin1String("nameInUse"))
                        respond(QJsonObject{{"error", QString("Recipe %1 cannot be restored: an active "
                            "recipe already uses its name — rename that one first").arg(recipeId)}});
                    else if (const auto waterFailure = WaterAmount::validationResponse(*failReason); !waterFailure.isEmpty())
                        respond(waterFailure);
                    else
                        respond(QJsonObject{{"error", QString("Recipe %1 not found").arg(recipeId)}});
                });
            if (restore)
                recipeStorage->requestUnarchiveRecipe(recipeId);
            else
                recipeStorage->requestArchiveRecipe(recipeId);
        },
        "settings", McpTierCore);

    // recipe_activate — the pill-tap equivalent (single shared path).
    registry->registerAsyncTool(
        "recipe_activate",
        "Activate a recipe: loads its profile, selects the linked bag (even when that bag is "
        "finished — a stale recipe activates fully with its own grind; a bean-less recipe "
        "clears the active bag) and the "
        "equipment package, applies dose/yield/temperature and the recipe's own grind, "
        "applies the steam block, and warms the steam heater when the drink has milk. Exactly "
        "what tapping the recipe's pill on the idle screen does.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}, {"description", "Recipe ID (from recipe_list)"}}}
            }},
            {"required", QJsonArray{"recipeId"}}
        },
        [mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!mainController) {
                respond(QJsonObject{{"error", "Controller not available"}});
                return;
            }
            const qint64 recipeId = args["recipeId"].toInteger();
            if (recipeId <= 0) {
                respond(QJsonObject{{"error", "Valid recipeId is required"}});
                return;
            }
            // Latch WHY before the terminal signal arrives. recipeActivationFailed
            // is emitted immediately before every recipeActivated(id, false), so
            // by the time the handler below runs the reason is already here.
            // Without it this tool reports "not found or activation failed" for
            // a recipe that exists and whose only problem is a namable missing
            // profile — the caller is an AI agent that can act on the title, and
            // telling it nothing is the failure this whole change is about.
            auto missingProfile = std::make_shared<QString>();
            auto failConn = std::make_shared<QMetaObject::Connection>();
            *failConn = QObject::connect(mainController, &MainController::recipeActivationFailed,
                qApp, [failConn, recipeId, missingProfile](qint64 failedId, const QString&,
                                                           const QString& missingProfileTitle) {
                    if (failedId != recipeId)
                        return;
                    QObject::disconnect(*failConn);
                    *missingProfile = missingProfileTitle;
                });
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = QObject::connect(mainController, &MainController::recipeActivated, qApp,
                [conn, failConn, recipeId, respond, missingProfile](qint64 activatedId, bool success) {
                    if (activatedId != recipeId)
                        return;
                    QObject::disconnect(*conn);
                    QObject::disconnect(*failConn);
                    if (success) {
                        respond(QJsonObject{{"activated", true}, {"recipeId", recipeId}});
                    } else if (!missingProfile->isEmpty()) {
                        respond(QJsonObject{{"error",
                            QString("Recipe %1 names profile \"%2\", which is not installed and the "
                                    "recipe carries no stored copy of it. Pick an installed profile "
                                    "for the recipe, or import that profile.")
                                .arg(recipeId).arg(*missingProfile)}});
                    } else {
                        respond(QJsonObject{{"error", QString("Recipe %1 not found or activation failed").arg(recipeId)}});
                    }
                });
            mainController->activateRecipe(recipeId);
        },
        "control", McpTierCore);
}
