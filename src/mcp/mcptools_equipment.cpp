// MCP tool for equipment packages: thin calls to the equipment service the app's screens use.

#include "mcpservices.h"
#include "mcptoolregistry.h"
#include "../core/puckprep.h"
#include "rep_equipmentservice_source.h"

#include <QJsonArray>

namespace {

QJsonObject packageToJson(const QVariantMap& package, qint64 activeId)
{
    const auto text = [&](const char* key) { return package.value(QLatin1String(key)).toString(); };
    QJsonObject o{{"id", package.value("id").toLongLong()},
                  {"grinderBrand", text("grinderBrand")},
                  {"grinderModel", text("grinderModel")},
                  {"rpmAdjustable", package.value("rpmCapable").toBool()},
                  {"inInventory", package.value("inInventory").toBool()},
                  {"shotCount", package.value("shotCount").toLongLong()},
                  {"isActive", package.value("id").toLongLong() == activeId}};
    for (const char* key : {"name", "grinderBurrs", "lastGrindSetting"})
        if (!text(key).isEmpty())
            o[QLatin1String(key)] = text(key);
    if (package.value("lastRpm").toInt() > 0)
        o["lastRpm"] = package.value("lastRpm").toInt();
    if (!text("basketBrand").isEmpty() || !text("basketModel").isEmpty()) {
        QJsonObject basket{{"brand", text("basketBrand")}, {"model", text("basketModel")}};
        // The specs come with a basket the app knows; a custom one has its name alone.
        if (package.contains("basketWallProfile")) {
            basket["wallProfile"] = text("basketWallProfile");
            basket["relativeFlow"] = text("basketRelativeFlow");
            basket["precision"] = package.value("basketPrecision").toBool();
            if (package.value("basketDoseMaxG").toDouble() > 0)
                basket["doseRangeG"] = QJsonObject{{"min", package.value("basketDoseMinG").toDouble()},
                                                   {"max", package.value("basketDoseMaxG").toDouble()}};
        }
        o["basket"] = basket;
    }
    if (const QString prep = text("puckPrepCanonical"); !prep.isEmpty()) {
        QJsonObject puck{{"distribution", PuckPrep::distribution(prep)}};
        for (const QString& flag : PuckPrep::flagKeys())
            puck[flag] = PuckPrep::has(prep, flag);
        o["puckPrep"] = puck;
    }
    return o;
}

QVariantMap packageFieldsFromArgs(const QJsonObject& args)
{
    QVariantMap fields;
    for (const char* key : {"name", "grinderBrand", "grinderModel", "grinderBurrs", "basketBrand", "basketModel"})
        if (args.contains(QLatin1String(key)))
            fields.insert(QLatin1String(key), args[QLatin1String(key)].toString().trimmed());
    const QJsonObject puckPrep = args["puckPrep"].toObject();
    for (const QString& flag : PuckPrep::flagKeys())
        if (puckPrep.contains(flag))
            fields.insert(QStringLiteral("puckPrep_") + flag, puckPrep[flag].toBool());
    return fields;
}

QString failureText(const QString& reason, qint64 packageId)
{
    static const QHash<QString, QString> kWhy{
        {"nameInUse", "That name is already in use by another equipment package — choose a different name"},
        {"samePackage", "sourcePackageId and targetPackageId must be two different packages"},
        {"sourceNotFound", "Source package not found"},
        {"targetNotFound", "Target package not found"},
        {"sqlFailed", "Merge failed; nothing was moved"}};
    if (reason == "notFound")
        return QString("Package not found: %1").arg(packageId);
    return kWhy.value(reason, QString("The equipment change failed (%1). action=list gives the current packages")
                                  .arg(reason));
}

// The stored package, or an error to the caller.
void withPackage(EquipmentStateSource* equipment, qint64 packageId, const McpRespond& respond,
                 const std::function<void(const QVariantMap&)>& done)
{
    mcpWhenLoaded(equipment, [=] {
        mcpCallService(equipment, &EquipmentStateSource::packageResult,
            [=](const QString& requestId) { equipment->requestPackage(requestId, packageId); },
            [=](qint64, const QVariantMap& package, const QString& reason) {
                if (package.isEmpty())
                    respond(QJsonObject{{"error", failureText(reason, packageId)}});
                else
                    done(package);
            });
    });
}

// Runs one equipment service operation, then answers with the package it left, plus `extra`.
void runPackageOperation(EquipmentStateSource* equipment, const QString& operation, qint64 packageId,
                         const QVariantMap& fields, const QVariantMap& expected, bool makeActive,
                         const McpRespond& respond,
                         const std::function<QJsonObject(const QVariantMap&)>& extra = {})
{
    mcpWhenLoaded(equipment, [=] {
        mcpCallService(equipment, &EquipmentStateSource::operationCompleted,
            [=](const QString& requestId) {
                equipment->execute(requestId, operation, packageId, fields, expected, makeActive);
            },
            [=](bool success, qint64 resultId, const QString& reason) {
                if (!success) {
                    respond(QJsonObject{{"error", failureText(reason, packageId)}});
                    return;
                }
                withPackage(equipment, resultId, respond, [=](const QVariantMap& package) {
                    QJsonObject reply = extra ? extra(package) : QJsonObject();
                    reply["success"] = true;
                    reply["package"] = packageToJson(package, equipment->activePackageId());
                    respond(reply);
                });
            });
    });
}

void createPackage(EquipmentStateSource* equipment, const QJsonObject& args, const McpRespond& respond)
{
    const QVariantMap fields = packageFieldsFromArgs(args);
    if (fields.value("grinderBrand").toString().isEmpty() && fields.value("grinderModel").toString().isEmpty()
        && fields.value("basketBrand").toString().isEmpty() && fields.value("basketModel").toString().isEmpty()) {
        respond(QJsonObject{{"error", "A grinder or basket identity is required "
                                      "(grinderBrand/grinderModel or basketBrand/basketModel)"}});
        return;
    }
    mcpWhenLoaded(equipment, [=] {
        const QVariantList before = equipment->packages();
        runPackageOperation(equipment, "create", 0, fields, {}, false, respond, [=](const QVariantMap& package) {
            // Storage answers identical gear with the package that already holds it.
            const bool existed = std::any_of(before.cbegin(), before.cend(), [&](const QVariant& row) {
                return row.toMap().value("id") == package.value("id");
            });
            QJsonObject reply{{"created", !existed}};
            const QString asked = fields.value("name").toString(), name = package.value("name").toString();
            if (existed)
                reply["note"] = asked.isEmpty() || asked == name
                    ? QString("Identical gear already exists; returned that package.")
                    : QString("Identical gear already exists as '%1'; returned it and ignored the name '%2'.")
                          .arg(name, asked);
            return reply;
        });
    });
}

} // namespace

