#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTemporaryDir>
#include <memory>

#include "mocks/McpTestFixture.h"
#include "core/dbutils.h"
#include "history/shothistorystorage.h"
#include "history/coffeebagstorage.h"
#include "history/equipmentstorage.h"
#include "history/recipestorage.h"
#include "mcp/mcptools.h"
#include "rep_beanuiservice_source.h"
#include "remote/bagservicesource.h"
#include "remote/equipmentservicesource.h"
#include "remote/recipecontextservicesource.h"
#include "remote/recipeservicesource.h"
#include "core/settings_dye.h"
#include "core/settings_brew.h"
#include "core/brewbaseline.h"

namespace {
class RecordingBeanUi final : public BeanUiStateSimpleSource
{
public:
    QList<std::pair<QString, QVariantMap>> calls;
    void invoke(QString, QString operation, QVariantMap arguments) override { calls.append({operation, arguments}); }
    void cancel(QString) override {}
};

// The bag, equipment and recipe tools over the app's own services and a real database.
struct ServiceTools {
    explicit ServiceTools(McpTestFixture& f)
    {
        const QString path = f.tempDir.filePath("services.db");
        QVERIFY(storage.initialize(path));
        bags.initialize(path);
        recipes.initialize(path);
        equipment.initialize(path);
        f.settings.dye()->setEquipmentStorage(&equipment);
        bagService = std::make_unique<NativeBagServiceSource>(bags, *f.settings.dye());
        recipeService = std::make_unique<NativeRecipeServiceSource>(recipes, *f.settings.dye(), [](qint64) {}, [] {});
        contextService = std::make_unique<NativeRecipeContextSource>(f.settings, &storage);
        equipmentService = std::make_unique<NativeEquipmentServiceSource>(equipment, *f.settings.dye(), &storage);
        McpServices services;
        services.bags = bagService.get();
        services.recipes = recipeService.get();
        services.recipeContext = contextService.get();
        services.equipment = equipmentService.get();
        services.beanUi = &beanUi;
        services.profileManager = &f.profileManager;
        registerBagTools(&f.registry, services);
        registerEquipmentTools(&f.registry, services);
        registerRecipeTools(&f.registry, services);
    }

    // Each storage has its own worker, and close() removes the connection they share.
    void close()
    {
        QTRY_VERIFY(bags.isDbWorkIdle() && recipes.isDbWorkIdle() && equipment.isDbWorkIdle()
                    && storage.isDbWorkIdle());
        QCoreApplication::processEvents();
        storage.close();
    }

    ShotHistoryStorage storage;
    CoffeeBagStorage bags;
    RecipeStorage recipes;
    EquipmentStorage equipment;
    RecordingBeanUi beanUi;
    std::unique_ptr<NativeBagServiceSource> bagService;
    std::unique_ptr<NativeRecipeServiceSource> recipeService;
    std::unique_ptr<NativeRecipeContextSource> contextService;
    std::unique_ptr<NativeEquipmentServiceSource> equipmentService;
};
} // namespace

class tst_McpTools : public QObject {
    Q_OBJECT

private:
    static QJsonObject withAction(const QString& action, QJsonObject args)
    {
        args["action"] = action;
        return args;
    }

    // Seed one row so an update/delete has something real to affect. The real
    // schema, not the minimal one the storage tests build: uuid, timestamp,
    // profile_name and duration_seconds are NOT NULL. Returns the new id, or -1.
    static qint64 insertMinimalShot(ShotHistoryStorage& storage) {
        qint64 id = -1;
        withTempDb(storage.databasePath(), "tst_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                      "VALUES ('outcome-seed-shot', 1000, 'P', 25.0)");
            if (q.exec())
                id = q.lastInsertId().toLongLong();
        });
        return id;
    }

