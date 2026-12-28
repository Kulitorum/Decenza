// MCP tools for coffee bags: thin calls to the bag and bean services the app's screens use.

#include "mcpbagjson.h"
#include "mcpservices.h"
#include "mcptoolregistry.h"
#include "../core/beanimagekey.h"
#include "../core/coffeebagfields.h"
#include "../core/pagefetchfailure.h"
#include "../history/coffeebagstorage.h"
#include "../network/beanbase_blob.h"
#include "rep_bagservice_source.h"
#include "rep_beanuiservice_source.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

namespace {

using McpBagJson::bagToJson;

// The arguments held as columns, each read as the type the service takes.
QVariantMap bagColumns(const QJsonObject& args)
{
    QVariantMap fields;
    for (const char* key : {"roasterName", "coffeeName", "roastDate", "roastLevel", "frozenDate",
                            "defrostDate", "openedDate", "storageHint", "notes"})
        if (args.contains(QLatin1String(key)))
            fields.insert(QLatin1String(key), args[QLatin1String(key)].toString().trimmed());
    if (args.contains("doseWeightG"))
        fields.insert("doseWeightG", args["doseWeightG"].toDouble());
    if (args.contains("inInventory"))
        fields.insert("inInventory", args["inInventory"].toBool());
    return fields;
}

// The arguments held in the Bean Base entry, where "" clears one. A number has no "", so its
// 0 does that.
QVariantMap bagDetails(const QJsonObject& args)
{
    static const QSet<QString> kColumns{"roasterName", "roastName", "degree"};
    QVariantMap details;
    for (const QString& key : BeanBaseBlob::editableKeys())
        if (!kColumns.contains(key) && args.contains(key))
            details.insert(key, args[key].isDouble() && args[key].toDouble() == 0
                                    ? QString() : args[key].toVariant().toString());
    return details;
}

// Why these arguments cannot go on a bag of this kind; empty when they can.
QString bagArgumentError(const QJsonObject& args, bool tea)
{
    const QJsonObject entry = args["beanBase"].toObject();
    if (!entry.isEmpty() && entry["id"].toVariant().toString().isEmpty())
        return "beanBase must carry a non-empty id (pass a bean_search result's beanBase)";
    QStringList teaOnly;
    if (!tea)
        for (const QString& key : CoffeeBag::teaOnlyKeys())
            if (args.contains(key))
                teaOnly << key;
    return teaOnly.isEmpty() ? QString()
        : teaOnly.join(", ") + " only apply to tea bags, and a bag's kind is set when it is created";
}

// `fields` with the beanBase argument linked and the details merged into the entry, as the bag
// editor does it. `stored` is the bag being edited, empty for a new one.
void addBeanBase(QVariantMap& fields, const QVariantMap& stored, const QJsonObject& args)
{
    if (args.contains("beanBase")) {
        const QJsonObject entry = args["beanBase"].toObject();
        fields.insert("beanBaseId", entry["id"].toVariant().toString());
        fields.insert("beanBaseData", BeanBaseBlob::serializeBlob(entry));
    }
    const auto value = [&](const char* key) {
        return fields.value(QLatin1String(key), stored.value(QLatin1String(key))).toString();
    };
    fields.insert("beanBaseData", BeanBaseBlob::mergeEditorDetails(value("beanBaseData"), bagDetails(args),
                                                                  value("roasterName"), value("coffeeName"),
                                                                  value("roastLevel")));
}

QString linkOf(const QVariantMap& bag)
{
    return QJsonDocument::fromJson(bag.value("beanBaseData").toString().toUtf8())["link"].toString().trimmed();
}

// The stored bag, or an error to the caller.
void withStoredBag(BagStateSource* bags, qint64 bagId, const McpRespond& respond,
                   const std::function<void(const QVariantMap&)>& done)
{
    mcpCallService(bags, &BagStateSource::bagResult,
        [=](const QString& requestId) { bags->requestBag(requestId, bagId); },
        [=](qint64, bool success, const QVariantMap& bag, const QString& reason) {
            if (success)
                done(bag);
            else
                respond(QJsonObject{{"error", reason == "notFound" ? QString("Bag not found: %1").arg(bagId)
                    : QString("Bag %1 could not be read: %2").arg(bagId).arg(reason)}});
        });
}

// Runs one bag service operation; `done` gets the result of a successful one.
void runBagOperation(BagStateSource* bags, const QString& operation, qint64 bagId, const QVariantMap& fields,
                     const McpRespond& respond, const std::function<void(const QVariantMap&)>& done)
{
    mcpCallService(bags, &BagStateSource::operationCompleted,
        [=](const QString& requestId) { bags->execute(requestId, operation, bagId, fields, {}); },
        [=](const QString&, qint64, bool success, const QVariantMap& result, const QString& reason) {
            if (success) {
                done(result);
                return;
            }
            const QString refusal = result.value("refusal").toString();
            respond(QJsonObject{{"error", !refusal.isEmpty() ? refusal
                : reason == "notFound" ? QString("Bag not found: %1").arg(bagId)
                                       : QString("Bag %1 failed: %2").arg(operation, reason)}});
        });
}

void listBags(BagStateSource* bags, bool includeEmpty, const McpRespond& respond)
{
    mcpCallService(bags, &BagStateSource::inventoryResult,
        [=](const QString& requestId) { bags->refresh(requestId); },
        [=](bool success, const QVariantList& inventory, const QString& reason) {
            const auto answer = [=](bool read, const QVariantList& rows, const QString& failure) {
                if (!read) {
                    respond(QJsonObject{{"error", "Could not read the bags: " + failure}});
                    return;
                }
                QJsonArray list;
                for (const QVariant& row : inventory + rows)
                    list.append(bagToJson(CoffeeBag::fromVariantMap(row.toMap()), bags->activeBagId()));
                respond(QJsonObject{{"bags", list}, {"count", list.size()}});
            };
            if (!success || !includeEmpty)
                answer(success, {}, reason);
            else
                mcpCallService(bags, &BagStateSource::finishedBagsResult,
                    [=](const QString& requestId) { bags->refreshFinished(requestId); }, answer);
        });
}

void createBag(BagStateSource* bags, const QJsonObject& args, const McpRespond& respond)
{
    const QString kind = args["kind"].toString("coffee");
    if (const QString error = bagArgumentError(args, kind == "tea"); !error.isEmpty()) {
        respond(QJsonObject{{"error", error}});
        return;
    }
    QVariantMap fields = bagColumns(args);
    // A linked bag named only by its entry takes the entry's names.
    const QJsonObject entry = args["beanBase"].toObject();
    if (!args.contains("roasterName"))
        fields.insert("roasterName", entry["roasterName"].toString().trimmed());
    if (!args.contains("coffeeName"))
        fields.insert("coffeeName", entry["roastName"].toString().trimmed());
    if (fields["roasterName"].toString().isEmpty() && fields["coffeeName"].toString().isEmpty()) {
        respond(QJsonObject{{"error", "at least one of roasterName / coffeeName is required"}});
        return;
    }
    if (const QString error = McpBagJson::addYield(args, &fields); !error.isEmpty()) {
        respond(QJsonObject{{"error", error}});
        return;
    }
    fields.insert("kind", kind);
    if (!fields.contains("inInventory"))
        fields.insert("inInventory", true);
    addBeanBase(fields, {}, args);
    runBagOperation(bags, "create", 0, fields, respond, [=](const QVariantMap& created) {
        respond(QJsonObject{{"success", true}, {"reused", created.value("reused").toBool()},
                            {"bag", bagToJson(CoffeeBag::fromVariantMap(created), bags->activeBagId())}});
    });
}

void updateBag(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    BagStateSource* bags = services.bags;
    withStoredBag(bags, args["bagId"].toInteger(), respond, [=](const QVariantMap& stored) {
        const qint64 bagId = stored.value("id").toLongLong();
        QVariantMap wanted = bagColumns(args);
        QString error = bagArgumentError(args, CoffeeBag::fromVariantMap(stored).isTea());
        if (error.isEmpty())
            error = McpBagJson::addYield(args, &wanted);
        const bool relink = args.contains("beanBase");
        if (error.isEmpty() && wanted.isEmpty() && !relink && bagDetails(args).isEmpty())
            error = "No fields to update";
        if (!error.isEmpty()) {
            respond(QJsonObject{{"error", error}});
            return;
        }
        // Only what names or describes the bean touches the entry.
        if (relink || !bagDetails(args).isEmpty() || wanted.contains("roasterName")
            || wanted.contains("coffeeName") || wanted.contains("roastLevel"))
            addBeanBase(wanted, stored, args);
        QVariantMap changes = CoffeeBagFields::editChanges(stored, wanted, relink);
        // A freeze without its own thaw is the user freezing the bag now, which keeps an opened
        // bag's portion in use (bag-inventory-view).
        if (!changes.value("frozenDate").toString().isEmpty() && !args.contains("defrostDate"))
            changes.insert("freezeDate", changes.take("frozenDate"));

        const auto reply = [=] {
            withStoredBag(bags, bagId, respond, [=](const QVariantMap& bag) {
                // The photo comes from the product page, so a new link needs a new one.
                if (const QString link = linkOf(bag); !link.isEmpty() && link != linkOf(stored))
                    services.beanUi->invoke(QUuid::createUuid().toString(QUuid::WithoutBraces), "refreshImage",
                        {{"key", BeanImageKey::forBag(bagId, bag.value("beanBaseId").toString())},
                         {"name", bag.value("coffeeName").toString()}, {"url", link}});
                respond(QJsonObject{{"success", true},
                                    {"bag", bagToJson(CoffeeBag::fromVariantMap(bag), bags->activeBagId())}});
            });
        };
        if (changes.isEmpty())
            reply();
        else
            runBagOperation(bags, "update", bagId, changes, respond, [reply](const QVariantMap&) { reply(); });
    });
}

void selectBag(BagStateSource* bags, const QJsonObject& args, const McpRespond& respond)
{
    // Absent is not zero: zero clears the selection, an omitted argument means the caller forgot.
    if (!args.contains("bagId")) {
        respond(QJsonObject{{"error", "bagId is required for action=select (0 clears the selection)"}});
        return;
    }
    const qint64 bagId = args["bagId"].toInteger() > 0 ? args["bagId"].toInteger() : -1;
    runBagOperation(bags, "activate", bagId, {}, respond, [=](const QVariantMap& bag) {
        respond(bagId < 0 ? QJsonObject{{"success", true}, {"message", "Bean selection cleared"}}
                          : QJsonObject{{"success", true},
                                        {"bag", bagToJson(CoffeeBag::fromVariantMap(bag), bags->activeBagId())}});
    });
}

// The bag editor's "Get info from page", without writing: read the page here, let the provider
// fetch one this device cannot read, and look for a page when the bag has none.
void extractBagDetails(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    BeanUiStateSource* beanUi = services.beanUi;
    const QVariantMap capabilities = beanUi->capabilities();
    if (!capabilities.value("configured").toBool()) {
        respond(QJsonObject{{"error", "No AI provider configured"}});
        return;
    }
    withStoredBag(services.bags, args["bagId"].toInteger(), respond, [=](const QVariantMap& bag) {
        const qint64 bagId = bag.value("id").toLongLong();
        const QString blob = bag.value("beanBaseData").toString();
        const QString kind = CoffeeBag::fromVariantMap(bag).isTea() ? "tea" : "coffee";
        const QString stored = linkOf(bag);
        const QString url = args.contains("url") ? args["url"].toString().trimmed()
            : BeanBaseBlob::linkIsUsable(blob, stored) ? stored : QString();
        const auto invoke = [=](const QString& operation, const QVariantMap& arguments,
                                const std::function<void(const QString&, const QVariantMap&, const QString&)>& done) {
            auto id = std::make_shared<QString>();
            mcpCallService(beanUi, &BeanUiStateSource::result,
                [=](const QString& requestId) { *id = requestId; beanUi->invoke(requestId, operation, arguments); },
                [=](const QString&, const QVariantMap& values, const QString& reason) { done(*id, values, reason); });
        };

        if (url.isEmpty()) {
            const QString roaster = bag.value("roasterName").toString(), coffee = bag.value("coffeeName").toString();
            if (!capabilities.value("search").toBool() || roaster.isEmpty() || coffee.isEmpty()) {
                respond(QJsonObject{{"error", stored.isEmpty()
                    ? QString("Bag has no product URL (set one with bag action=update link=...)")
                    : QString("Bag's product URL is dead and no archived copy was found: %1 "
                              "(replace it with bag action=update link=...)").arg(stored)}});
                return;
            }
            // Handed back, never stored: a model's guess becomes a bag's link only when a person says so.
            invoke("findPage", {{"roaster", roaster}, {"coffee", coffee}, {"kind", kind}, {"bagId", bagId}},
                [=](const QString&, const QVariantMap& found, const QString& reason) {
                    respond(reason.isEmpty()
                        ? QJsonObject{{"suggestedUrl", found.value("url").toString()},
                              {"hint", "Not stored. Re-run with url=<that URL> to extract from it, "
                                       "or bag action=update link=<that URL> to keep it."}}
                        : QJsonObject{{"error", reason == "notFound" ? QString("No product page found for that coffee")
                              : QString("Product-page search failed: %1").arg(reason)}});
                });
            return;
        }

        invoke("page", {{"url", url}, {"bagId", bagId}},
            [=](const QString& pageId, const QVariantMap& page, const QString& pageError) {
                if (!pageError.isEmpty() && !(PageFetchFailure::providerFetchMayRead(pageError)
                                              && capabilities.value("extractUrl").toBool())) {
                    respond(QJsonObject{{"error", QString("Page fetch failed: %1%2").arg(pageError,
                        PageFetchFailure::providerFetchMayRead(pageError)
                            ? ", and the configured provider has no web-fetch tool to read it instead" : "")}});
                    return;
                }
                const bool local = pageError.isEmpty();
                const QString text = page.value("text").toString();
                QVariantMap request{{"kind", kind}, {"operationId", pageId}};
                request.insert(local ? "text" : "url", local ? text : url);
                invoke(local ? "extract" : "extractUrl", request,
                    [=](const QString&, const QVariantMap& fields, const QString& reason) {
                        if (!reason.isEmpty()) {
                            respond(QJsonObject{{"error", QString("Extraction failed at stage %1: %2%3")
                                .arg(local ? 1 : 2).arg(reason, local ? QString() : QString(" (stage 1: %1)").arg(pageError))}});
                            return;
                        }
                        const auto outcome = BeanBaseBlob::applyExtraction(blob, fields);
                        respond(QJsonObject{
                            {"stage", local ? 1 : 2},
                            {"provider", capabilities.value("provider").toString()},
                            {"model", capabilities.value("model").toString()},
                            {"kind", kind},
                            {"url", url},
                            // Advisory: what the shared apply rule would write to this bag.
                            {"applied", QJsonObject::fromVariantMap(outcome.applied)},
                            {"corrections", QJsonArray::fromVariantList(outcome.corrections)},
                            {"stage1Error", local ? QJsonValue() : QJsonValue(pageError)},
                            {"pageTextChars", static_cast<qint64>(text.size())},
                            {"fields", QJsonObject::fromVariantMap(fields)}});
                    });
            });
    });
}

} // namespace

