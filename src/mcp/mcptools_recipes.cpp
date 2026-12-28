// MCP tools for recipes: thin calls to the recipe service the app's screens use.

#include "mcpbagjson.h"
#include "mcpdrinkblocks.h"
#include "mcprecipejson.h"
#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../controllers/profilemanager.h"
#include "../core/recipeeditfields.h"
#include "../history/recipestorage.h"
#include "../profile/temperatureranges.h"
#include "rep_bagservice_source.h"
#include "rep_recipecontextservice_source.h"
#include "rep_recipeservice_source.h"

#include <QJsonArray>
#include <QJsonObject>

namespace {

using McpRecipeJson::recipeToJson;

// The stored recipe, or an error to the caller.
void withStoredRecipe(RecipeStateSource* recipes, qint64 recipeId, const McpRespond& respond,
                      const std::function<void(const QVariantMap&)>& done)
{
    mcpCallService(recipes, &RecipeStateSource::recipeResult,
        [=](const QString& requestId) { recipes->requestRecipe(requestId, recipeId); },
        [=](qint64, const QVariantMap& recipe, const QString& reason) {
            if (recipe.isEmpty())
                respond(QJsonObject{{"error", reason == QLatin1String("notFound") ? QString("Recipe %1 not found").arg(recipeId)
                    : QString("Recipe %1 could not be read: %2").arg(recipeId).arg(reason)}});
            else
                done(recipe);
        });
}

void answerRecipe(const McpServices& services, qint64 recipeId, const McpRespond& respond)
{
    withStoredRecipe(services.recipes, recipeId, respond, [=](const QVariantMap& recipe) {
        respond(recipeToJson(recipe, services.recipes->activeRecipeId(), services.profileManager));
    });
}

// Runs one recipe service operation and answers with the recipe as it now is.
void runRecipeOperation(const McpServices& services, const QString& operation, qint64 recipeId,
                        const QVariantMap& fields, const QVariantMap& expected, const McpRespond& respond)
{
    RecipeStateSource* recipes = services.recipes;
    mcpCallService(recipes, &RecipeStateSource::operationCompleted,
        [=](const QString& requestId) { recipes->execute(requestId, operation, recipeId, fields, expected); },
        [=](const QString&, bool success, qint64 resultId, const QString& reason, const QVariantMap& result) {
            if (!success)
                respond(McpRecipeJson::failureResponse(operation, reason, result));
            else if (operation == QLatin1String("delete"))
                respond(QJsonObject{{"deleted", true}, {"recipeId", resultId}});
            else
                answerRecipe(services, resultId, respond);
        });
}

// Storage drops an unknown bag and saves the rest, but here the bag is the only way to name
// the bean, so say so instead.
void withKnownBag(BagStateSource* bags, qint64 bagId, const McpRespond& respond, const std::function<void()>& done)
{
    if (bagId <= 0) {
        done();
        return;
    }
    mcpCallService(bags, &BagStateSource::bagResult,
        [=](const QString& requestId) { bags->requestBag(requestId, bagId); },
        [=](qint64, bool success, const QVariantMap&, const QString&) {
            if (success)
                done();
            else
                respond(QJsonObject{{"error", QString("bagId %1 is not a bag (bag action=list)").arg(bagId)}});
        });
}

// `fields` over `stored`, with what the wizard also fills in: an installed profile carries no
// embedded copy, and the drink type follows a new profile.
QVariantMap recipeFieldsOver(const QVariantMap& stored, QVariantMap fields, ProfileManager* profiles)
{
    const QString title = fields.value("profileTitle", stored.value("profileTitle")).toString();
    if (title != stored.value("profileTitle").toString()) {
        if (!fields.contains("profileJson"))
            fields.insert("profileJson", QString());
        if (!fields.contains("drinkType"))
            fields.insert("drinkType", QString());
    }
    QVariantMap merged = stored;
    merged.insert(fields);
    if (merged.value("drinkType").toString().isEmpty())
        fields.insert("drinkType", RecipeEditFields::drinkType(merged, profiles->beverageTypeForTitle(title)));
    return fields;
}

void createRecipe(const McpServices& services, const QVariantMap& fields, const McpRespond& respond)
{
    QVariantMap blank = Recipe().editableSnapshot();
    blank.remove("archived");
    QVariantMap recipe = blank;
    recipe.insert(recipeFieldsOver(blank, fields, services.profileManager));
    withKnownBag(services.bags, recipe.value("bagId").toLongLong(), respond, [=] {
        runRecipeOperation(services, "create", 0, recipe, {}, respond);
    });
}

void createRecipeFromShot(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    RecipeContextStateSource* context = services.recipeContext;
    mcpCallService(context, &RecipeContextStateSource::historyCompleted,
        [=](const QString& requestId) {
            context->requestHistory(requestId, "shot", {{"shotId", args["shotId"].toInteger()}});
        },
        [=](const QString&, bool success, const QVariantMap& shot, const QString& reason) {
            if (!success) {
                respond(QJsonObject{{"error", QString("Shot %1 could not be read: %2")
                                                  .arg(args["shotId"].toInteger()).arg(reason)}});
                return;
            }
            QVariantMap fields = shot.value("recipeFields").toMap();
            fields.insert("name", args["name"].toString().trimmed());
            QJsonObject steam = McpDrinkBlocks::toShown(fields.value("steamJson").toString(), McpDrinkBlocks::kSteam);
            if (args.contains("hasMilk"))
                steam["hasMilk"] = args["hasMilk"];
            // The pitcher that was selected is not an espresso's ingredient.
            fields.insert("steamJson", steam["hasMilk"].toBool() ? McpDrinkBlocks::toStored(steam, McpDrinkBlocks::kSteam)
                                                                 : QString());
            createRecipe(services, fields, respond);
        });
}

// Only keys present in `args` land in the map. False after answering the caller why not.
bool recipeFieldsFromArgs(const QJsonObject& args, QVariantMap& fields, const McpRespond& respond)
{
    if (const QString error = McpBagJson::addYield(args, &fields); !error.isEmpty()) {
        respond(QJsonObject{{"error", error}});
        return false;
    }
    if (args.contains("name"))
        fields.insert("name", args["name"].toString().trimmed());
    for (const auto& [argument, field] : {std::pair{"profileTitle", "profileTitle"}, std::pair{"drinkType", "drinkType"},
                                          std::pair{"grinderSetting", "grindPinned"}}) {
        if (args.contains(QLatin1String(argument)))
            fields.insert(QLatin1String(field), args[QLatin1String(argument)].toString());
    }
    if (args.contains("bagId"))
        fields.insert("bagId", args["bagId"].toInteger());
    if (args.contains("equipmentId"))
        fields.insert("equipmentId", args["equipmentId"].toInteger());
    if (args.contains("rpm"))
        fields.insert("rpmPinned", args["rpm"].toInteger());
    if (args.contains("doseG"))
        fields.insert("doseG", args["doseG"].toDouble());
    if (args.contains("tempOffsetC"))
        fields.insert("tempOffsetC", args["tempOffsetC"].toDouble());
    if (args.contains("steam"))
        fields.insert("steamJson", McpDrinkBlocks::toStored(args["steam"].toObject(), McpDrinkBlocks::kSteam));
    if (args.contains("hotWater"))
        fields.insert("hotWaterJson", McpDrinkBlocks::toStored(args["hotWater"].toObject(), McpDrinkBlocks::kHotWater));
    return true;
}

QJsonObject steamBlockSchema()
{
    return QJsonObject{
        {"type", "object"},
        {"description", "Steam block, with the values of a steam_pitcher preset"},
        {"properties", QJsonObject{
            {"hasMilk", QJsonObject{{"type", "boolean"}}},
            {"milkWeightG", QJsonObject{{"type", "number"}}},
            {"heaterOff", QJsonObject{{"type", "boolean"},
                {"description", "The built-in Heater off entry was chosen; mutually "
                                "exclusive with the pitcher fields"}}},
            {"waitForShot", QJsonObject{{"type", "boolean"},
                {"description", "Delay pitcher heating until the first espresso shot in recipe mode (default false)"}}},
            {"pitcherName", QJsonObject{{"type", "string"}}},
            {"durationSec", QJsonObject{{"type", "integer"}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"}, {"minimum", 0.4}, {"maximum", 2.5}}},
            {"secPerGramMilk", QJsonObject{{"type", "number"}, {"description", "Steam time per gram of milk; 0 = use durationSec"}}},
            {"pitcherWeightG", QJsonObject{{"type", "number"}, {"description", "The pitcher's empty weight"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", SteamTemperature::kMinC}, {"maximum", SteamTemperature::kMaxC}}}
        }}
    };
}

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
                                "(matches the preset tool's volumeMl)"}}},
            {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"weight", "volume"}}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"},
                {"description", "Hot-water flow in mL/s, matching the preset tool's "
                                "flowMlPerSec field"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", HotWaterTemperature::kMinC}, {"maximum", HotWaterTemperature::kMaxC}}},
            {"order", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"before", "after"}},
                {"description", "'before' = water first (long black), 'after' = water last "
                                "(Americano). Defaults to 'after'."}}}
        }}
    };
}

} // namespace