private slots:
    void init() { QTest::failOnWarning(); }

    // The ladder Brew Settings and MainController share.
    void brewBaselineLadderPicksOneRung()
    {
        const QVariantMap recipe{{"yieldMode", "ratio"}, {"yieldValue", 2.2}, {"tempOffsetC", -3.0},
                                 {"profileTitle", "Test"}};
        BrewBaseline::Yield y = BrewBaseline::resolveYield(recipe, QStringLiteral("absolute"), 40.0, 36.0);
        QCOMPARE(y.source, BrewBaseline::sourceRecipe());
        QCOMPARE(y.mode, QStringLiteral("ratio"));
        QCOMPARE(y.value, 2.2);
        QCOMPARE(BrewBaseline::temperatureC(recipe, 93.0), 90.0);
        QCOMPARE(BrewBaseline::temperatureC({{"tempOffsetC", 40.0}}, 84.0), 105.0);
        // A hot-water recipe's leftover yield and offset must not reach the loaded profile.
        QCOMPARE(BrewBaseline::brewDesign(recipe), recipe);
        QVariantMap hotWater = recipe;
        hotWater["profileTitle"] = " ";
        QVERIFY(BrewBaseline::brewDesign(hotWater).isEmpty());
        QCOMPARE(BrewBaseline::persistTarget(y, true, true), BrewBaseline::sourceRecipe());
        QCOMPARE(BrewBaseline::anchorToRestore(y, 36.0).value, 2.2);

        // A mode with no value does not claim the rung: the shown and the
        // written store stay the bag.
        const QVariantMap unset{{"yieldMode", "ratio"}, {"yieldValue", 0.0}};
        y = BrewBaseline::resolveYield(unset, QStringLiteral("absolute"), 40.0, 36.0);
        QCOMPARE(y.source, BrewBaseline::sourceBag());
        QCOMPARE(y.value, 40.0);
        QCOMPARE(BrewBaseline::persistTarget(y, true, true), BrewBaseline::sourceBag());

        y = BrewBaseline::resolveYield(QVariantMap(), QStringLiteral("none"), 0.0, 36.0);
        QCOMPARE(y.source, BrewBaseline::sourceProfile());
        QCOMPARE(y.mode, QStringLiteral("absolute"));
        QCOMPARE(y.value, 36.0);
        QVERIFY(!y.isStoreAnchor());
        QCOMPARE(BrewBaseline::persistTarget(y, true, true), BrewBaseline::sourceBag());
        QCOMPARE(BrewBaseline::persistTarget(y, true, false), BrewBaseline::sourceRecipe());
        QCOMPARE(BrewBaseline::persistTarget(y, false, false), QString());
        QVERIFY(!YieldSpec::isSet(BrewBaseline::anchorToRestore(y, 36.0).mode));

        // A recipe gram yield equal to the profile's own target is not restored.
        const QVariantMap sameGrams{{"yieldMode", "absolute"}, {"yieldValue", 36.0}};
        y = BrewBaseline::resolveYield(sameGrams, QStringLiteral("none"), 0.0, 36.0);
        QVERIFY(!YieldSpec::isSet(BrewBaseline::anchorToRestore(y, 36.0).mode));
    }

    // Detail params merge into the beanBaseData blob via the shared
    // BeanBaseBlob helper (merge semantics themselves are unit-tested in
    // tst_beanbaseclient); this covers the MCP arg mapping, the clear-on-empty
    // contract, the identity mirror into the blob's working keys, and the
    // beanBase echo in the response.
    void bagUpdateMergesDetailFieldsIntoBlob()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;

        qint64 bagId = -1;
        withTempDb(storage.databasePath(), "bagupd_seed", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = "Prodigal";
            bag.coffeeName = "First Batch";
            bagId = CoffeeBagStorage::insertBagStatic(db, bag);
        });
        QVERIFY(bagId > 0);

        // Details on a manual bag: keys land in the blob, echoed as beanBase.
        QJsonObject args;
        args["bagId"] = bagId;
        args["origin"] = "Ethiopia";
        args["tastingNotes"] = "floral, bergamot";
        args["link"] = "https://example.com/bag";
        QJsonObject result = f.callAsyncTool("bag", withAction("update", args));
        QVERIFY2(result["success"].toBool(), qPrintable(QJsonDocument(result).toJson()));
        QJsonObject beanBase = result["bag"].toObject()["beanBase"].toObject();
        QCOMPARE(beanBase["origin"].toString(), QString("Ethiopia"));
        QCOMPARE(beanBase["tastingNotes"].toString(), QString("floral, bergamot"));
        QCOMPARE(beanBase["link"].toString(), QString("https://example.com/bag"));
        // Manual bag: no canonical id was conjured.
        QVERIFY(!beanBase.contains("id"));

        // Empty string clears a key; identity edits mirror into the working
        // keys of the (now-existing) blob.
        QJsonObject args2;
        args2["bagId"] = bagId;
        args2["origin"] = "";
        args2["coffeeName"] = "First Batch 2026";
        QJsonObject result2 = f.callAsyncTool("bag", withAction("update", args2));
        QVERIFY(result2["success"].toBool());
        QJsonObject bag2 = result2["bag"].toObject();
        QCOMPARE(bag2["coffeeName"].toString(), QString("First Batch 2026"));
        QJsonObject beanBase2 = bag2["beanBase"].toObject();
        QVERIFY(!beanBase2.contains("origin"));
        QCOMPARE(beanBase2["roastName"].toString(), QString("First Batch 2026"));
        QCOMPARE(beanBase2["tastingNotes"].toString(), QString("floral, bergamot"));

        // Sent twice, the second changes nothing: the typed detail stays in the entry.
        const QJsonObject linked{{"bagId", bagId}, {"origin", "Kenya"}, {"beanBase", QJsonObject{
            {"id", "canon-first"}, {"roasterName", "Prodigal"}, {"roastName", "First Batch 2026"}}}};
        for (int i = 0; i < 2; ++i) {
            const QJsonObject again = f.callAsyncTool("bag", withAction("update", linked));
            QCOMPARE(again["bag"].toObject()["beanBase"].toObject()["origin"].toString(), QString("Kenya"));
        }

        // A column-only edit on a detail-less bag must NOT conjure a blob.
        qint64 plainBagId = -1;
        withTempDb(storage.databasePath(), "bagupd_seed2", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = "Other";
            bag.coffeeName = "Roast";
            plainBagId = CoffeeBagStorage::insertBagStatic(db, bag);
        });
        QJsonObject args3;
        args3["bagId"] = plainBagId;
        args3["coffeeName"] = "Renamed";
        QJsonObject result3 = f.callAsyncTool("bag", withAction("update", args3));
        QVERIFY(result3["success"].toBool());
        QVERIFY(!result3["bag"].toObject().contains("beanBase"));

        tools.close();
    }

    // Nothing else in the suite inspects this tool's response shape.
    void equipmentUpdateReportsWhatChangedAndTellsTheApp()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;
        EquipmentStorage& equipment = tools.equipment;

        qint64 packageId = -1;
        withTempDb(storage.databasePath(), "equpd_seed", [&](QSqlDatabase& db) {
            EquipmentPackage pkg;
            pkg.name = QStringLiteral("Bench Grinder");
            packageId = EquipmentStorage::createPackageWithGrinderStatic(
                db, pkg, QStringLiteral("Niche"), QStringLiteral("Zero"),
                QStringLiteral("63mm conical"), QString(), QString(), QString());
        });
        QVERIFY2(packageId > 0, "seed package should be created");

        // Name only: no grinder/basket/puckPrep keys at all.
        QJsonObject args;
        args["packageId"] = packageId;
        args["name"] = "Bench Grinder (renamed)";
        QJsonObject result = f.callAsyncTool("equipment", withAction("update", args));

        QVERIFY2(result["success"].toBool(), qPrintable(QJsonDocument(result).toJson()));
        QCOMPARE(result["package"].toObject()["name"].toString(),
                 QString("Bench Grinder (renamed)"));

        // And the rename really is on disk, so a green assertion above cannot
        // mean "reported success without writing".
        QString stored;
        withTempDb(storage.databasePath(), "equpd_check", [&](QSqlDatabase& db) {
            stored = EquipmentStorage::loadPackageStatic(db, packageId).name;
        });
        QCOMPARE(stored, QString("Bench Grinder (renamed)"));

        // New burrs on a grinder with shots make a new package, and the app follows it.
        withTempDb(storage.databasePath(), "equpd_shot", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, equipment_id) "
                      "VALUES ('equpd-shot-1', 1000, 'P', 25.0, ?)");
            q.addBindValue(packageId);
            QVERIFY2(q.exec(), qPrintable(q.lastError().text()));
        });
        f.settings.dye()->setActiveEquipmentId(packageId);
        QSignalSpy changed(&equipment, &EquipmentStorage::packagesChanged);
        result = f.callAsyncTool("equipment", withAction("update",
            QJsonObject{{"packageId", packageId}, {"grinderBurrs", "71mm flat"}}));
        const qint64 newId = result["package"].toObject()["id"].toInteger();
        QVERIFY2(newId > 0 && newId != packageId, qPrintable(QJsonDocument(result).toJson()));
        QVERIFY(result["package"].toObject()["isActive"].toBool());
        QCOMPARE(f.settings.dye()->activeEquipmentId(), newId);
        QCOMPARE(changed.count(), 1);

        // The package it replaced is history: editing it would add a second copy of the grinder.
        result = f.callAsyncTool("equipment", withAction("update",
            QJsonObject{{"packageId", packageId}, {"basketBrand", "VST"}, {"basketModel", "18g"}}));
        QVERIFY2(result.contains("error"), qPrintable(QJsonDocument(result).toJson()));
        QCOMPARE(changed.count(), 1);

        tools.close();
    }

    // equipment_merge: the repair path for a grinder that got split in two
    // (#1713). Pinned at the tool layer because the destructive part — the source
    // package really is deleted and its shots really do move — is what an AI will
    // be asked to run on a user's live history, and the only signal it has that
    // the merge happened is this response.
    void equipmentMergeMovesHistoryAndDeletesSource()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;

        qint64 source = -1, target = -1, movedShot = -1;
        withTempDb(storage.databasePath(), "eqmerge_seed", [&](QSqlDatabase& db) {
            EquipmentPackage a;
            a.name = QStringLiteral("Eureka (with burrs)");
            source = EquipmentStorage::createPackageWithGrinderStatic(
                db, a, QStringLiteral("Eureka"), QStringLiteral("Mignon Single Dose"),
                QStringLiteral("Lebrew Sweet"), QString(), QString(), QString());
            EquipmentPackage b;
            b.name = QStringLiteral("Eureka");
            target = EquipmentStorage::createPackageWithGrinderStatic(
                db, b, QStringLiteral("Eureka"), QStringLiteral("Mignon Single Dose"),
                QString(), QString(), QString(), QString());
            // The real schema, not the minimal one the storage tests build: uuid,
            // timestamp, profile_name and duration_seconds are NOT NULL.
            QSqlQuery q(db);
            q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, equipment_id) "
                      "VALUES ('eqmerge-shot-1', 1000, 'P', 25.0, ?)");
            q.addBindValue(source);
            QVERIFY2(q.exec(), qPrintable(q.lastError().text()));
            movedShot = q.lastInsertId().toLongLong();
        });
        QVERIFY2(source > 0 && target > 0, "seed packages should be created");

        f.settings.dye()->setActiveEquipmentId(source);
        f.settings.dye()->setDyeGrinderSetting("7.5");
        QSignalSpy superseded(&tools.equipment, &EquipmentStorage::packageSuperseded);
        QJsonObject args;
        args["sourcePackageId"] = source;
        args["targetPackageId"] = target;
        const QJsonObject result = f.callAsyncTool("equipment", withAction("merge", args));
        QVERIFY2(result["success"].toBool(), qPrintable(QJsonDocument(result).toJson()));
        QCOMPARE(result["package"].toObject()["id"].toInteger(), target);
        // An active recipe on the source, and the active selection, both follow the survivor.
        QCOMPARE(superseded.count(), 1);
        QCOMPARE(f.settings.dye()->activeEquipmentId(), target);
        QCOMPARE(f.settings.dye()->dyeGrinderSetting(), QString("7.5"));
        // 0 would tell an assistant that the package holding the history is disposable.
        QCOMPARE(result["package"].toObject()["shotCount"].toInteger(), (qint64)1);

        // On disk, not just in the response.
        qint64 shotEquipment = -1, sourceRows = -1;
        withTempDb(storage.databasePath(), "eqmerge_check", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.prepare("SELECT equipment_id FROM shots WHERE id = ?");
            q.addBindValue(movedShot);
            if (q.exec() && q.next()) shotEquipment = q.value(0).toLongLong();
            QSqlQuery c(db);
            c.prepare("SELECT COUNT(*) FROM equipment_packages WHERE id = ?");
            c.addBindValue(source);
            if (c.exec() && c.next()) sourceRows = c.value(0).toLongLong();
        });
        QCOMPARE(shotEquipment, target);
        QCOMPARE(sourceRows, (qint64)0);

        // Two ids that name one package is a refusal, not a self-merge that
        // deletes the package it was asked to keep.
        QJsonObject same;
        same["sourcePackageId"] = target;
        same["targetPackageId"] = target;
        const QJsonObject refused = f.callAsyncTool("equipment", withAction("merge", same));
        QVERIFY(!refused["success"].toBool());
        QVERIFY(refused.contains("error"));

        tools.close();
    }

    // A past shot's Bean Base link and storage dates are fixed by pointing it at
    // a finished bag holding them (tst_historyservice covers the pointing).
    void bagCanBeCreatedFinished()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        const QJsonObject entry{{"id", "canon-guji"}, {"roasterName", "Onyx"}, {"roastName", "Guji"}};
        // Would read as false: a finished bag nobody asked for.
        const QJsonObject notBool = f.callAsyncTool("bag", withAction("create",
            QJsonObject{{"beanBase", entry}, {"inInventory", 1}}));
        QVERIFY(!notBool["success"].toBool());
        QVERIFY(notBool["error"].toString().contains("inInventory"));
        QJsonObject args{{"beanBase", entry}, {"inInventory", false},
                         {"frozenDate", "2026-08-01"}, {"defrostDate", "2026-08-10"}};
        const QJsonObject created = f.callAsyncTool("bag", withAction("create", args));
        QVERIFY2(created["success"].toBool(), qPrintable(QJsonDocument(created).toJson()));
        const QJsonObject bag = created["bag"].toObject();
        QCOMPARE(bag["inInventory"].toBool(), false);
        QCOMPARE(bag["beanBaseId"].toString(), QString("canon-guji"));
        QCOMPARE(bag["roasterName"].toString(), QString("Onyx"));
        QCOMPARE(bag["defrostDate"].toString(), QString("2026-08-10"));

        tools.close();
    }

    // Kind stamped at creation, gated in both directions (add-recipe-wizard-tea).
    void bagCreateKindAndGating()
    {
        McpTestFixture f;
        ServiceTools tools(f);

        // Tea bag with brewing data: kind + tea vocabulary round-trip.
        QJsonObject tea;
        tea["kind"] = "tea";
        tea["roasterName"] = "Harney & Sons";
        tea["coffeeName"] = "Decaf Ceylon";
        tea["teaType"] = "black";
        tea["brewTempC"] = 100;
        QJsonObject r = f.callAsyncTool("bag", withAction("create", tea));
        QVERIFY2(r["success"].toBool(), qPrintable(QJsonDocument(r).toJson()));
        QJsonObject bag = r["bag"].toObject();
        QCOMPARE(bag["kind"].toString(), QString("tea"));
        QCOMPARE(bag["teaType"].toString(), QString("black"));
        QCOMPARE(bag["brewTempC"].toDouble(), 100.0);
        r = f.callAsyncTool("bag", withAction("update", {{"bagId", bag["bagId"]}, {"brewTempC", 0}}));
        QVERIFY2(r["success"].toBool(), qPrintable(QJsonDocument(r).toJson()));
        QVERIFY(!r["bag"].toObject().contains("brewTempC"));

        // kind=coffee + a tea field: rejected.
        QJsonObject bad1;
        bad1["kind"] = "coffee"; bad1["roasterName"] = "X"; bad1["teaType"] = "black";
        QVERIFY(f.callAsyncTool("bag", withAction("create", bad1)).contains("error"));

        // kind=tea + a coffee-only field: rejected.
        QJsonObject bad2;
        bad2["kind"] = "tea"; bad2["roasterName"] = "X"; bad2["roastLevel"] = "Light";
        QVERIFY(f.callAsyncTool("bag", withAction("create", bad2)).contains("error"));

        // Omitted kind defaults to coffee.
        QJsonObject def;
        def["roasterName"] = "Onyx"; def["coffeeName"] = "Geometry";
        QJsonObject dr = f.callAsyncTool("bag", withAction("create", def));
        QVERIFY2(dr["success"].toBool(), qPrintable(QJsonDocument(dr).toJson()));
        QCOMPARE(dr["bag"].toObject()["kind"].toString(), QString("coffee"));
        const qint64 bagId = dr["bag"].toObject()["bagId"].toInteger();
        QVERIFY(bagId > 0);
        // One yield, on a new bag too, and a later one replaces it.
        const QJsonObject withYield = f.callAsyncTool("bag", withAction("update",
            {{"bagId", bagId}, {"yieldRatio", 2}, {"doseG", 17.5}}))["bag"].toObject();
        QCOMPARE(withYield["doseG"].toDouble(), 17.5);
        QCOMPARE(withYield["yieldRatio"].toDouble(), 2.0);
        const QJsonObject regrammed = f.callAsyncTool("bag", withAction("update",
            {{"bagId", bagId}, {"yieldG", 36}}))["bag"].toObject();
        QCOMPARE(regrammed["yieldG"].toDouble(), 36.0);
        QVERIFY(!regrammed.contains("yieldRatio"));
        QVERIFY(f.callAsyncTool("bag", withAction("select", {})).contains("error"));

        // The same roast again, names in another case: that bag comes back as
        // reused, not a second bag (bag-inventory-view).
        QJsonObject dated{{"roasterName", "Onyx"}, {"coffeeName", "Monarch"}, {"roastDate", "2026-11-11"}};
        const QJsonObject first = f.callAsyncTool("bag", withAction("create", dated));
        QVERIFY2(first["success"].toBool() && !first["reused"].toBool(), qPrintable(QJsonDocument(first).toJson()));
        dated["roasterName"] = "onyx";
        dated["coffeeName"] = "MONARCH";
        const QJsonObject again = f.callAsyncTool("bag", withAction("create", dated));
        QVERIFY2(again["reused"].toBool(), qPrintable(QJsonDocument(again).toJson()));
        QCOMPARE(again["bag"].toObject()["bagId"].toInteger(), first["bag"].toObject()["bagId"].toInteger());
        // Matched by Bean Base id though the stored bag's names differ (its record
        // carried none): still answered, as that bag.
        const QJsonObject linked = f.callAsyncTool("bag", withAction("create",
            QJsonObject{{"beanBase", QJsonObject{{"id", "canon-monarch"}}}, {"roasterName", "Onyx Coffee Lab"},
                        {"coffeeName", "Monarch"}, {"roastDate", "2026-11-25"}}));
        QVERIFY2(linked["success"].toBool(), qPrintable(QJsonDocument(linked).toJson()));
        const QJsonObject entry{{"id", "canon-monarch"}, {"roasterName", "Onyx"}, {"roastName", "Monarch"}};
        const QJsonObject renamed = f.callAsyncTool("bag", withAction("create",
            QJsonObject{{"beanBase", entry}, {"roastDate", "2026-11-25"}}));
        QVERIFY2(renamed["reused"].toBool(), qPrintable(QJsonDocument(renamed).toJson()));
        QCOMPARE(renamed["bag"].toObject()["bagId"].toInteger(), linked["bag"].toObject()["bagId"].toInteger());

        // Freezing part of an opened bag: frozen on the day given, with a same-day
        // thaw for the portion in use, which keeps its opened date.
        QVERIFY(f.callAsyncTool("bag", withAction("update",
            QJsonObject{{"bagId", bagId}, {"openedDate", "2026-11-15"}}))["success"].toBool());
        const QJsonObject frozen = f.callAsyncTool("bag", withAction("update",
            QJsonObject{{"bagId", bagId}, {"frozenDate", "2026-12-01"}}));
        QVERIFY2(frozen["success"].toBool(), qPrintable(QJsonDocument(frozen).toJson()));
        QCOMPARE(frozen["bag"].toObject()["frozenDate"].toString(), QString("2026-12-01"));
        QCOMPARE(frozen["bag"].toObject()["defrostDate"].toString(), QString("2026-12-01"));
        QCOMPARE(frozen["bag"].toObject()["openedDate"].toString(), QString("2026-11-15"));

        // Neither roaster nor coffee name: rejected.
        QJsonObject empty; empty["kind"] = "tea";
        QVERIFY(f.callAsyncTool("bag", withAction("create", empty)).contains("error"));

        tools.close();
    }

    // toDouble() reads null or "heavy" as 0, and toString() reads 8.25 as "": both mean "clear".
    void toolArgumentsHaveTheirSchemaTypeOrAreRefused()
    {
        McpTestFixture f;
        QJsonObject properties;
        for (const char* type : {"number", "integer", "boolean", "string"})
            properties[QLatin1String(type)] = QJsonObject{{"type", type}};
        properties["array"] = QJsonObject{{"type", "array"}};
        properties["ranged"] = QJsonObject{{"type", "number"}, {"minimum", 1}, {"maximum", 5}};
        properties["floored"] = QJsonObject{{"type", "number"}, {"minimum", 0}};
        properties["listed"] = QJsonObject{{"type", "string"}, {"enum", QJsonArray{"before", "after"}}};
        properties["object"] = QJsonObject{{"type", "object"}, {"properties", properties}};
        properties["free"] = QJsonObject{{"type", "object"}};
        f.registry.registerTool("echo", "", QJsonObject{{"type", "object"}, {"properties", properties}},
                                [](const QJsonObject& args) { return args; }, "read");

        QCOMPARE(f.callTool("echo", {{"number", "18.5"}, {"integer", "3"}, {"boolean", "TRUE"}, {"string", 8.25}}),
                 QJsonObject({{"number", 18.5}, {"integer", 3}, {"boolean", true}, {"string", "8.25"}}));
        QCOMPARE(f.callTool("echo", {{"object", QJsonObject{{"boolean", "true"}}}, {"free", QJsonObject{{"other", 1}}}}),
                 QJsonObject({{"object", QJsonObject{{"boolean", true}}}, {"free", QJsonObject{{"other", 1}}}}));
        const QList<std::pair<QString, QJsonValue>> wrong{
            {"number", "heavy"}, {"number", QJsonValue()}, {"integer", 2.5}, {"integer", QJsonValue()},
            {"boolean", 1}, {"string", QJsonValue()}, {"string", QJsonObject()},
            {"array", "a,b"}, {"object", QJsonValue()}, {"object", "{}"},
            {"ranged", 0}, {"ranged", "5.1"}, {"ranged", "nan"}, {"floored", -1},
            {"listed", "first"}, {"listed", ""}};
        for (const auto& [key, value] : wrong)
            QVERIFY2(f.callTool("echo", {{key, value}})["error"].toString().contains(key), qPrintable(key));
        QVERIFY(f.callTool("echo", {{"object", QJsonObject{{"boolean", 1}}}})["error"].toString().contains("boolean"));
        // A misspelt or retired argument is named, not ignored, and the rest is not applied.
        QVERIFY(f.callTool("echo", {{"number", 2}, {"nubmer", 3}})["error"].toString().contains("'nubmer'"));
        QVERIFY(f.callTool("echo", {{"object", QJsonObject{{"nubmer", 3}}}})["error"].toString().startsWith("object does not take 'nubmer'"));
        for (const double edge : {1.0, 5.0})
            QCOMPARE(f.callTool("echo", {{"ranged", edge}}), QJsonObject({{"ranged", edge}}));
        QCOMPARE(f.callTool("echo", {{"floored", 1200}}), QJsonObject({{"floored", 1200}}));
        QCOMPARE(f.callTool("echo", {{"listed", "After"}}), QJsonObject({{"listed", "after"}}));
    }

    // The recipe tools against the real services: what one call stores, the next one reads.
    void recipeToolsUseTheSharedServices()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;
        qint64 bagId = -1;
        withTempDb(storage.databasePath(), "recipetools_seed", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = "Onyx";
            bag.coffeeName = "Geometry";
            bagId = CoffeeBagStorage::insertBagStatic(db, bag);
        });
        const qint64 shotId = insertMinimalShot(storage);
        QVERIFY(bagId > 0 && shotId > 0);
        const auto recipe = [&](const QString& action, const QJsonObject& args) {
            return f.callAsyncTool("recipe", withAction(action, args));
        };
        const auto error = [&](const QString& action, const QJsonObject& args) {
            return recipe(action, args)["error"].toString();
        };

        const QJsonObject created = recipe("create", {{"name", " Geometry latte "},
            {"profileTitle", "P"}, {"bagId", bagId}, {"doseG", 18}, {"yieldRatio", 2},
            {"grinderSetting", 8.25}, {"rpm", 900},
            {"steam", QJsonObject{{"hasMilk", true}, {"pitcherName", "Small"}, {"flowMlPerSec", 0.55}}}});
        QVERIFY2(!created.contains("error"), qPrintable(created["error"].toString()));
        QCOMPARE(created["name"].toString(), QString("Geometry latte"));
        QCOMPARE(created["drinkType"].toString(), QString("latte"));
        QCOMPARE(created["bag"].toObject()["coffeeName"].toString(), QString("Geometry"));
        QCOMPARE(created["grinderSetting"].toString(), QString("8.25"));
        QCOMPARE(created["rpm"].toInt(), 900);
        const qint64 id = created["id"].toInteger();

        // Stored in the pitcher's own unit, which is what the machine is sent.
        QCOMPARE(created["steam"]["flowMlPerSec"].toDouble(), 0.55);
        withTempDb(storage.databasePath(), "recipetools_flow", [&](QSqlDatabase& db) {
            QVERIFY(RecipeStorage::loadRecipeStatic(db, id).steamJson.contains("\"flow\":55"));
        });
        QVERIFY(error("update", {{"recipeId", id}, {"steam", QJsonObject{{"flowMlPerSec", 80}}}}).contains("2.5"));

        QVERIFY(error("create", {{"name", "geometry LATTE"}, {"profileTitle", "P"}}).contains("already in use"));
        QVERIFY(error("create", {{"name", "No profile"}}).contains("profileTitle"));
        QVERIFY(error("create", {{"name", "X"}, {"profileTitle", "P"}, {"bagId", 999}}).contains("999"));
        QVERIFY(error("create", {{"name", "X"}, {"profileTitle", "P"}, {"yieldG", 36}, {"yieldRatio", 2}})
                    .contains("not both"));
        QVERIFY(error("update", {{"recipeId", id}, {"tempOffsetC", 90}}).contains("tempOffsetC"));
        QVERIFY(error("get", {{"recipeId", 999}}).contains("not found"));

        // One yield replaces the other; the drink type follows the milk, and nothing else moves.
        const QJsonObject updated = recipe("update", {{"recipeId", id}, {"yieldG", 40}, {"steam", QJsonObject()}});
        QCOMPARE(updated, recipe("get", {{"recipeId", id}}));
        QCOMPARE(updated["yieldG"].toDouble(), 40.0);
        QVERIFY(!updated.contains("yieldRatio"));
        QCOMPARE(updated["drinkType"].toString(), QString("espresso"));
        QCOMPARE(updated["doseG"].toDouble(), 18.0);

        const QJsonObject fromShot = recipe("create_from_shot", {{"shotId", shotId}, {"name", "That one"}});
        QCOMPARE(fromShot["profileTitle"].toString(), QString("P"));
        QCOMPARE(fromShot["createdFromShotId"].toInteger(), shotId);
        QVERIFY(!fromShot.contains("steam"));
        QCOMPARE(recipe("clone", {{"recipeId", id}, {"name", "Geometry for two"}})
                     ["clonedFromRecipeId"].toInteger(), id);

        QVERIFY(recipe("archive", {{"recipeId", id}})["archived"].toBool());
        QCOMPARE(recipe("list", {})["count"].toInt(), 2);
        QCOMPARE(recipe("list", {{"includeArchived", true}})["count"].toInt(), 3);

        // Going back to a recipe by itself is a choice of one that is there.
        const auto autoLoad = [&] { return recipe("list", {})["autoLoadRecipeId"]; };
        QVERIFY(error("auto_load", {{"recipeId", id}}).contains("archived"));
        QVERIFY(error("auto_load", {{"recipeId", 999}}).contains("not found"));
        QVERIFY(error("auto_load", {}).contains("recipeId"));
        QVERIFY(autoLoad().isNull());
        QVERIFY(!recipe("restore", {{"recipeId", id}}).contains("archived"));
        QVERIFY(recipe("auto_load", {{"recipeId", id}})["success"].toBool());
        QCOMPARE(autoLoad().toInteger(), id);
        QVERIFY(recipe("auto_load", {{"recipeId", 0}})["success"].toBool());
        QVERIFY(autoLoad().isNull());
        QVERIFY(recipe("delete", {{"recipeId", id}})["deleted"].toBool());

        tools.close();
    }

    // Tea vocabulary is rejected on a coffee bag and coffee-only columns on a tea
    // bag; both accepted on the matching kind.
    void bagUpdateKindGating()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;

        qint64 coffeeId = -1, teaId = -1;
        withTempDb(storage.databasePath(), "bagkind_seed", [&](QSqlDatabase& db) {
            CoffeeBag c; c.roasterName = "Onyx"; c.coffeeName = "Geometry";
            coffeeId = CoffeeBagStorage::insertBagStatic(db, c);
            CoffeeBag t; t.roasterName = "Harney"; t.coffeeName = "Ceylon"; t.kind = "tea";
            teaId = CoffeeBagStorage::insertBagStatic(db, t);
        });
        QVERIFY(coffeeId > 0 && teaId > 0);

        // teaType on a coffee bag: rejected.
        QJsonObject t1; t1["bagId"] = coffeeId; t1["teaType"] = "black";
        QVERIFY(f.callAsyncTool("bag", withAction("update", t1)).contains("error"));

        // roastLevel on a tea bag: refused in storage.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("update refused: roastLevel"));
        QJsonObject t2; t2["bagId"] = teaId; t2["roastLevel"] = "Light";
        QVERIFY(f.callAsyncTool("bag", withAction("update", t2)).contains("error"));

        // teaType on the tea bag: accepted.
        QJsonObject ok; ok["bagId"] = teaId; ok["teaType"] = "black";
        QJsonObject r = f.callAsyncTool("bag", withAction("update", ok));
        QVERIFY2(r["success"].toBool(), qPrintable(QJsonDocument(r).toJson()));
        QCOMPARE(r["bag"].toObject()["teaType"].toString(), QString("black"));

        tools.close();
    }

    // The linked-bag case is where the MCP wiring does real work: the tool
    // description promises "Bean-detail edits keep a canonical Bean Base link
    // intact", the identity mirror rewrites the blob working keys, and the
    // first edit captures the pristine `canonical` snapshot.
    void bagUpdatePreservesCanonicalLinkAndCapturesSnapshot()
    {
        McpTestFixture f;
        ServiceTools tools(f);
        ShotHistoryStorage& storage = tools.storage;

        qint64 bagId = -1;
        withTempDb(storage.databasePath(), "bagupd_seed3", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = "Prodigal";
            bag.coffeeName = "First Batch";
            bag.beanBaseId = "uuid-1";
            bag.beanBaseData = QStringLiteral(
                "{\"id\":\"uuid-1\",\"visualizerCanonicalId\":\"uuid-1\","
                "\"canonicalRoasterId\":\"roaster-uuid\",\"roasterName\":\"Prodigal\","
                "\"roastName\":\"First Batch\",\"origin\":\"Colombia\"}");
            bagId = CoffeeBagStorage::insertBagStatic(db, bag);
        });
        QVERIFY(bagId > 0);

        QJsonObject args;
        args["bagId"] = bagId;
        args["tastingNotes"] = "plum";
        QJsonObject result = f.callAsyncTool("bag", withAction("update", args));
        QVERIFY2(result["success"].toBool(), qPrintable(QJsonDocument(result).toJson()));
        const QJsonObject beanBase = result["bag"].toObject()["beanBase"].toObject();
        // A DETAIL edit leaves the link intact: identity mirror applied, snapshot
        // = pre-edit values.
        QCOMPARE(beanBase["id"].toString(), QString("uuid-1"));
        QCOMPARE(beanBase["canonicalRoasterId"].toString(), QString("roaster-uuid"));
        QCOMPARE(beanBase["roastName"].toString(), QString("First Batch"));
        QCOMPARE(beanBase["tastingNotes"].toString(), QString("plum"));
        const QJsonObject canonical = beanBase["canonical"].toObject();
        QCOMPARE(canonical["roastName"].toString(), QString("First Batch"));
        QCOMPARE(canonical["origin"].toString(), QString("Colombia"));
        QVERIFY(!canonical.contains("tastingNotes"));  // canonical had none

        // Idempotent re-apply: same value again is a success, not an error.
        QJsonObject again;
        again["bagId"] = bagId;
        again["tastingNotes"] = "plum";
        QJsonObject result2 = f.callAsyncTool("bag", withAction("update", again));
        QVERIFY2(result2["success"].toBool(), qPrintable(QJsonDocument(result2).toJson()));
        // And the snapshot is untouched by the second edit.
        QCOMPARE(result2["bag"].toObject()["beanBase"].toObject()
                     ["canonical"].toObject()["origin"].toString(), QString("Colombia"));

        // An IDENTITY edit is different in kind: the canonical record names a
        // roaster's product, and visualizer.coffee rewrites a shot's bean fields
        // from it, so a bag that no longer calls itself what the record calls it
        // must stop claiming that record. The descriptive fields the user
        // linked FOR are kept.
        QJsonObject renamed;
        renamed["bagId"] = bagId;
        renamed["coffeeName"] = "Second Batch";
        QJsonObject result3 = f.callAsyncTool("bag", withAction("update", renamed));
        QVERIFY2(result3["success"].toBool(), qPrintable(QJsonDocument(result3).toJson()));
        const QJsonObject unlinked = result3["bag"].toObject()["beanBase"].toObject();
        QVERIFY(!unlinked.contains("id"));
        QVERIFY(!unlinked.contains("visualizerCanonicalId"));
        QVERIFY(!unlinked.contains("canonicalRoasterId"));
        QVERIFY(!unlinked.contains("canonical"));
        QCOMPARE(unlinked["origin"].toString(), QString("Colombia"));
        QCOMPARE(unlinked["tastingNotes"].toString(), QString("plum"));

        // Linking another record with a detail edit files the new page's photo
        // under the new canonical id, not one other bags may still show.
        QJsonObject relinked;
        relinked["bagId"] = bagId;
        relinked["beanBase"] = QJsonObject{{"id", "uuid-2"}, {"roasterName", "Prodigal"},
                                           {"roastName", "Second Batch"}, {"link", "https://roaster.example/second"}};
        relinked["tastingNotes"] = "cherry";
        const QJsonObject result4 = f.callAsyncTool("bag", withAction("update", relinked));
        QVERIFY2(result4["success"].toBool(), qPrintable(QJsonDocument(result4).toJson()));
        QCOMPARE(tools.beanUi.calls.size(), 1);
        QCOMPARE(tools.beanUi.calls.first().first, QString("refreshImage"));
        QCOMPARE(tools.beanUi.calls.first().second.value("key").toString(), QString("uuid-2"));

        tools.close();
    }

    // equipment action=merge is destructive and irreversible, and its confirmation is
    // now a string at its registration site rather than a name in McpServer's list —
    // delete the string and the prompt disappears with no other signal.
    void equipmentMergeStillRequiresConfirmation()
    {
        McpTestFixture f;
        registerEquipmentTools(&f.registry, {});
        QVERIFY(f.registry.confirmationFor("equipment", {{"action", "merge"}}).required);
        QVERIFY(!f.registry.confirmationFor("equipment", {{"action", "list"}}).required);
    }

    // equipment create shares the Switch Equipment dialog's storage rule: the
    // same gear is the same package, and a taken name is refused.
    void equipmentCreateAddsOnceAndRefusesTakenName()
    {
        McpTestFixture f;
        ServiceTools tools(f);

        QJsonObject args;
        args["grinderBrand"] = "Niche";
        args["grinderModel"] = "Zero";
        args["name"] = "Bench";
        const QJsonObject first = f.callAsyncTool("equipment", withAction("create", args));
        QVERIFY2(first["success"].toBool(), qPrintable(QJsonDocument(first).toJson()));
        const qint64 id = first["package"].toObject()["id"].toInteger();
        QVERIFY(id > 0);
        QVERIFY(first["created"].toBool());

        const QJsonObject again = f.callAsyncTool("equipment", withAction("create", args));
        QCOMPARE(again["package"].toObject()["id"].toInteger(), id);
        QVERIFY(!again["created"].toBool());

        QJsonObject clash;
        clash["grinderBrand"] = "DF64";
        clash["grinderModel"] = "Gen 2";
        clash["name"] = "Bench";
        const QJsonObject refused = f.callAsyncTool("equipment", withAction("create", clash));
        QVERIFY(refused.contains("error"));

        tools.close();
    }
};

QTEST_MAIN(tst_McpTools)
#include "tst_mcptools.moc"
