// MCP tools for recipes: thin calls to the recipe service the app's screens use.

#include "mcprecipejson.h"
#include "mcpservices.h"
#include "mcptoolregistry.h"
#include "../controllers/profilemanager.h"
#include "../core/recipeeditfields.h"
#include "../core/yieldspec.h"
#include "../history/recipestorage.h"
#include "../profile/temperatureranges.h"
#include "rep_bagservice_source.h"
#include "rep_recipecontextservice_source.h"
#include "rep_recipeservice_source.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

using McpRecipeJson::recipeToJson;
using Respond = std::function<void(QJsonObject)>;

QString compactJson(const QJsonObject& block)
{
    return QString::fromUtf8(QJsonDocument(block).toJson(QJsonDocument::Compact));
}

// Runs one recipe service operation; `done` gets the result of a successful one.
void runRecipeOperation(RecipeStateSource* recipes, const QString& operation, qint64 recipeId,
                        const QVariantMap& fields, const QVariantMap& expected, const Respond& respond,
                        const std::function<QJsonObject(qint64, const QVariantMap&)>& done)
{
    mcpCallService(recipes, &RecipeStateSource::operationCompleted,
        [=](const QString& requestId) { recipes->execute(requestId, operation, recipeId, fields, expected); },
        [=](const QString&, bool success, qint64 resultId, const QString& reason, const QVariantMap& result) {
            respond(success ? done(resultId, result) : McpRecipeJson::failureResponse(operation, reason, result));
        });
}

// The stored recipe, or an error to the caller.
void withStoredRecipe(RecipeStateSource* recipes, qint64 recipeId, const Respond& respond,
                      const std::function<void(const QVariantMap&)>& done)
{
    mcpCallService(recipes, &RecipeStateSource::recipeResult,
        [=](const QString& requestId) { recipes->requestRecipe(requestId, recipeId); },
        [=](qint64, const QVariantMap& recipe, const QString& reason) {
            if (recipe.isEmpty())
                respond(QJsonObject{{"error", reason.isEmpty() ? QString("Recipe %1 not found").arg(recipeId)
                    : QString("Recipe %1 could not be read: %2").arg(recipeId).arg(reason)}});
            else
                done(recipe);
        });
}

// Storage drops an unknown bag and saves the rest, but here the bag is the only way to name
// the bean, so say so instead.
void withKnownBag(BagStateSource* bags, qint64 bagId, const Respond& respond, const std::function<void()>& done)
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

void createRecipe(const McpServices& services, ProfileManager* profiles, const QVariantMap& fields,
                  const Respond& respond)
{
    QVariantMap blank = Recipe().editableSnapshot();
    blank.remove("archived");
    QVariantMap recipe = blank;
    recipe.insert(recipeFieldsOver(blank, fields, profiles));
    withKnownBag(services.bags, recipe.value("bagId").toLongLong(), respond, [=] {
        runRecipeOperation(services.recipes, "create", 0, recipe, {}, respond,
            [=](qint64, const QVariantMap& created) { return recipeToJson(created, 0, profiles); });
    });
}