void registerRecipeTools(McpToolRegistry* registry, const McpServices& services)
{
    using namespace McpRegistryHelpers;
    ProfileManager* profiles = services.profileManager;
    RecipeContextStateSource* context = services.recipeContext;
    RecipeStateSource* recipes = services.recipes;
    // No real offset is this large, and every likely brew temperature is larger.
    constexpr double kMaxOffsetC = 50.0;

    const auto archiveAction = [=](const char* name) {
        return asyncAction(name, "settings", [=](const QJsonObject& args, McpRespond respond) {
            withStoredRecipe(recipes, args["recipeId"].toInteger(), respond, [=](const QVariantMap& stored) {
                runRecipeOperation(services, name, stored.value("id").toLongLong(), {},
                                   Recipe::editableSnapshot(stored), respond);
            });
        }).needs({"recipeId"});
    };

    const QVector<McpToolAction> recipeActions{
        asyncAction("list", "read", [=](const QJsonObject& args, McpRespond respond) {
            const bool includeArchived = args["includeArchived"].toBool();
            const auto answer = [=] {
                if (!recipes->inventoryReady()) {
                    respond(QJsonObject{{"error", recipes->errorMessage()}});
                    return;
                }
                QJsonArray list;
                for (const QVariant& row : recipes->recipes() + (includeArchived ? recipes->archivedRecipes() : QVariantList()))
                    list.append(recipeToJson(row.toMap(), recipes->activeRecipeId(), profiles));
                const qint64 autoLoadId = context->preferences().value("autoLoadRecipeId").toLongLong();
                respond(QJsonObject{{"recipes", list}, {"count", list.size()},
                                    {"autoLoadRecipeId", autoLoadId > 0 ? QJsonValue(autoLoadId) : QJsonValue()}});
            };
            // A change still being read back would be missing from the list.
            if (recipes->loading())
                QObject::connect(recipes, &RecipeStateSource::loadingChanged, recipes, answer, Qt::SingleShotConnection);
            else
                answer();
        }),
        asyncAction("get", "read", [=](const QJsonObject& args, McpRespond respond) {
            answerRecipe(services, args["recipeId"].toInteger(), respond);
        }).needs({"recipeId"}),
        asyncAction("activate", "control", [=](const QJsonObject& args, McpRespond respond) {
            runRecipeOperation(services, "activate", args["recipeId"].toInteger(), {}, {}, respond);
        }).needs({"recipeId"}),
        asyncAction("create", "settings", [=](const QJsonObject& args, McpRespond respond) {
            QVariantMap fields;
            if (recipeFieldsFromArgs(args, fields, respond))
                createRecipe(services, fields, respond);
        }).needs({"name"}),
        asyncAction("create_from_shot", "settings", [=](const QJsonObject& args, McpRespond respond) {
            createRecipeFromShot(services, args, respond);
        }).needs({"shotId", "name"}),
        asyncAction("clone", "settings", [=](const QJsonObject& args, McpRespond respond) {
            runRecipeOperation(services, "clone", args["recipeId"].toInteger(),
                               {{"name", args["name"].toString().trimmed()}}, {}, respond);
        }).needs({"recipeId", "name"}),
        asyncAction("update", "settings", [=](const QJsonObject& args, McpRespond respond) {
            QVariantMap fields;
            if (!recipeFieldsFromArgs(args, fields, respond))
                return;
            withKnownBag(services.bags, fields.value("bagId").toLongLong(), respond, [=] {
                withStoredRecipe(recipes, args["recipeId"].toInteger(), respond, [=](const QVariantMap& stored) {
                    runRecipeOperation(services, "update", stored.value("id").toLongLong(),
                        recipeFieldsOver(stored, fields, profiles), Recipe::editableSnapshot(stored), respond);
                });
            });
        }).needs({"recipeId"}),
        asyncAction("auto_load", "settings", [=](const QJsonObject& args, McpRespond respond) {
            const qint64 recipeId = args["recipeId"].toInteger();
            const auto choose = [=] {
                mcpCallService(context, &RecipeContextStateSource::preferenceCompleted,
                    [=](const QString& id) {
                        context->setPreference(id, "autoLoadRecipeId", recipeId > 0 ? recipeId : -1, context->revision());
                    },
                    [=](const QString&, bool success, const QVariantMap&, const QString& reason) {
                        respond(success ? QJsonObject{{"success", true}, {"autoLoadRecipeId", recipeId > 0 ? QJsonValue(recipeId) : QJsonValue()}}
                                        : QJsonObject{{"error", reason}});
                    });
            };
            if (recipeId <= 0)
                choose();
            else
                withStoredRecipe(recipes, recipeId, respond, [=](const QVariantMap& recipe) {
                    if (recipe.value("archived").toBool())
                        respond({{"error", "Recipe is archived; restore it first"}});
                    else
                        choose();
                });
        }).needs({"recipeId"}),
        archiveAction("archive"),
        archiveAction("restore"),
        asyncAction("delete", "settings", [=](const QJsonObject& args, McpRespond respond) {
            runRecipeOperation(services, "delete", args["recipeId"].toInteger(), {}, {}, respond);
        }).needs({"recipeId"}).confirm(QStringLiteral("Delete a recipe permanently")),
    };

    registry->registerActionTool(
        "recipe",
        "Recipes: the whole drink, i.e. profile, coffee bag, equipment, dose, yield, temperature, grind and steam or hot "
        "water. list is most recent first; isActive marks what the machine is set up for. activate does "
        "what tapping the recipe's pill does. archive hides a recipe; delete works only on one with no shots. "
        "auto_load picks the recipe the app returns to on start, wake and inactivity; 0 picks none. Field rules: "
        "get_agent_file topic \"recipe\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"recipeId", QJsonObject{{"type", "integer"}, {"description", "Recipe id from action=list"}}},
                {"includeArchived", QJsonObject{{"type", "boolean"}, {"description", "list only: also list archived recipes"}}},
                {"shotId", QJsonObject{{"type", "integer"}, {"description", "create_from_shot only: the shot to save"}}},
                {"hasMilk", QJsonObject{{"type", "boolean"},
                    {"description", "create_from_shot only: true keeps the shot's steam block, false removes it"}}},
                {"name", QJsonObject{{"type", "string"}, {"description", "Recipe name"}}},
                {"profileTitle", QJsonObject{{"type", "string"},
                    {"description", "Installed profile title. Omit only for a hot-water-only recipe (hotWater.hasWater true)"}}},
                {"drinkType", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray::fromStringList(Recipe::drinkTypes())},
                    {"description", "Presentation only; worked out from the profile and blocks when omitted"}}},
                {"bagId", QJsonObject{{"type", "integer"},
                    {"description", "The recipe's bean (bag action=list)"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}, {"description", "Equipment package id (equipment action=list)"}}},
                {"doseG", QJsonObject{{"type", "number"}}},
                {"yieldG", QJsonObject{{"type", "number"},
                    {"description", "Absolute yield in grams. Replaces yieldRatio; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"},
                    {"description", "Yield as a multiple of dose (2.0 = 1:2, clamped 0.5-100). Replaces yieldG; 0 clears"}}},
                {"tempOffsetC", QJsonObject{{"type", "number"}, {"minimum", -kMaxOffsetC}, {"maximum", kMaxOffsetC},
                    {"description", "Celsius added to the profile's own temperature; 0 clears"}}},
                {"grinderSetting", QJsonObject{{"type", "string"}, {"description", "The recipe's own grind; '' clears"}}},
                {"rpm", QJsonObject{{"type", "integer"}, {"description", "The recipe's own grinder rpm; 0 = unset"}}},
                {"steam", steamBlockSchema()},
                {"hotWater", hotWaterBlockSchema()}
            }}
        },
        recipeActions, McpTierCore);
}