void registerEquipmentTools(McpToolRegistry* registry, const McpServices& services)
{
    EquipmentStateSource* equipment = services.equipment;

    // `merge` is here rather than in its own tool because repairing a wrongly forked package is
    // an edit to the same objects.
    const QVector<McpToolAction> equipmentActions{
        McpRegistryHelpers::asyncAction("list", "read", [equipment](const QJsonObject&, McpRespond respond) {
            mcpWhenLoaded(equipment, [=] {
                if (!equipment->inventoryReady()) {
                    respond(QJsonObject{{"error", equipment->errorMessage()}});
                    return;
                }
                QJsonArray list;
                for (const QVariant& row : equipment->packages())
                    list.append(packageToJson(row.toMap(), equipment->activePackageId()));
                respond(QJsonObject{{"packages", list}, {"count", list.size()}});
            });
        }),
        McpRegistryHelpers::asyncAction("select", "control", [equipment](const QJsonObject& args, McpRespond respond) {
            runPackageOperation(equipment, "activate", args["packageId"].toInteger(), {}, {}, true, respond);
        }),
        McpRegistryHelpers::asyncAction("create", "settings", [equipment](const QJsonObject& args, McpRespond respond) {
            createPackage(equipment, args, respond);
        }),
        McpRegistryHelpers::asyncAction("update", "settings", [equipment](const QJsonObject& args, McpRespond respond) {
            withPackage(equipment, args["packageId"].toInteger(), respond, [=](const QVariantMap& stored) {
                QVariantMap expected;
                for (const char* key : {"name", "grinderBrand", "grinderModel", "grinderBurrs", "basketBrand",
                                        "basketModel", "puckPrepCanonical"})
                    expected.insert(QLatin1String(key), stored.value(QLatin1String(key)).toString());
                runPackageOperation(equipment, "update", stored.value("id").toLongLong(),
                                    packageFieldsFromArgs(args), expected, false, respond);
            });
        }),
        McpRegistryHelpers::asyncAction("merge", "settings", [equipment](const QJsonObject& args, McpRespond respond) {
            runPackageOperation(equipment, "merge", args["sourcePackageId"].toInteger(),
                                {{"targetPackageId", args["targetPackageId"].toInteger()}}, {}, false, respond);
        }, QStringLiteral("Fold one equipment package into another and delete it — irreversible")),
    };

    registry->registerActionTool(
        "equipment",
        "Equipment packages — a grinder identity plus an optional basket, referenced by recipes and "
        "shots. list returns the inventory with each package's last grind/rpm; "
        "create adds one (an identical package is returned, not duplicated); select sets the active "
        "equipment and applies its last dial; update edits one (forking a new identity when a "
        "component changes); merge folds a wrongly forked package into another and deletes it. "
        "Details: get_agent_file topic \"equipment\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"packageId", QJsonObject{{"type", "integer"}, {"description", "Package id from action=list (select, update)"}}},
                {"name", QJsonObject{{"type", "string"}, {"description", "create/update: display name"}}},
                {"grinderBrand", QJsonObject{{"type", "string"}, {"description", "create/update"}}},
                {"grinderModel", QJsonObject{{"type", "string"}, {"description", "create/update; a change re-derives rpmAdjustable"}}},
                {"grinderBurrs", QJsonObject{{"type", "string"}, {"description", "create/update"}}},
                {"basketBrand", QJsonObject{{"type", "string"}, {"description", "create/update"}}},
                {"basketModel", QJsonObject{{"type", "string"}, {"description", "create/update"}}},
                {"puckPrep", QJsonObject{{"type", "object"},
                    {"description", "create/update: puck-prep flags; on update, omitted flags keep their value"},
                    {"properties", QJsonObject{
                        {"wdt", QJsonObject{{"type", "boolean"}}},
                        {"shaker", QJsonObject{{"type", "boolean"}}},
                        {"leveler", QJsonObject{{"type", "boolean"}}},
                        {"piercing", QJsonObject{{"type", "boolean"}}},
                        {"puckScreen", QJsonObject{{"type", "boolean"}}},
                        {"paperFilter", QJsonObject{{"type", "boolean"}}},
                        {"topPaperFilter", QJsonObject{{"type", "boolean"}}},
                        {"rdt", QJsonObject{{"type", "boolean"}}}
                    }}}},
                {"sourcePackageId", QJsonObject{{"type", "integer"}, {"description", "merge only: package to fold in and delete"}}},
                {"targetPackageId", QJsonObject{{"type", "integer"}, {"description", "merge only: package that survives and receives the history"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }}
        },
        equipmentActions);
}