// Only keys present in `args` land in the map.
QVariantMap recipeFieldsFromArgs(const QJsonObject& args)
{
    QVariantMap fields;
    if (args.contains("name"))
        fields.insert("name", args["name"].toString().trimmed());
    // The retired bean keys go along so the service can say what replaced them.
    for (const QString& key : QStringList{"profileTitle", "grindPinned", "drinkType"}
                                  + RecipeEditFields::retiredBeanKeys()) {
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
    // One value and its mode, so writing either key replaces the other. 0 clears it.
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
        fields.insert("steamJson", compactJson(args["steam"].toObject()));
    if (args.contains("hotWater"))
        fields.insert("hotWaterJson", compactJson(McpRecipeJson::hotWaterBlockFromMcp(args["hotWater"].toObject())));
    return fields;
}

// Refuses arguments that carry both yields, of which a recipe holds one.
bool twoYields(const QJsonObject& args, const Respond& respond)
{
    if (!args.contains("yieldG") || !args.contains("yieldRatio"))
        return false;
    respond(QJsonObject{{"error", "Send yieldG or yieldRatio, not both: a recipe holds one of them"}});
    return true;
}

QJsonObject steamBlockSchema()
{
    return QJsonObject{
        {"type", "object"},
        {"description", "Steam block. The selected pitcher controls heat in recipe mode."},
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
            {"flow", QJsonObject{{"type", "integer"},
                {"description", "Steam flow in the machine's stored unit (hundredths of mL/s), "
                                "matching the pitcher preset's flow field"}}},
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
                                "(matches the water_vessel tool's volumeMl)"}}},
            {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"weight", "volume"}}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"},
                {"description", "Hot-water flow in mL/s, matching the water_vessel tool's "
                                "flowMlPerSec field"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", HotWaterTemperature::kMinC}, {"maximum", HotWaterTemperature::kMaxC}}},
            {"order", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"before", "after"}},
                {"description", "'before' = water first (long black), 'after' = water last "
                                "(Americano). Defaults to 'after'."}}}
        }}
    };
}

} // namespace