void registerBagTools(McpToolRegistry* registry, const McpServices& services)
{
    // create does not make the new bag active: a remote client must not silently switch what
    // the next shot records against.
    const QVector<McpToolAction> bagActions{
        McpRegistryHelpers::asyncAction("list", "read", [services](const QJsonObject& args, McpRespond respond) {
            listBags(services.bags, args["includeEmpty"].toBool(), respond);
        }),
        McpRegistryHelpers::asyncAction("create", "settings", [services](const QJsonObject& args, McpRespond respond) {
            createBag(services.bags, args, respond);
        }),
        McpRegistryHelpers::asyncAction("update", "settings", [services](const QJsonObject& args, McpRespond respond) {
            updateBag(services, args, respond);
        }),
        McpRegistryHelpers::asyncAction("select", "control", [services](const QJsonObject& args, McpRespond respond) {
            selectBag(services.bags, args, respond);
        }),
    };

    registry->registerActionTool(
        "bag",
        "Coffee bags: list, create, update, select. A bag carries the beans, roast date, the "
        "last-used dose; select makes "
        "one active so new shots record against it. Ids come from action=list. Which fields exist, "
        "and what a frozen bag is: get_agent_file topic \"bag\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"bagId", QJsonObject{{"type", "integer"}, {"description", "Bag id from action=list. Required by update; select takes it or 0 to clear"}}},
                {"includeEmpty", QJsonObject{{"type", "boolean"}, {"description", "list only: also include bags marked empty"}}},
                {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"coffee", "tea"}},
                    {"description", "create only: bag kind, set once. Default coffee"}}},
                {"roasterName", QJsonObject{{"type", "string"}, {"description", "Roaster (coffee) / brand (tea)"}}},
                {"coffeeName", QJsonObject{{"type", "string"}, {"description", "Coffee name (coffee) / tea name (tea)"}}},
                {"roastDate", QJsonObject{{"type", "string"}, {"description", "YYYY-MM-DD, '' to clear"}}},
                {"roastLevel", QJsonObject{{"type", "string"}, {"description", "Coffee bags only"}}},
                {"frozenDate", QJsonObject{{"type", "string"}, {"description", "YYYY-MM-DD, '' to clear (also clears defrostDate)"}}},
                {"defrostDate", QJsonObject{{"type", "string"}, {"description", "YYYY-MM-DD this portion left the freezer, '' to clear"}}},
                {"storageHint", QJsonObject{{"type", "string"}, {"description", "counter/airtight/vacuum-sealed/fridge, '' to clear. Valid in any freeze state"}}},
                {"openedDate", QJsonObject{{"type", "string"}, {"description", "YYYY-MM-DD this portion was first used; a shot sets it"}}},
                {"grinderSetting", QJsonObject{{"type", "string"}, {"description", "Legacy field; non-empty values are rejected"}}},
                {"rpm", QJsonObject{{"type", "integer"}, {"description", "Legacy field; non-zero values are rejected"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}, {"description", "Legacy field; only 0 or -1 is accepted"}}},
                {"doseWeightG", QJsonObject{{"type", "number"}, {"description", "Dose in grams"}}},
                {"yieldG", QJsonObject{{"type", "number"}, {"description", "Absolute yield target in grams. Excludes yieldRatio; 0 clears"}}},
                {"yieldRatio", QJsonObject{{"type", "number"}, {"description", "Yield as a multiple of dose (0.5-100). Excludes yieldG; 0 clears"}}},
                {"inInventory", QJsonObject{{"type", "boolean"}, {"description", "false: finished (create: made finished, for a past shot's bean); true restores it"}}},
                {"beanBase", QJsonObject{{"type", "object"}, {"description", "The beanBase of a bean_search result, to link the bag to; {} unlinks (update)"}}},
                {"notes", QJsonObject{{"type", "string"}, {"description", "Free-text notes"}}},
                {"origin", QJsonObject{{"type", "string"}, {"description", "Origin country, '' to clear"}}},
                {"region", QJsonObject{{"type", "string"}, {"description", "Growing region"}}},
                {"farm", QJsonObject{{"type", "string"}, {"description", "Farm"}}},
                {"producer", QJsonObject{{"type", "string"}, {"description", "Producer / farmer"}}},
                {"variety", QJsonObject{{"type", "string"}, {"description", "Coffee variety; tea cultivar goes in cultivar"}}},
                {"elevation", QJsonObject{{"type", "string"}, {"description", "Display string, e.g. '1900-2100 m'"}}},
                {"process", QJsonObject{{"type", "string"}, {"description", "Processing method, e.g. 'Washed'"}}},
                {"harvest", QJsonObject{{"type", "string"}, {"description", "Harvest time, e.g. 'Late 2025'"}}},
                {"qualityScore", QJsonObject{{"type", "string"}, {"description", "Cupping score"}}},
                {"placeOfPurchase", QJsonObject{{"type", "string"}, {"description", "Where it was bought"}}},
                {"tastingNotes", QJsonObject{{"type", "string"}, {"description", "Roaster's tasting notes"}}},
                {"link", QJsonObject{{"type", "string"}, {"description", "Product-page URL, '' to clear"}}},
                {"teaType", QJsonObject{{"type", "string"}, {"description", "Tea bags only: black/green/oolong/white/herbal/pu-erh"}}},
                {"garden", QJsonObject{{"type", "string"}, {"description", "Tea bags only: estate/garden"}}},
                {"cultivar", QJsonObject{{"type", "string"}, {"description", "Tea bags only"}}},
                {"flush", QJsonObject{{"type", "string"}, {"description", "Tea bags only: harvest/flush"}}},
                {"brewTempC", QJsonObject{{"type", "number"}, {"description", "Tea bags only: vendor brew temperature, Celsius; 0 clears"}}},
                {"leafGramsPer100Ml", QJsonObject{{"type", "number"}, {"description", "Tea bags only: leaf dose per 100 ml water; 0 clears"}}},
                {"steepTime", QJsonObject{{"type", "string"}, {"description", "Tea bags only: display string, e.g. '3-5 minutes'"}}}
            }}
        },
        bagActions,
        McpTierStandard);

    registry->registerAsyncTool(
        "bag_extract_details",
        "Run the AI page extraction for a bag's product URL and return the extracted fields "
        "WITHOUT writing them (use bag action=update to apply). Response reports the stage that ran "
        "(1 = local fetch, 2 = provider-side fetch), the provider/model, and applied/corrections. "
        "A bag with no usable link (absent or known dead) gets a product-page search instead, "
        "returned as suggestedUrl and never stored. Consumes provider tokens.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"bagId", QJsonObject{{"type", "integer"}, {"description", "Bag ID (bag action=list); its link is the page"}}},
                {"url", QJsonObject{{"type", "string"}, {"description", "Override URL (defaults to the bag's link)"}}}
            }},
            {"required", QJsonArray{"bagId"}}
        },
        [services](const QJsonObject& args, McpRespond respond) { extractBagDetails(services, args, respond); },
        "control", McpTierNiche);
}