void registerRecipeTools(McpToolRegistry* registry, const McpServices& services, ProfileManager* profiles)
{
    RecipeStateSource* recipes = services.recipes;
    // No real offset is this large, and every likely brew temperature is larger.
    constexpr double kMaxOffsetC = 50.0;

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
        [recipes, profiles](const QJsonObject& args, Respond respond) {
            const bool includeArchived = args["includeArchived"].toBool();
            const auto answer = [=] {
                if (!recipes->inventoryReady()) {
                    respond(QJsonObject{{"error", recipes->errorMessage()}});
                    return;
                }
                QJsonArray list;
                for (const QVariant& row : recipes->recipes() + (includeArchived ? recipes->archivedRecipes() : QVariantList()))
                    list.append(recipeToJson(row.toMap(), recipes->activeRecipeId(), profiles));
                respond(QJsonObject{{"recipes", list}, {"count", list.size()}});
            };
            // A change still being read back would be missing from the list.
            if (recipes->loading())
                QObject::connect(recipes, &RecipeStateSource::loadingChanged, recipes, answer, Qt::SingleShotConnection);
            else
                answer();
        },
        "read", McpTierCore);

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
        [recipes, profiles](const QJsonObject& args, Respond respond) {
            withStoredRecipe(recipes, args["recipeId"].toInteger(), respond, [=](const QVariantMap& recipe) {
                respond(recipeToJson(recipe, recipes->activeRecipeId(), profiles));
            });
        },
        "read", McpTierCore);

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
                    {"enum", QJsonArray::fromStringList(Recipe::drinkTypes())},
                    {"description", "The drink this recipe makes. Presentation only; derived from the blocks when omitted"}}},
                {"bagId", QJsonObject{{"type", "integer"},
                    {"description", "Coffee bag this recipe is made with (bag action=list); it is the recipe's bean"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}, {"description", "Equipment package id (equipment action=list)"}}},
                {"doseG", QJsonObject{{"type", "number"}}},
                {"yieldG", QJsonObject{{"type", "number"},
                    {"description", "Absolute yield in grams. Replaces any stored yieldRatio; sending both is rejected; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"},
                    {"description", "Yield as a multiple of dose (2.0 = 1:2, clamped 0.5-100). Replaces any stored yieldG; 0 clears"}}},
                {"tempOffsetC", QJsonObject{{"type", "number"}, {"minimum", -kMaxOffsetC}, {"maximum", kMaxOffsetC},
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
        [services, profiles](const QJsonObject& args, Respond respond) {
            if (!twoYields(args, respond))
                createRecipe(services, profiles, recipeFieldsFromArgs(args), respond);
        },
        "settings", McpTierCore);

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
                    {"enum", QJsonArray::fromStringList(Recipe::drinkTypes())}}},
                {"bagId", QJsonObject{{"type", "integer"},
                    {"description", "Re-point the recipe at this coffee bag (bag action=list)"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}}},
                {"doseG", QJsonObject{{"type", "number"}}},
                {"yieldG", QJsonObject{{"type", "number"},
                    {"description", "Absolute yield in grams. Replaces any stored yieldRatio — the anchor is one field; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"},
                    {"description", "Yield as a multiple of dose (2.0 = 1:2, clamped 0.5-100). Replaces any stored yieldG; 0 clears"}}},
                {"tempOffsetC", QJsonObject{{"type", "number"}, {"minimum", -kMaxOffsetC}, {"maximum", kMaxOffsetC},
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
        [services, recipes, profiles](const QJsonObject& args, Respond respond) {
            if (twoYields(args, respond))
                return;
            const QVariantMap fields = recipeFieldsFromArgs(args);
            withKnownBag(services.bags, fields.value("bagId").toLongLong(), respond, [=] {
                withStoredRecipe(recipes, args["recipeId"].toInteger(), respond, [=](const QVariantMap& stored) {
                    runRecipeOperation(recipes, "update", stored.value("id").toLongLong(),
                        recipeFieldsOver(stored, fields, profiles), Recipe::editableSnapshot(stored), respond,
                        [](qint64 id, const QVariantMap&) {
                            return QJsonObject{{"updated", true}, {"recipeId", id}};
                        });
                });
            });
        },
        "settings", McpTierCore);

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
                    {"description", "Keep the saved steam block for a milk drink. False removes it."}}}
            }},
            {"required", QJsonArray{"shotId", "name"}}
        },
        [services, profiles](const QJsonObject& args, Respond respond) {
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
                    QJsonObject steam = QJsonDocument::fromJson(fields.value("steamJson").toString().toUtf8()).object();
                    if (args.contains("hasMilk"))
                        steam["hasMilk"] = args["hasMilk"];
                    // The pitcher that was selected is not an espresso's ingredient.
                    fields.insert("steamJson", steam["hasMilk"].toBool() ? compactJson(steam) : QString());
                    createRecipe(services, profiles, fields, respond);
                });
        },
        "settings", McpTierCore);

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
        [recipes, profiles](const QJsonObject& args, Respond respond) {
            runRecipeOperation(recipes, "clone", args["recipeId"].toInteger(),
                {{"name", args["name"].toString().trimmed()}}, {}, respond,
                [=](qint64, const QVariantMap& clone) { return recipeToJson(clone, 0, profiles); });
        },
        "settings", McpTierCore);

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
        [recipes](const QJsonObject& args, Respond respond) {
            const qint64 recipeId = args["recipeId"].toInteger();
            const auto done = [](const char* key) {
                return [key](qint64 id, const QVariantMap&) { return QJsonObject{{key, true}, {"recipeId", id}}; };
            };
            if (args["delete"].toBool()) {
                runRecipeOperation(recipes, "delete", recipeId, {}, {}, respond, done("deleted"));
                return;
            }
            const bool restore = args["restore"].toBool();
            withStoredRecipe(recipes, recipeId, respond, [=](const QVariantMap& stored) {
                runRecipeOperation(recipes, restore ? "restore" : "archive", recipeId, {},
                                   Recipe::editableSnapshot(stored), respond, done(restore ? "restored" : "archived"));
            });
        },
        "settings", McpTierCore);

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
        [recipes](const QJsonObject& args, Respond respond) {
            runRecipeOperation(recipes, "activate", args["recipeId"].toInteger(), {}, {}, respond,
                [](qint64 id, const QVariantMap&) { return QJsonObject{{"activated", true}, {"recipeId", id}}; });
        },
        "control", McpTierCore);
}
