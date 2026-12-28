#include "core/dbutils.h"
#include <QtTest>
#include <QLoggingCategory>
#include "core/settings.h"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSettings>

#include "history/shothistorystorage.h"
#include "network/beanbaseclient.h"
#include "network/visualizersync.h"
#include "network/visualizershotsync.h"
#include "network/visualizeruploader.h"
#include "core/settings_visualizer.h"
#include "core/settings_upload.h"
#include "mocks/ScriptedNetworkAccessManager.h"
#include "history/shotwaterresult.h"
#include "history/coffeebagstorage.h"
#include "history/recipestorage.h"
#include "history/equipmentstorage.h"
#include "core/appsettings.h"

#include "shotrowfixtures.h"

// ShotHistoryStorage schema creation, the upgrade floor, and the migrations
// above it. A migration test rewinds schema_version on a current database and
// re-runs initialize().
//
// No de1app equivalent -- this is Decenza-internal storage.

// withRawDb / ShotRow / insertShot are shared fixtures — this file used to carry
// its own near-identical withRawDb, differing only in not asserting the open.
using ShotRowFixtures::withRawDb;
using ShotRowFixtures::ShotRow;
using ShotRowFixtures::insertShot;

using ShotRowFixtures::hasColumn;
using ShotRowFixtures::hasTable;
using ShotRowFixtures::hasIndex;

static int getSchemaVersion(QSqlDatabase& db) {
    QSqlQuery q(db);
    q.exec("SELECT MAX(version) FROM schema_version");
    return q.next() ? q.value(0).toInt() : -1;
}

// Every table's columns (name, type, not-null, default, primary key), every
// index's columns and every trigger's SQL, one line each, so two databases can
// be compared regardless of column order or the whitespace a statement was
// written with.
static QStringList schemaSignature(QSqlDatabase& db) {
    QStringList out;
    QSqlQuery objects(db);
    if (!objects.exec("SELECT type, name, tbl_name, sql FROM sqlite_master WHERE name NOT LIKE 'sqlite_autoindex%'"))
        return {QStringLiteral("unreadable: ") + objects.lastError().text()};
    while (objects.next()) {
        const QString type = objects.value(0).toString();
        const QString name = objects.value(1).toString();
        if (type == QLatin1String("table")) {
            QSqlQuery cols(db);
            cols.exec(QString("PRAGMA table_info(%1)").arg(name));
            while (cols.next())
                out << QString("column %1.%2 %3 notnull=%4 default=%5 pk=%6")
                           .arg(name, cols.value(1).toString(), cols.value(2).toString().toUpper(),
                                cols.value(3).toString(), cols.value(4).toString(), cols.value(5).toString());
        } else if (type == QLatin1String("index")) {
            QStringList columns;
            QSqlQuery cols(db);
            cols.exec(QString("PRAGMA index_info(%1)").arg(name));
            while (cols.next())
                columns << cols.value(2).toString();
            out << QString("index %1 on %2(%3)").arg(name, objects.value(2).toString(), columns.join(','));
        } else if (type == QLatin1String("trigger")) {
            out << QString("trigger %1 %2").arg(name, objects.value(3).toString().simplified()
                                                          .remove(QStringLiteral("IF NOT EXISTS ")));
        }
    }
    out.sort();
    return out;
}

class tst_DbMigration : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tempDir;

    QString freshDbPath() {
        static int counter = 0;
        return m_tempDir.path() + QString("/test_%1.db").arg(++counter);
    }

    // Run initialize, close, and let background DB work drain.
    void initAndClose(const QString& path, ShotHistoryStorage& storage) {
        // A test that rewound a current DB replays the chain against the shape
        // it ran on: pre-56 bean columns, and pre-52 bag dial columns.
        withRawDb(path, "restore_legacy_bag_columns", [](QSqlDatabase& db) {
            if (!hasTable(db, "schema_version") || !hasTable(db, "coffee_bags"))
                return;
            const int version = getSchemaVersion(db);
            if (version < 52 && !hasColumn(db, "coffee_bags", "grinder_setting"))
                QVERIFY(ShotRowFixtures::restoreLegacyBagColumns(db));
            else if (version < 56 && hasColumn(db, "shots", "bean_values_id"))
                QVERIFY(ShotRowFixtures::restoreLegacyBeanShape(db));
        });
        ShotRowFixtures::initAndCloseStorage(path, storage);
    }

    // Recipe-identity fixture (history-recipe-identity). Lives under `private:`
    // with the other helpers. Qt Test collects a private slot as a test only when
    // it takes ZERO parameters, returns void, is not suffixed `_data`, and is
    // not named exactly `init`, `cleanup`, `initTestCase` or `cleanupTestCase`
    // (`isValidSlot`, qtbase/src/testlib/qtestcase.cpp:151 — only `_data` is a
    // wildcard there; `initFixture()` WOULD run as a test) — so this
    // two-argument helper would not have run as a test even under `private
    // slots:`. Stated because an earlier version of this comment claimed
    // otherwise without checking the Qt source.
    //
    // Deliberately: no shot's bean, profile or notes contains "monday",
    // "tuesday" or "vacation", so a search hit on any of those can only have
    // arrived through the `recipes` table.
    struct RecipeSeed { qint64 mondayId = 0; qint64 tuesdayId = 0; qint64 archivedId = 0; };
    void seedRecipeShots(const QString& path, RecipeSeed& seed) {
        withRawDb(path, "recipe_seed", [&](QSqlDatabase& db) {
            auto addRecipe = [&](const QString& name, const QString& drinkType, int archived) -> qint64 {
                QSqlQuery r(db);
                r.prepare("INSERT INTO recipes (name, profile_title, drink_type, archived) VALUES (?, 'P', ?, ?)");
                r.addBindValue(name); r.addBindValue(drinkType); r.addBindValue(archived);
                if (!r.exec()) return 0;
                return r.lastInsertId().toLongLong();
            };
            seed.mondayId   = addRecipe("Dad Monday", "latte", 0);
            seed.tuesdayId  = addRecipe("Dad Tuesday", "espresso", 0);
            seed.archivedId = addRecipe("Vacation Blend", "filter", 1);
            QVERIFY(seed.mondayId > 0 && seed.tuesdayId > 0 && seed.archivedId > 0);

            CoffeeBag bean;
            bean.roasterName = "Roaster";
            bean.coffeeName = "Beans";
            const qint64 valuesId = ShotRowFixtures::beanValuesFor(db, 0, bean);
            auto addShot = [&](const QString& uuid, qint64 ts, qint64 recipeId) {
                QSqlQuery sh(db);
                sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                           "bean_values_id, recipe_id) "
                           "VALUES (?, ?, 'P', 30, ?, ?)");
                sh.addBindValue(uuid); sh.addBindValue(ts); sh.addBindValue(valuesId);
                if (recipeId > 0) sh.addBindValue(recipeId); else sh.addBindValue(QVariant());
                QVERIFY(sh.exec());
            };
            addShot("s-monday",   1000, seed.mondayId);
            addShot("s-tuesday",  2000, seed.tuesdayId);
            addShot("s-archived", 3000, seed.archivedId);
            addShot("s-none",     4000, 0);
        });
    }

    // Two bags of the SAME coffee, plus a shot with no bean. Every bagged shot
    // records the same roaster and coffee, so a bean filter cannot separate
    // them — which is the whole reason the bag filter exists (history-bag-filter).
    struct BagSeed { qint64 julyId = 0; qint64 augustId = 0; };
    void seedBagShots(const QString& path, BagSeed& seed) {
        withRawDb(path, "bag_seed", [&](QSqlDatabase& db) {
            auto addBag = [&](const QString& roaster, const QString& coffee,
                              const QString& roastDate) -> qint64 {
                CoffeeBag bag;
                bag.roasterName = roaster;
                bag.coffeeName = coffee;
                bag.roastDate = roastDate;
                return std::max<qint64>(0, CoffeeBagStorage::insertBagStatic(db, bag));
            };
            seed.julyId   = addBag("Roaster", "Ethiopia Guji", "2026-07-04");
            seed.augustId = addBag("Roaster", "Ethiopia Guji", "2026-08-11");
            QVERIFY(seed.julyId > 0 && seed.augustId > 0);

            auto addShot = [&](const QString& uuid, qint64 ts, qint64 bagId) {
                QSqlQuery sh(db);
                // A distinctive profile name, not the 'P' the recipe seed uses:
                // the scoping assertion needs a token that appears in a SHOT
                // column and in no bag column, and single letters do not
                // qualify — "P" is inside "EthioPia", which is how the first
                // version of that assertion failed.
                sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                           "bean_values_id) VALUES (?, ?, 'Londinium Ristretto', 30, ?)");
                sh.addBindValue(uuid); sh.addBindValue(ts);
                if (bagId > 0) sh.addBindValue(CoffeeBagStorage::currentValuesIdStatic(db, bagId));
                else sh.addBindValue(QVariant());
                QVERIFY(sh.exec());
            };
            addShot("b-july-1",   1000, seed.julyId);
            addShot("b-july-2",   2000, seed.julyId);
            addShot("b-august-1", 3000, seed.augustId);
            addShot("b-prebag",   4000, 0);   // no bean, so no bag
        });
    }

    // Like initAndClose(), but for an initialize() that is expected to emit a
    // single migration-failure qWarning (a gated migration that did NOT bump).
    void initExpectingMigrationWarning(const QString& path, const QString& warnRegex) {
        ShotHistoryStorage storage;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(warnRegex));
        QVERIFY(storage.initialize(path));
        storage.close();
        QTRY_VERIFY(storage.isDbWorkIdle());
    }

private slots:
    void waterResultAsyncWriterIsNarrowAndReportsFailure_data() {
        QTest::addColumn<bool>("ratio");
        QTest::addColumn<bool>("waterBeforeSave");
        QTest::newRow("fixed") << false << false;
        QTest::newRow("ratio-water-before-save") << true << true;
        QTest::newRow("ratio-water-after-save") << true << false;
    }
    void waterResultAsyncWriterIsNarrowAndReportsFailure() {
        QFETCH(bool, ratio);
        QFETCH(bool, waterBeforeSave);
        const QString path = freshDbPath();
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(path));
        ShotSaveData data;
        data.uuid = "saved-water";
        data.timestamp = 1000;
        data.profileName = "P";
        data.duration = 30;
        data.espressoNotes = "keep";
        data.espressoEnjoyment = 80;
        data.compressedSamples = qCompress(QByteArray("{}"));
        data.hotWaterJson = ratio
            ? R"({"hasWater":true,"amountMode":"ratio","waterToEspressoRatio":2.5,"resolvedTargetG":100})"
            : R"({"hasWater":true,"volume":100})";
        const QVariantMap measured{{"status", "dispensed"}, {"amountSource", "scale"}, {"weightG", 100.0}};
        QVariantMap initial = ratio && !waterBeforeSave ? QVariantMap() : measured;
        if (waterBeforeSave) initial.insert("targetWeightG", 105.0);
        data.hotWaterResultJson = ShotWaterResult::fromMap(initial).toJson();
        const qint64 id = ShotHistoryStorage::saveShotStatic(path, data);
        QVERIFY(id > 0);
        withRawDb(path, "water_initial", [&](QSqlDatabase& db) {
            const auto shot = ShotHistoryStorage::loadShotRecordStatic(db, id);
            QCOMPARE(ShotHistoryStorage::convertShotRecord(shot).hotWaterResult, initial);
            if (ratio) {
                const auto spec = QJsonDocument::fromJson(shot.hotWaterJson.toUtf8()).object();
                QCOMPARE(spec.value("resolvedTargetG").toInt(), waterBeforeSave ? 105 : 100);
            }
        });
        QSignalSpy changed(&storage, &ShotHistoryStorage::shotWaterResultUpdated);
        QSignalSpy metadata(&storage, &ShotHistoryStorage::shotMetadataUpdated);
        QSignalSpy errors(&storage, &ShotHistoryStorage::errorOccurred);
        auto result = measured;
        result.insert("weightG", 103.2);
        if (ratio) result.insert("targetWeightG", 113.0);
        storage.requestUpdateShotWaterResult(id, data.uuid, result);
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(changed.first().at(1).toMap(), result);
        QCOMPARE(metadata.count(), 0);
        withRawDb(path, "water_async", [&](QSqlDatabase& db) {
            const auto shot = ShotHistoryStorage::loadShotRecordStatic(db, id);
            QCOMPARE(ShotHistoryStorage::convertShotRecord(shot).hotWaterResult, result);
            QCOMPARE(shot.espressoNotes, data.espressoNotes);
            QCOMPARE(shot.summary.enjoyment, 80);
            if (ratio) {
                const auto spec = QJsonDocument::fromJson(shot.hotWaterJson.toUtf8()).object();
                QCOMPARE(spec.value("resolvedTargetG").toInt(), 113);
                QCOMPARE(spec.value("waterToEspressoRatio").toDouble(), 2.5);
            } else {
                QCOMPARE(shot.hotWaterJson, data.hotWaterJson);
            }
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("DELETE FROM shots WHERE id = %1").arg(id)));
        });
        storage.requestUpdateShotWaterResult(id, data.uuid, result);
        QTRY_COMPARE(errors.count(), 1);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(metadata.count(), 0);
        QTRY_VERIFY(storage.isDbWorkIdle());
    }

    void shotDataFailureRollsBack_data() {
        QTest::addColumn<bool>("merge");
        QTest::addColumn<QString>("failure");
        for (bool merge : {false, true}) {
            for (const QString& failure : {QStringLiteral("shot_samples"), QStringLiteral("shot_phases"),
                                           QStringLiteral("read")})
                QTest::newRow(qPrintable(failure + (merge ? "-merge" : "-replace"))) << merge << failure;
        }
    }

    void shotDataFailureRollsBack() {
        QFETCH(bool, merge);
        QFETCH(QString, failure);
        const QString source = freshDbPath(), dest = freshDbPath();
        { ShotHistoryStorage storage; initAndClose(source, storage); }
        { ShotHistoryStorage storage; initAndClose(dest, storage); }
        withRawDb(source, "data_source", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (id,uuid,timestamp,profile_name,duration_seconds) "
                           "VALUES (1,'new',1000,'P',30)"));
            QVERIFY(q.exec("INSERT INTO shot_samples VALUES (1,1,X'01')"));
            QVERIFY(q.exec("INSERT INTO shot_phases (shot_id,time_offset,label) VALUES (1,0,'start')"));
            if (failure == "read") {
                QVERIFY(q.exec("ALTER TABLE shot_samples RENAME TO samples"));
                QVERIFY(q.exec("CREATE VIEW shot_samples AS SELECT shot_id, sample_count, "
                               "abs(-9223372036854775808) AS data_blob FROM samples"));
            }
        });
        withRawDb(dest, "data_dest", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (uuid,timestamp,profile_name,duration_seconds) "
                           "VALUES ('original',2000,'P',30)"));
            if (failure != "read")
                QVERIFY(q.exec(QString("CREATE TRIGGER reject BEFORE INSERT ON %1 "
                                       "BEGIN SELECT RAISE(ABORT, 'test failure'); END").arg(failure)));
        });
        ShotHistoryStorage::ImportResult result;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Failed to copy shot data for"));
        QVERIFY(!ShotHistoryStorage::importDatabaseStatic(dest, source, merge, &result));
        QVERIFY(result.shotIdMap.isEmpty());
        QCOMPARE(result.imported, 0);
        withRawDb(dest, "data_check", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT uuid FROM shots") && q.next());
            QCOMPARE(q.value(0).toString(), QString("original"));
            QVERIFY(!q.next());
            QVERIFY(q.exec("SELECT COUNT(*) FROM shot_samples") && q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }

    void waterResultPersistenceAndImport_data() {
        QTest::addColumn<bool>("legacy");
        QTest::addColumn<bool>("merge");
        for (bool legacy : {false, true})
            for (bool merge : {false, true})
                QTest::newRow(qPrintable(QString("legacy%1-merge%2").arg(legacy).arg(merge))) << legacy << merge;
    }
    void waterResultPersistenceAndImport() {
        QFETCH(bool, legacy);
        QFETCH(bool, merge);
        const QString source = freshDbPath(), dest = freshDbPath();
        { ShotHistoryStorage storage; initAndClose(source, storage); }
        { ShotHistoryStorage storage; initAndClose(dest, storage); }
        const QVariantMap result{{"status", "dispensed"}, {"amountSource", "scale"},
                                 {"weightG", 103.2}, {"temperatureC", 85.0}};
        withRawDb(source, "water_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(hasColumn(db, "shots", "hot_water_result_json"));
            QVERIFY(q.exec("INSERT INTO shots (id,uuid,timestamp,profile_name,duration_seconds,espresso_notes,enjoyment,hot_water_json) "
                           R"(VALUES (1,'water',1000,'P',30,'keep',80,'{"hasWater":true,"volume":100}'))"));
            const auto before = ShotHistoryStorage::loadShotRecordStatic(db, 1);
            QVERIFY(before.hotWaterResultJson.isEmpty());
            QVERIFY(!ShotHistoryStorage::updateShotWaterResultStatic(db, 1, "wrong", result));
            QVERIFY(ShotHistoryStorage::updateShotWaterResultStatic(db, 1, "water", result));
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, 1, {{"espressoNotes", "new note"}}));
            const auto shot = ShotHistoryStorage::loadShotRecordStatic(db, 1);
            QCOMPARE(ShotHistoryStorage::convertShotRecord(shot).hotWaterResult, result);
            QCOMPARE(shot.espressoNotes, QString("new note"));
            QCOMPARE(shot.summary.enjoyment, 80);
            QCOMPARE(shot.hotWaterJson, before.hotWaterJson);
            if (legacy) QVERIFY(q.exec("ALTER TABLE shots DROP COLUMN hot_water_result_json"));
        });
        QVERIFY(ShotHistoryStorage::importDatabaseStatic(dest, source, merge));
        withRawDb(dest, "water_import", [&](QSqlDatabase& db) {
            const auto record = ShotHistoryStorage::loadShotRecordStatic(db, 1);
            QCOMPARE(ShotHistoryStorage::convertShotRecord(record).hotWaterResult,
                     legacy ? QVariantMap() : result);
            QVERIFY(!ShotHistoryStorage::updateShotWaterResultStatic(db, 999, "water", result));
        });
    }

    void importRecipesWithoutShots_data() {
        QTest::addColumn<bool>("merge");
        QTest::newRow("merge") << true;
        QTest::newRow("replace") << false;
    }

    void importRecipesWithoutShots() {
        QFETCH(bool, merge);
        const QString source = freshDbPath();
        const QString destination = freshDbPath();
        ShotHistoryStorage sourceStorage, destinationStorage;
        initAndClose(source, sourceStorage);
        initAndClose(destination, destinationStorage);
        withRawDb(source, "source_recipe_only", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes (name, profile_title, drink_type, archived) "
                           "VALUES ('Source', 'P', 'espresso', 0)"));
        });
        withRawDb(destination, "destination_recipe_only", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes (name, profile_title, drink_type, archived) "
                           "VALUES ('Destination', 'P', 'espresso', 0)"));
        });
        QVERIFY(ShotHistoryStorage::importDatabaseStatic(destination, source, merge));
        withRawDb(destination, "check_recipe_only", [merge](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT name FROM recipes ORDER BY name"));
            QStringList names;
            while (q.next()) names.append(q.value(0).toString());
            QCOMPARE(names, merge ? (QStringList{QStringLiteral("Destination"), QStringLiteral("Source")})
                                  : QStringList{QStringLiteral("Source")});
        });
    }

    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        // Past Qt Test's 2000-message cap the rest of the run's output is dropped;
        // this suite's debug chatter alone crossed it.
        QLoggingCategory::setFilterRules(QStringLiteral("default.debug=false"));
    }

    // Reset the migration fault-injection seam before every test so a one-shot
    // fault set by one test can never leak into the next.
    void init() { QTest::failOnWarning(); }

    // ==========================================
    // Fresh DB: full schema at v12
    // ==========================================

    void portalMigrationIsSchemaOnlyFromMain_data() {
        QTest::addColumn<int>("previousVersion");
        QTest::newRow("main-47") << 47;
        QTest::newRow("preview-48") << 48;
        QTest::newRow("preview-49") << 49;
        QTest::newRow("preview-50") << 50;
    }

    void portalMigrationIsSchemaOnlyFromMain() {
        QFETCH(int, previousVersion);
        QTemporaryDir dir;
        const QString path = dir.filePath("portal-migration.db");
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(path));
        ShotRecord legacy;
        legacy.summary.uuid = QStringLiteral("legacy-portal");
        legacy.summary.timestamp = 1700000000;
        legacy.summary.profileName = QStringLiteral("Espresso");
        legacy.summary.duration = 25.0;
        legacy.summary.beanBrand = QStringLiteral("Roaster");
        legacy.summary.beanType = QStringLiteral("Coffee");
        legacy.drinkTds = 10.0;
        legacy.portalSamples = {{1.0, 8.0, 60.0, true}, {2.0, 7.0, 60.0, false}};
        const qint64 legacyId = storage.importShotRecord(legacy, true);
        QVERIFY(legacyId > 0);
        auto recorded = legacy;
        recorded.summary.uuid = QStringLiteral("recorded-portal");
        recorded.summary.timestamp += 60;
        recorded.summary.doseWeight = 16.0;
        recorded.summary.finalWeight = 10.0;
        recorded.weightSource = QStringLiteral("physical_scale");
        recorded.portalMountingMode = QStringLiteral("onScale");
        recorded.portalSamples.clear();
        for (int i = 0; i <= 50; ++i) {
            recorded.portalSamples.append({1.0 + i * 0.1, 8.0, 60.0, i == 0});
            recorded.weight.append({1.0 + i * 0.1, i * 0.2});
        }
        const qint64 recordedId = storage.importShotRecord(recorded, true);
        QVERIFY(recordedId > 0);
        auto ordinary = legacy;
        ordinary.summary.uuid = QStringLiteral("ordinary-refractometer");
        ordinary.summary.timestamp += 120;
        ordinary.portalSamples.clear();
        const qint64 ordinaryId = storage.importShotRecord(ordinary, true);
        QVERIFY(ordinaryId > 0);
        storage.close();

        // Main's version 47 has added water and no PORTAL columns; the previews
        // had the PORTAL summary columns without a presence flag or added water.
        const bool fromMain = previousVersion == 47;
        withRawDb(path, "portal_rewind", [&](QSqlDatabase& db) {
            QVERIFY(ShotRowFixtures::restoreLegacyBagColumns(db));
            QSqlQuery q(db);
            QVERIFY(q.exec(QStringLiteral("UPDATE schema_version SET version=%1").arg(previousVersion)));
            if (fromMain) {
                for (const char* column : {"portal_mean_ec", "portal_integral_ec_g", "portal_mean_temp_c",
                                           "portal_estimate_reliable", "portal_mounting_mode", "weight_source",
                                           "portal_present"})
                    QVERIFY(q.exec(QStringLiteral("ALTER TABLE shots DROP COLUMN %1").arg(QLatin1String(column))));
                return;
            }
            QVERIFY(q.exec("ALTER TABLE shots DROP COLUMN hot_water_result_json"));
            QVERIFY(q.exec("ALTER TABLE shots DROP COLUMN portal_present"));
            QVERIFY(q.exec(QString("UPDATE shots SET portal_mean_ec=8, portal_estimate_reliable=1 WHERE id=%1").arg(legacyId)));
        });

        QVERIFY(storage.initialize(path));
        QVERIFY(storage.isDbWorkIdle());
        withRawDb(path, "portal_migrated", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            QVERIFY(hasColumn(db, "shots", "hot_water_result_json"));
            QSqlQuery q(db);
            for (qint64 id : {legacyId, recordedId, ordinaryId}) {
                QVERIFY(q.exec(QString("SELECT portal_present FROM shots WHERE id=%1").arg(id)) && q.next());
                QCOMPARE(q.value(0).toBool(), !fromMain && id != ordinaryId);
                q.finish();
            }
            // A preview shot without weight provenance is present but never a reference.
            const auto points = ShotHistoryStorage::loadPortalCalibrationPointsStatic(db, -1, "Roaster", "Coffee");
            QVERIFY(points);
            QCOMPARE(points->size(), fromMain ? 0 : 1);
            if (!fromMain) {
                QCOMPARE(points->first().shotId, recordedId);
                QVERIFY(points->first().measurementReliable);
            }
        });
    }

    void probeUpgradeFloorReadsWithoutWriting_data() {
        // setup: "none" no file, "garbage" a text file, "empty" an SQLite file
        // with no tables, "noversion" shots but no schema_version table,
        // "emptyversion" both tables and no row, "vN" schema version N.
        QTest::addColumn<QString>("setup");
        QTest::addColumn<int>("expected");
        using P = ShotHistoryStorage::UpgradeFloorProbe;
        QTest::newRow("no file") << "none" << int(P::NoDatabase);
        QTest::newRow("no tables") << "empty" << int(P::NoDatabase);
        QTest::newRow("2.0.7") << "v41" << int(P::Supported);
        QTest::newRow("2.1.0") << "v47" << int(P::Supported);
        QTest::newRow("2.0.5") << "v40" << int(P::BelowFloor);
        QTest::newRow("1.8.1") << "v23" << int(P::BelowFloor);
        QTest::newRow("no version table") << "noversion" << int(P::BelowFloor);
        QTest::newRow("no version row") << "emptyversion" << int(P::BelowFloor);
        QTest::newRow("not a database") << "garbage" << int(P::Unknown);
    }

    void probeUpgradeFloorReadsWithoutWriting() {
        QFETCH(QString, setup);
        QFETCH(int, expected);
        const QString path = freshDbPath();
        if (setup == QLatin1String("garbage")) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(4096, 'x'));
        } else if (setup != QLatin1String("none")) {
            withRawDb(path, "probe_setup", [&](QSqlDatabase& db) {
                QSqlQuery q(db);
                if (setup == QLatin1String("empty"))
                    return;
                QVERIFY(q.exec("CREATE TABLE shots (id INTEGER PRIMARY KEY, uuid TEXT)"));
                QVERIFY(q.exec("INSERT INTO shots (uuid) VALUES ('kept')"));
                if (setup == QLatin1String("noversion"))
                    return;
                QVERIFY(q.exec("CREATE TABLE schema_version (version INTEGER PRIMARY KEY)"));
                if (setup.startsWith('v'))
                    QVERIFY(q.exec(QString("INSERT INTO schema_version (version) VALUES (%1)").arg(setup.mid(1))));
            });
        }
        auto bytes = [&]() -> QByteArray {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const bool existed = QFileInfo::exists(path);
        const QByteArray before = bytes();

        QCOMPARE(int(ShotHistoryStorage::probeUpgradeFloor(path)), expected);

        QCOMPARE(QFileInfo::exists(path), existed);
        QCOMPARE(bytes(), before);
    }

    // A fresh install and a database 2.0.7 left behind must end on the same
    // schema: createTables()' baseline is the only thing standing in for the
    // migration steps that used to build it.
    void freshInstallMatchesAnUpgraded207Database() {
        const QString upgraded = freshDbPath();
        QVERIFY(QFile::copy(QStringLiteral(DECENZA_SOURCE_DIR "/tests/data/db/schema41.db"), upgraded));
        QVERIFY(QFile::setPermissions(upgraded, QFile::ReadOwner | QFile::WriteOwner));
        const QString fresh = freshDbPath();
        { ShotHistoryStorage s; initAndClose(upgraded, s); }
        { ShotHistoryStorage s; initAndClose(fresh, s); }

        QStringList upgradedSchema, freshSchema;
        withRawDb(upgraded, "eq_upgraded", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            upgradedSchema = schemaSignature(db);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT COUNT(*) FROM shots WHERE espresso_notes LIKE 'fixture note %'") && q.next());
            QCOMPARE(q.value(0).toInt(), 2);
            QVERIFY(q.exec("SELECT COUNT(*) FROM shots_fts WHERE shots_fts MATCH 'Fixture'") && q.next());
            QCOMPARE(q.value(0).toInt(), 2);
            for (const char* table : {"coffee_bags", "equipment_packages", "recipes"}) {
                QVERIFY(q.exec(QString("SELECT COUNT(*) FROM %1").arg(QLatin1String(table))) && q.next());
                QCOMPARE(q.value(0).toInt(), 1);
            }
            QVERIFY(q.exec("SELECT COUNT(*) FROM shots s JOIN recipes r ON r.id = s.recipe_id "
                           "JOIN bean_values v ON v.id = s.bean_values_id "
                           "JOIN coffee_bags b ON b.id = v.bag_id") && q.next());
            QCOMPARE(q.value(0).toInt(), 2);
        });
        withRawDb(fresh, "eq_fresh", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            freshSchema = schemaSignature(db);
        });
        for (const QString& line : upgradedSchema)
            QVERIFY2(freshSchema.contains(line), qPrintable("fresh install lacks: " + line));
        for (const QString& line : freshSchema)
            QVERIFY2(upgradedSchema.contains(line), qPrintable("upgraded 2.0.7 database lacks: " + line));
    }

    void importRefusesASourceBelowTheFloor_data() {
        QTest::addColumn<bool>("merge");
        QTest::newRow("merge") << true;
        QTest::newRow("replace") << false;
    }

    void importRefusesASourceBelowTheFloor() {
        QFETCH(bool, merge);
        const QString dest = freshDbPath();
        { ShotHistoryStorage s; initAndClose(dest, s); }
        withRawDb(dest, "floor_dest_seed", [](QSqlDatabase& db) {
            QVERIFY(QSqlQuery(db).exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                                       "VALUES ('dest-kept', 1000, 'P', 30)"));
        });

        const QString oldSource = freshDbPath();
        QVERIFY(!ShotRowFixtures::writeBelowFloorDatabase(oldSource).isEmpty());

        ShotHistoryStorage::ImportResult result;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("source is below the upgrade floor"));
        QVERIFY(!ShotHistoryStorage::importDatabaseStatic(dest, oldSource, merge, &result));
        QVERIFY(result.sourceTooOld);
        withRawDb(dest, "floor_dest_check", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT uuid FROM shots") && q.next());
            QCOMPARE(q.value(0).toString(), QStringLiteral("dest-kept"));
            QVERIFY(!q.next());
        });

        // The same database at the floor imports.
        withRawDb(oldSource, "floor_restore", [](QSqlDatabase& db) {
            QVERIFY(QSqlQuery(db).exec("UPDATE schema_version SET version = 41"));
        });
        ShotHistoryStorage::ImportResult accepted;
        QVERIFY(ShotHistoryStorage::importDatabaseStatic(dest, oldSource, merge, &accepted));
        QVERIFY(!accepted.sourceTooOld);
        QCOMPARE(accepted.imported, 2);
    }

    // runMigrations() reads the version before it writes anything, so a
    // database the launch probe could not classify is still refused intact.
    void belowFloorDatabaseIsRefusedUntouched() {
        const QString path = freshDbPath();
        withRawDb(path, "below_floor_seed", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TABLE shots (id INTEGER PRIMARY KEY, uuid TEXT)"));
            QVERIFY(q.exec("INSERT INTO shots (uuid) VALUES ('kept')"));
            QVERIFY(q.exec("CREATE TABLE schema_version (version INTEGER PRIMARY KEY)"));
            QVERIFY(q.exec("INSERT INTO schema_version (version) VALUES (40)"));
        });
        auto dump = [&]() {
            QStringList out;
            withRawDb(path, "below_floor_dump", [&](QSqlDatabase& db) {
                QSqlQuery q(db);
                QVERIFY(q.exec("SELECT type, name, sql FROM sqlite_master ORDER BY name"));
                while (q.next())
                    out << q.value(0).toString() + '|' + q.value(1).toString() + '|' + q.value(2).toString();
                QVERIFY(q.exec("SELECT id, uuid FROM shots UNION ALL SELECT version, '' FROM schema_version"));
                while (q.next())
                    out << q.value(0).toString() + '|' + q.value(1).toString();
            });
            return out;
        };
        const QStringList before = dump();

        ShotHistoryStorage storage;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("below the upgrade floor"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Failed to run migrations"));
        QVERIFY(!storage.initialize(path));
        storage.close();

        QCOMPARE(dump(), before);
    }

    void freshDbCreatesSchema() {
        QString path = freshDbPath();
        ShotHistoryStorage storage;
        initAndClose(path, storage);

        withRawDb(path, "fresh_schema", [](QSqlDatabase& db) {
            QVERIFY(hasTable(db, "shots"));
            QVERIFY(hasTable(db, "shot_samples"));
            QVERIFY(hasTable(db, "shot_phases"));
            QVERIFY(hasTable(db, "schema_version"));
            QVERIFY(hasTable(db, "recipes"));  // createTables() baseline
            QVERIFY(hasTable(db, "bean_values"));  // migration 56
            QVERIFY(hasColumn(db, "shots", "bean_values_id"));
            QVERIFY(!hasColumn(db, "shots", "bean_brand"));
            QVERIFY(!hasColumn(db, "shots", "bag_id"));
            QVERIFY(!hasColumn(db, "coffee_bags", "roaster_name"));
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
        });
    }

    // ==========================================
    // FTS search works on fresh DB
    // ==========================================

    void ftsSearchWorks() {
        QString path = freshDbPath();
        ShotHistoryStorage storage;
        initAndClose(path, storage);

        withRawDb(path, "fts_test", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            // Insert with the FTS-indexed fields. Grinder columns were dropped in
            // migration 23 and grinder is no longer an FTS column — grinder search
            // resolves through equipment_id instead (add-equipment-packages 4b.6).
            // The bean is not on the shot since migration 56; search reaches it
            // through the shot's bean values row instead.
            q.prepare(R"(INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds,
                espresso_notes)
                VALUES (?, 1000, ?, 30.0, ?))");
            q.addBindValue(QUuid::createUuid().toString());
            q.addBindValue("Blooming Espresso");
            q.addBindValue("Excellent fruity notes");
            QVERIFY(q.exec());

            // The FTS triggers should auto-populate
            QSqlQuery fts(db);
            QVERIFY(fts.exec("SELECT rowid FROM shots_fts WHERE shots_fts MATCH 'Blooming'"));
            QVERIFY2(fts.next(), "FTS should find by profile_name");

            QVERIFY(fts.exec("SELECT rowid FROM shots_fts WHERE shots_fts MATCH 'fruity'"));
            QVERIFY2(fts.next(), "FTS should find by espresso_notes");
        });
    }

    // ==========================================
    // Idempotency: run twice, no crash
    // ==========================================

    void idempotentMigration() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "idempotent", [](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
        });
    }

    // add-ai-taste-intake: updateShotMetadataStatic accepts taste_balance /
    // taste_body, and DROPS an out-of-set value (with a warning) without failing
    // an update that also carries a legitimate field.
    void updateShotMetadata_validatesTasteValues() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        qint64 shotId = 0;
        withRawDb(path, "taste_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                           "VALUES ('taste-shot', 1000, 'P', 25.0)"));
            shotId = q.lastInsertId().toLongLong();
        });
        QVERIFY(shotId > 0);

        // Valid values persist.
        withRawDb(path, "taste_valid", [&](QSqlDatabase& db) {
            QVariantMap meta;
            meta["tasteBalance"] = QStringLiteral("sour");
            meta["tasteBody"] = QStringLiteral("heavy");
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, meta));
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("SELECT taste_balance, taste_body FROM shots WHERE id = %1").arg(shotId)));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QStringLiteral("sour"));
            QCOMPARE(q.value(1).toString(), QStringLiteral("heavy"));
        });

        // An out-of-set taste value is dropped (warned) but a co-present valid
        // field (enjoyment) still writes; the bad taste column is left unchanged.
        withRawDb(path, "taste_invalid", [&](QSqlDatabase& db) {
            // qWarning() quotes QString args, so the emitted text is:
            //   ShotHistoryStorage: dropping invalid "tasteBalance" value "garbage"
            QTest::ignoreMessage(QtWarningMsg,
                QRegularExpression("dropping invalid tasteBalance value garbage"));
            QVariantMap meta;
            meta["tasteBalance"] = QStringLiteral("garbage");
            meta["enjoyment"] = 80;
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, meta));
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("SELECT taste_balance, enjoyment FROM shots WHERE id = %1").arg(shotId)));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QStringLiteral("sour"));  // unchanged
            QCOMPARE(q.value(1).toInt(), 80);                          // written
        });
    }

private:
    static QByteArray json(const QJsonObject& obj) { return QJsonDocument(obj).toJson(QJsonDocument::Compact); }

    static void release(ScriptedNam& network)
    {
        const auto pending = network.findChildren<QNetworkReply*>();
        QCOMPARE(pending.size(), 1);
        static_cast<ScriptedReply*>(pending.first())->release();
    }

    struct SyncFixture {
        QString path;
        ShotHistoryStorage shots;
        CoffeeBagStorage bags;
        Settings settings;
        ScriptedNam network, images;
        BeanBaseClient photos{&images};
        VisualizerUploader uploader{&network, &settings};
        VisualizerShotSync sync{&uploader, &shots, &bags, &photos, &network, &settings};
        CoffeeBag a, b;
        qint64 shotId = 0, localA = 0, localB = 0;

        explicit SyncFixture(const QString& dbPath) : path(dbPath)
        {
            settings.visualizer()->setVisualizerUsername("fixture");
            settings.visualizer()->setVisualizerPassword("fixture");
            settings.visualizer()->setVisualizerEnabled(true);
            settings.upload()->setAutoUpdate(true);
            AppSettings().remove("visualizer/seenBagsAccount");
            uploader.setStorage(&shots);
            uploader.setLocalDbPath(path);
            QObject::connect(&network, &QNetworkAccessManager::finished, &uploader, [this](QNetworkReply*) {
                uploader.m_nextApiSlotMs = 0;
            });
            a.roasterName = "Original";
            a.coffeeName = "A";
            a.visualizerBagId = "aa000000-0000-4000-8000-000000000001";
            a.visualizerRoasterId = "cc000000-0000-4000-8000-000000000003";
            b = a;
            b.visualizerBagId = "bb000000-0000-4000-8000-000000000002";
            b.coffeeName = "B";
            b.visualizerSeen = R"({"name":"B","archived_at":"","roasterName":"Original"})";
        }

        // A pass can end before its last DB task is off the worker, whose destructor warns about it.
        ~SyncFixture() { QTRY_VERIFY(shots.isDbWorkIdle() && bags.isDbWorkIdle()); }

        void seed(const QString& scenario = {})
        {
            QVERIFY(shots.initialize(path));
            bags.initialize(path);
            if (scenario == "local-rename") b.coffeeName = "Local";
            if (scenario == "local-roaster") b.roasterName = "Local";
            if (scenario == "case") b.roasterName = "ORIGINAL";
            if (scenario == "photo") {
                b.beanBaseId = QUuid::createUuid().toString(QUuid::WithoutBraces);
                b.beanBaseData = QString(R"({"id":"%1","roasterName":"Original","roastName":"B"})").arg(b.beanBaseId);
            }
            withRawDb(path, "viz_boundary_seed", [&](QSqlDatabase& db) {
                localA = CoffeeBagStorage::insertBagStatic(db, a);
                localB = CoffeeBagStorage::insertBagStatic(db, b);
                QVERIFY(localA > 0 && localB > 0);
                if (scenario == "duplicate") QVERIFY(CoffeeBagStorage::insertBagStatic(db, b) > 0);
                QSqlQuery q(db);
                QVERIFY(q.prepare("INSERT INTO shots (uuid,timestamp,profile_name,duration_seconds,visualizer_id,"
                                  "bean_values_id,decent_uploaded_at) VALUES ('fixture',1000,'P',25,'s1',?,1)"));
                q.addBindValue(CoffeeBagStorage::currentValuesIdStatic(db, localA));
                QVERIFY(q.exec());
                shotId = q.lastInsertId().toLongLong();
            });
            QVERIFY(shotId > 0);
        }

        // The account has synced its bags before, with none there.
        void completedBagPass()
        {
            sync.m_passAccount = "fixture";
            sync.m_activeBags.clear();
            sync.saveSeenBags();
        }

        quint32 dirty() {
            quint32 bits = 0xffffffff;
            withRawDb(path, "viz_dirty", [&](QSqlDatabase& db) {
                qint64 seq = 0;
                QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &bits, &seq));
            });
            return bits;
        }
    };

    static void scenarios(std::initializer_list<const char*> names)
    {
        QTest::addColumn<QString>("scenario");
        for (const char* name : names)
            QTest::newRow(name) << QString::fromLatin1(name);
    }

private slots:
    void decentPending_data() { scenarios({"noop", "pull", "local", "beverage"}); }
    void decentPending()
    {
        QFETCH(QString, scenario);
        const auto path = freshDbPath();
        ShotHistoryStorage shots;
        QVERIFY(shots.initialize(path));
        withRawDb(path, "decent_pending", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots(id,uuid,timestamp,profile_name,duration_seconds,decent_uploaded_at,"
                           "decent_rejected_at,decent_rejected_status,visualizer_rejected_at,visualizer_rejected_status) "
                           "VALUES(1,'p',1000,'P',25,1,1,422,1,422)"));
            QVariantMap written, before;
            if (scenario == "pull")
                QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, 1, {{"enjoyment", 88}}, &written, &before));
            else if (scenario == "beverage")
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, 1, {{"beverageType", "filter"}}));
            else
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, 1, {{"enjoyment", scenario == "noop" ? 0 : 88}}));
            QVERIFY(q.exec("SELECT decent_replace_pending,decent_rejected_at,decent_rejected_status,visualizer_dirty,visualizer_rejected_at,visualizer_rejected_status FROM shots") && q.next());
            QCOMPARE(q.value(0).toBool(), scenario != "noop");
            QCOMPARE(q.value(1).isNull(), scenario != "noop");
            QCOMPARE(q.value(2).isNull(), scenario != "noop");
            if (scenario == "beverage") QCOMPARE(q.value(3).toInt(), 0);
            QCOMPARE(q.value(4).isNull(), scenario == "local");
            QCOMPARE(q.value(5).isNull(), scenario == "local");
        });
    }

    void visualizerPatch_data() { scenarios({"ignored", "accepted", "detach", "incomplete", "wrong-shot", "malformed"}); }
    void visualizerPatch()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        const bool detach = scenario != "ignored" && scenario != "accepted";
        if (detach) f.a.visualizerBagId.clear();
        f.seed();
        withRawDb(f.path, "viz_patch", [&](QSqlDatabase& db) {
            QVERIFY(ShotHistoryStorage::markVisualizerDirtyStatic(db, f.shotId, VisualizerSync::CoffeeBag | VisualizerSync::Enjoyment));
        });
        QJsonObject saved{{"id", scenario == "wrong-shot" ? "s2" : "s1"}};
        if (scenario != "incomplete") {
            saved.insert("bean_brand", "Original");
            saved.insert("bean_type", "A");
        }
        if (!detach) saved["coffee_bag_id"] = scenario == "accepted" ? f.a.visualizerBagId : f.b.visualizerBagId;
        if (scenario == "malformed") saved["coffee_bag_id"] = 17;
        f.network.responses = {{json(saved)}};
        bool finished = false;
        f.uploader.setAttemptCallback([&](ShotUploadDestination::Attempt) { finished = true; });
        f.uploader.attemptSavedShot(f.shotId, ShotUploadDestination::Send::UpdateOnly);
        QTRY_VERIFY(finished && f.shots.isDbWorkIdle());
        const QJsonValue link = QJsonDocument::fromJson(f.network.requestBodies.first()).object()["shot"].toObject()["coffee_bag_id"];
        if (detach) QVERIFY(link.isNull());
        else QCOMPARE(link.toString(), f.a.visualizerBagId);
        QCOMPARE(f.dirty(), scenario == "wrong-shot" ? quint32(VisualizerSync::CoffeeBag | VisualizerSync::Enjoyment)
                 : scenario == "accepted" || scenario == "detach" ? 0u : quint32(VisualizerSync::CoffeeBag));
    }

    void visualizerAcknowledgement_data() { scenarios({"adopt", "repair", "readback", "confirmed", "review", "stale"}); }
    void visualizerAcknowledgement()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed();
        const auto serverShot = json({{"id", "s1"}, {"coffee_bag_id", f.b.visualizerBagId}});
        if (scenario == "adopt") {
            // An adopted bag becomes visible to pulls before the repair PATCH returns.
            const auto found = QUuid::createUuid().toString(QUuid::WithoutBraces);
            auto bag = f.a.toVariantMap();
            bag["id"] = f.localA;
            f.network.responses = {{json({{"id", "s1"}, {"coffee_bag_id", found}}), QNetworkReply::NoError, -1}};
            f.uploader.adoptVisualizerBag(f.shotId, "s1", bag, found, f.a.visualizerRoasterId,
                                        {{"id", found}, {"name", "A"}, {"archived_at", QJsonValue::Null}});
            QTRY_COMPARE(f.network.requests.size(), 1);
            QCOMPARE(f.network.requests.first().url().path(), "/api/shots/s1");
            QCOMPARE(f.network.requests.first().url().query(), "essentials=1");
            withRawDb(f.path, "viz_adopt", [&](QSqlDatabase& db) {
                QCOMPARE(CoffeeBagStorage::loadBagStatic(db, f.localA).visualizerBagId, found);
                quint32 bits = 0;
                qint64 seq = 0;
                QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, f.shotId, &bits, &seq));
                QCOMPARE(bits, quint32(VisualizerSync::CoffeeBag));
            });
            release(f.network);
        } else if (scenario != "repair") {
            QSignalSpy linked(&f.shots, &ShotHistoryStorage::visualizerInfoUpdated);
            f.shots.requestUpdateVisualizerInfo(f.shotId, "new-id", "https://example.org/new-id");
            QTRY_COMPARE(linked.size(), 1);
            f.shots.requestConfirmVisualizerBag(f.shotId, "s1", f.a.visualizerBagId);
            f.shots.requestConfirmVisualizerBag(f.shotId, "new-id", f.b.visualizerBagId);
            if (scenario == "review" || scenario == "stale") {
                f.network.responses = {{json({{"id", "new-id"}, {"coffee_bag_id", f.a.visualizerBagId}}),
                                      QNetworkReply::NoError, -1}};
                f.sync.refreshShot(f.shotId);
                QTRY_COMPARE(f.network.requests.size(), 1);
                if (scenario == "stale")
                    f.shots.requestMarkVisualizerDirty(f.shotId, VisualizerSync::CoffeeBag);
                release(f.network);
            }
            if (scenario == "confirmed")
                f.shots.requestConfirmVisualizerBag(f.shotId, "new-id", f.a.visualizerBagId);
        } else {
            f.network.responses = {{serverShot}};
            bool finished = false, accepted = false;
            const auto generation = f.uploader.shotPushGeneration(f.shotId);
            f.uploader.linkShotToVisualizerBag(f.shotId, f.localA, "s1", f.a.visualizerBagId, [&](bool ok, bool) {
                accepted = ok;
                finished = true;
            });
            QTRY_VERIFY(finished);
            QVERIFY(!accepted);
            QVERIFY(f.uploader.shotPushGeneration(f.shotId) > generation);
            return;
        }
        QTRY_VERIFY(f.shots.isDbWorkIdle() && f.bags.isDbWorkIdle() && f.network.findChildren<QNetworkReply*>().isEmpty());
        const bool pending = scenario == "readback" || scenario == "stale";
        QCOMPARE(f.dirty(), pending ? quint32(VisualizerSync::CoffeeBag) : 0u);
    }

    void visualizerEditBetweenPayloadAndRevision()
    {
        SyncFixture f(freshDbPath());
        f.a.visualizerBagId.clear();
        f.b.visualizerBagId.clear();
        f.seed();
        withRawDb(f.path, "before_upload", [](QSqlDatabase& db) {
            QVERIFY(QSqlQuery(db).exec("UPDATE shots SET visualizer_id=NULL"));
        });
        connect(&f.uploader, &VisualizerUploader::uploadSucceededForShot, &f.shots, &ShotHistoryStorage::requestUpdateVisualizerInfo);
        f.network.responses = {{R"({"id":"s1"})"}, {R"({"id":"s1"})"}};
        std::atomic_bool committed = false;
        f.uploader.m_afterPayloadRead = [&] {
            withTempDb(f.path, "parallel_edit", [&](QSqlDatabase& db) {
                committed = ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"bagId", f.localB}});
            });
        };
        f.uploader.setAttemptCallback([](ShotUploadDestination::Attempt) {});
        f.uploader.attemptSavedShot(f.shotId, ShotUploadDestination::Send::UploadOrUpdate);
        QTRY_VERIFY(!f.network.requests.isEmpty());
        QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
        QVERIFY(committed);
        QVERIFY(f.dirty() & VisualizerSync::CoffeeBag);
    }

    void visualizerUploadMovedDuringPost_data() { scenarios({"move", "rating", "remote", "timeout", "preassigned", "preassigned-rating", "disabled"}); }
    void visualizerUploadMovedDuringPost()
    {
        SyncFixture f(freshDbPath());
        QFETCH(QString, scenario);
        const auto original = f.a.visualizerBagId;
        f.b.visualizerBagId.clear();
        f.a.visualizerBagId.clear();
        f.seed();
        withRawDb(f.path, "viz_prepost", [&](QSqlDatabase& db) {
            if (scenario.startsWith("preassigned")) {
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"bagId", f.localB}}));
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"bagId", f.localA}}));
            }
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE shots SET visualizer_id=NULL"));
        });
        connect(&f.uploader, &VisualizerUploader::uploadSucceededForShot, &f.shots, &ShotHistoryStorage::requestUpdateVisualizerInfo);
        f.network.responses = {{R"({"id":"s1"})", QNetworkReply::NoError, -1},
                               {json({{"id","s1"},{"coffee_bag_id",original},{"roaster_id",f.a.visualizerRoasterId}})},
                               {json({{"id",original},{"name",scenario == "remote" ? "Wrong" : "A"},
                                      {"roaster_id",f.a.visualizerRoasterId},{"roast_date",QJsonValue::Null}})},
                               {json({{"id",f.a.visualizerRoasterId},{"name","Original"}})}};
        if (scenario == "timeout" || scenario.startsWith("preassigned"))
            f.network.responses[2] = {{}, QNetworkReply::TimeoutError, 0, 408};
        f.uploader.setAttemptCallback([](ShotUploadDestination::Attempt) {});
        f.uploader.attemptSavedShot(f.shotId, ShotUploadDestination::Send::UploadOrUpdate);
        QTRY_COMPARE(f.network.requests.size(), 1);
        withRawDb(f.path, "viz_midpost", [&](QSqlDatabase& db) {
            if (scenario == "move")
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"bagId", f.localB}}));
            if (scenario == "rating" || scenario == "preassigned-rating")
                QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"enjoyment", 88}}));
        });
        if (scenario == "disabled") f.settings.visualizer()->setVisualizerEnabled(false);
        release(f.network);
        if (scenario == "disabled") {
            QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
            QCOMPARE(f.network.requests.size(), 1);
            withRawDb(f.path, "viz_disabled", [&](QSqlDatabase& db) {
                VisualizerSync::ShotLink link;
                QVERIFY(ShotHistoryStorage::visualizerShotLinkStatic(db, f.shotId, &link));
                QCOMPARE(link.visualizerId, "s1");
            });
            return;
        }
        QTRY_VERIFY(f.network.requests.size() >= 2);
        QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
        // The uploader hops between the history worker and the main thread, so the
        // worker and the network can both be idle before the link is written.
        const auto bagId = [&](qint64 localId) {
            QString id;
            withRawDb(f.path, "viz_post", [&](QSqlDatabase& db) {
                id = CoffeeBagStorage::loadBagStatic(db, localId).visualizerBagId;
            });
            return id;
        };
        QTRY_COMPARE(bagId(f.localA), scenario == "rating" ? original : QString());
        QVERIFY(bagId(f.localB).isEmpty());
        if (scenario == "move") QCOMPARE(f.network.requests.size(), 2);
        if (scenario == "move" || scenario == "rating") {
            QVERIFY(f.dirty() & (scenario == "rating" ? VisualizerSync::Enjoyment : VisualizerSync::CoffeeBag));
            return;
        }
        QTRY_COMPARE(f.network.requests.size(), 3);
        QCOMPARE(f.network.requests.at(2).url().path(), "/api/coffee_bags/" + original);
        if (scenario == "preassigned-rating") QCOMPARE(f.dirty(), quint32(VisualizerSync::Enjoyment));
        withRawDb(f.path, "viz_rating_after_read", [&](QSqlDatabase& db) {
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, f.shotId, {{"enjoyment", 85}}));
        });
        f.network.responses = {{json({{"id","s1"},{"coffee_bag_id",original}})}};
        const auto count = f.network.requests.size();
        f.uploader.attemptSavedShot(f.shotId, ShotUploadDestination::Send::UpdateOnly);
        QTRY_COMPARE(f.network.requests.size(), count + 1);
        QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
        const auto patch = QJsonDocument::fromJson(f.network.requestBodies.last()).object().value("shot").toObject();
        QCOMPARE(patch.keys(), QStringList{"espresso_enjoyment"});
    }

    void visualizerCandidate_data() { scenarios({"name", "roaster", "id", "absent-date", "valid"}); }
    void visualizerCandidate()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed();
        const auto id = f.a.visualizerBagId;
        const auto r = f.a.visualizerRoasterId;
        QJsonObject detail{{"id",id},{"roaster_id",r},{"name","A"},{"roast_date",QJsonValue::Null}};
        if (scenario == "name") detail["name"] = "Renamed";
        if (scenario == "roaster") detail["roaster_id"] = f.b.visualizerBagId;
        if (scenario == "id") detail["id"] = f.b.visualizerBagId;
        if (scenario == "absent-date") detail.remove("roast_date");
        f.network.responses = {{json({{"paging",QJsonObject{{"pages",1},{"page",1},{"count",1}}},
                                      {"data",QJsonArray{QJsonObject{{"id",id},{"name","A"},{"roaster_id",r}}}}})},
                               {json(detail)}};
        bool done = false, failed = false;
        QString found;
        f.uploader.findVisualizerBag(f.a.toVariantMap(), r, 1, {}, [&](const QString& match, const QJsonObject&, bool error) {
            found = match;
            failed = error;
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(failed, scenario != "valid");
        QCOMPARE(found, scenario == "valid" ? id : QString());
    }

    void visualizerAccountSwitch()
    {
        SyncFixture f(freshDbPath());
        f.seed();
        f.uploader.m_cmState = VisualizerUploader::CmState::Active;
        f.network.responses = {{R"({"paging":{"page":1,"count":0,"pages":0},"data":[]})",QNetworkReply::NoError,-1},
                               {{},QNetworkReply::ConnectionRefusedError}};
        bool done = false;
        f.uploader.resolveRoasterId("Original", {}, [&](auto) { done = true; });
        f.settings.visualizer()->setVisualizerUsername("second");
        release(f.network);
        QTRY_VERIFY(done);
        QCOMPARE(f.network.requests.size(), 1);
    }

    void visualizerUndoRename_data() { scenarios({"undo", "unverified"}); }
    void visualizerUndoRename()
    {
        SyncFixture f(freshDbPath());
        QFETCH(QString, scenario);
        f.b.coffeeName = "New";
        f.seed();
        const auto saved = json({{"id",f.b.visualizerBagId},{"name","New"}});
        f.network.responses = {{scenario == "undo" ? saved : QByteArray("{}"), QNetworkReply::NoError, -1},
                               {json({{"id",f.b.visualizerBagId},{"name","B"}})}};
        f.uploader.updateBagOnVisualizer(f.localB);
        QTRY_COMPARE(f.network.requests.size(), 1);
        if (scenario == "unverified") {
            release(f.network);
            QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
            withRawDb(f.path, "viz_wrong_reply", [&](QSqlDatabase& db) {
                const auto b = CoffeeBagStorage::loadBagStatic(db, f.localB);
                QVERIFY(b.visualizerSyncPending);
                QCOMPARE(VisualizerSync::bagSeen(b.toVariantMap()).value("name").toString(), "B");
            });
            return;
        }
        withRawDb(f.path, "viz_undo", [&](QSqlDatabase& db) {
            QVERIFY(CoffeeBagStorage::updateBagFieldsStatic(db, f.localB, {{"coffeeName","B"}}));
        });
        f.uploader.updateBagOnVisualizer(f.localB);
        release(f.network);
        QTRY_COMPARE(f.network.requests.size(), 2);
        QCOMPARE(QJsonDocument::fromJson(f.network.requestBodies.last()).object().value("name").toString(), "B");
        QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
        withRawDb(f.path, "viz_undo_result", [&](QSqlDatabase& db) {
            const auto b = CoffeeBagStorage::loadBagStatic(db, f.localB);
            QVERIFY(!b.visualizerSyncPending);
            QCOMPARE(VisualizerSync::bagSeen(b.toVariantMap()).value("name").toString(), "B");
        });
    }

    void visualizerDiscoveryRace_data() { scenarios({"spaces", "archive", "assigned"}); }
    void visualizerDiscoveryRace()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.a.coffeeName = "Love  Tester";
        f.a.visualizerBagId.clear();
        f.a.inInventory = scenario != "spaces";
        f.seed();
        if (scenario == "archive") f.completedBagPass();
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto r = f.a.visualizerRoasterId;
        const QJsonObject detail{{"id",id},{"roaster_id",r},{"name",scenario == "spaces" ? "Love Tester" : "C"},
                                 {"archived_at", scenario == "spaces" ? QJsonValue(QJsonValue::Null) : QJsonValue("2026-01-01T00:00:00Z")}};
        if (scenario != "assigned")
            f.network.responses.append({json({{"paging",QJsonObject{{"pages",1},{"page",1},{"count",1}}},
                                        {"data",QJsonArray{QJsonObject{{"id",id},{"name",detail.value("name")},{"archived_at",QJsonValue::Null}}}}})});
        f.network.responses.append({json(detail)});
        f.network.responses.append({json({{"id",r},{"name","Original"}})});
        if (scenario == "spaces")
            f.network.responses.append({json({{"id",id},{"name","Love Tester"},{"archived_at","2026-12-15T00:00:00Z"}})});
        if (scenario == "assigned") {
            bool done = false;
            f.sync.ensureBag(id, [&](auto) { done = true; });
            QTRY_VERIFY(done);
        } else {
            f.sync.refreshBags();
            QTRY_VERIFY(!f.sync.m_running);
        }
        withRawDb(f.path, "viz_discovery", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT count(*) FROM coffee_bags") && q.next());
            QCOMPARE(q.value(0).toInt(), scenario == "assigned" ? 3 : 2);
            QCOMPARE(CoffeeBagStorage::loadBagStatic(db, f.localA).visualizerBagId,
                     scenario == "spaces" ? id : QString());
            if (scenario == "assigned") {
                q.prepare("SELECT in_inventory FROM coffee_bags WHERE visualizer_bag_id=?");
                q.addBindValue(id);
                QVERIFY(q.exec() && q.next());
                QVERIFY(!q.value(0).toBool());
            }
        });
        if (scenario == "spaces") {
            // The linked bag is pushed, and its finished state archives it there.
            QTRY_COMPARE(f.network.requests.size(), 4);
            QVERIFY(f.network.requests.last().url().path().endsWith(id));
            QVERIFY(QJsonDocument::fromJson(f.network.requestBodies.last()).object().value("archived_at").isString());
            QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle());
        }
    }

    // Bags already on Visualizer at an account's first bag sync stay there,
    // another roast of a bag here included. A later one is imported once, and
    // does not return after being deleted here.
    void visualizerOldBagsStayThere()
    {
        SyncFixture f(freshDbPath());
        QVERIFY(f.shots.initialize(f.path));
        f.bags.initialize(f.path);
        const QString roaster = f.a.visualizerRoasterId;
        f.a.visualizerBagId.clear();
        withRawDb(f.path, "viz_old_seed", [&](QSqlDatabase& db) {
            QVERIFY(CoffeeBagStorage::insertBagStatic(db, f.a) > 0);
        });
        auto bag = [&](const char* id, const char* name) {
            return QJsonObject{{"id", id}, {"name", name}, {"roaster_id", roaster}, {"archived_at", QJsonValue::Null}};
        };
        auto otherRoast = bag("d1000000-0000-4000-8000-000000000001", "A");
        otherRoast["roast_date"] = "2026-01-01";
        const auto old = bag("d2000000-0000-4000-8000-000000000002", "Years ago");
        const auto fresh = bag("d3000000-0000-4000-8000-000000000003", "New");
        const QByteArray brand = json({{"id", roaster}, {"name", "Original"}});
        // Runs one pass over `listed`, answering its reads, and returns the names here.
        auto pass = [&](const QJsonArray& listed, const QList<ScriptedNam::Response>& reads) {
            f.network.responses = {{json({{"paging", QJsonObject{{"page", 1}, {"pages", 1}, {"count", int(listed.size())}}},
                                          {"data", listed}})}};
            f.network.responses.append(reads);
            f.sync.m_lastBagPass.invalidate();
            f.sync.refreshBags();
            [&] { QTRY_VERIFY(!f.sync.m_running && f.network.responses.isEmpty()); }();
            [&] { QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty() && f.shots.isDbWorkIdle()
                              && f.bags.isDbWorkIdle()); }();
            QStringList names;
            withRawDb(f.path, "viz_old_names", [&](QSqlDatabase& db) {
                QSqlQuery q(db);
                QVERIFY(q.exec("SELECT coffee_name FROM bags_current ORDER BY coffee_name"));
                while (q.next()) names << q.value(0).toString();
            });
            return names;
        };
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*Visualizer sync failed.*bag import failed.*"));
        QCOMPARE(pass({otherRoast, old}, {{{}, QNetworkReply::ConnectionRefusedError}}), QStringList({"A"}));
        QCOMPARE(pass({otherRoast, old}, {{json(otherRoast)}, {brand}}), QStringList({"A"}));
        // Without otherRoast, which would be read again in no fixed order.
        QCOMPARE(pass({old, fresh}, {{json(fresh)}, {brand}}), QStringList({"A", "New"}));
        withRawDb(f.path, "viz_old_delete", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("PRAGMA foreign_keys = ON") && q.exec("DELETE FROM coffee_bags WHERE id IN "
                           "(SELECT id FROM bags_current WHERE coffee_name = 'New')"));
        });
        QCOMPARE(pass({old, fresh}, {}), QStringList({"A"}));
    }

    void visualizerRoasterFailure_data() { scenarios({"list", "create"}); }
    void visualizerRoasterFailure()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.a.visualizerBagId.clear();
        f.seed();
        f.uploader.m_cmState = VisualizerUploader::CmState::Active;
        if (scenario == "create") f.network.responses.append({R"({"data":[],"paging":{"page":1,"pages":0,"count":0}})"});
        f.network.responses.append({{}, QNetworkReply::ConnectionRefusedError});
        QSignalSpy replies(&f.network, &QNetworkAccessManager::finished);
        auto bag = f.a.toVariantMap();
        bag["id"] = f.localA;
        f.uploader.linkBagToMatchingVisualizerBag(f.shotId, "s1", bag);
        QTRY_COMPARE(replies.size(), scenario == "create" ? 2 : 1);
        QTRY_VERIFY(f.shots.isDbWorkIdle());
        QVERIFY(f.dirty() & VisualizerSync::CoffeeBag);
    }

    void visualizerInvalidEnrichment()
    {
        SyncFixture f(freshDbPath());
        f.seed();
        f.network.responses = {{json({{"id", f.b.visualizerBagId}, {"roaster_id", f.a.visualizerRoasterId},
                                       {"notes", QJsonValue::Null}})}, {"{}"}};
        auto bag = f.a.toVariantMap();
        bag["notes"] = "Private notes on A";
        f.uploader.enrichRemoteBag(f.a.visualizerBagId, bag);
        QTRY_VERIFY(f.network.findChildren<QNetworkReply*>().isEmpty());
        QCOMPARE(f.network.requests.size(), 1);
    }

    void visualizerLookupFailure_data() { scenarios({"timeout", "truncated"}); }
    void visualizerLookupFailure()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed();
        f.network.responses = {scenario == "timeout"
            ? ScriptedNam::Response{{}, QNetworkReply::TimeoutError, 0, 408}
            : ScriptedNam::Response{"{"}};
        std::optional<VisualizerShotSync::Resolution> result;
        f.sync.ensureBag(f.b.visualizerBagId, [&](auto r) { result = r; });
        QTRY_VERIFY(result.has_value());
        QVERIFY(*result == VisualizerShotSync::Resolution::Retry);
    }

    void visualizerAssignment_data() { scenarios({"roaster", "local-rename", "local-roaster", "same-id", "case"}); }
    void visualizerAssignment()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed(scenario);
        const auto& b = f.b;
        const bool conflict = scenario.startsWith("local-");
        const auto roaster = scenario == "same-id" || scenario == "case" ? b.visualizerRoasterId
            : QString("dd000000-0000-4000-8000-000000000004");
        const QString name = scenario == "case" ? "Original" : "New roaster";
        f.network.responses = {{json({{"id","s1"},{"coffee_bag_id",b.visualizerBagId}})},
                               {json({{"id", b.visualizerBagId}, {"name", "New"}, {"roaster_id", roaster}})},
                               {json({{"id", roaster}, {"name", name}})}};
        VisualizerSync::ShotLink link;
        withRawDb(f.path, "viz_rebrand", [&](QSqlDatabase& db) {
            QVERIFY(ShotHistoryStorage::visualizerShotLinkStatic(db, f.shotId, &link));
        });
        bool done = false;
        f.sync.readShot(link, [&](const QString& reason) { done = true; QVERIFY(reason.isEmpty()); });
        QTRY_VERIFY(done);
        withRawDb(f.path, "viz_assignment", [&](QSqlDatabase& db) {
            const auto bag = CoffeeBagStorage::loadBagStatic(db, f.localB);
            QCOMPARE(bag.visualizerBagId, b.visualizerBagId);
            QCOMPARE(bag.visualizerRoasterId, conflict ? b.visualizerRoasterId : roaster);
            QCOMPARE(bag.coffeeName, conflict ? b.coffeeName : QString("New"));
            QCOMPARE(bag.roasterName, conflict || scenario == "case" ? b.roasterName : name);
            if (conflict) QCOMPARE(bag.visualizerSeen, b.visualizerSeen);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT v.roaster_name,v.coffee_name FROM shots s JOIN bean_values v ON v.id=s.bean_values_id") && q.next());
            QCOMPARE(q.value(0).toString(), conflict ? f.a.roasterName : bag.roasterName);
            QCOMPARE(q.value(1).toString(), conflict ? f.a.coffeeName : bag.coffeeName);
        });
    }

    void visualizerInventory_data() { scenarios({"duplicate", "photo"}); }
    void visualizerInventory()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed(scenario);
        const auto& b = f.b;
        QJsonObject detail{{"id", b.visualizerBagId}, {"name", "New"}, {"roaster_id", b.visualizerRoasterId}};
        if (scenario == "duplicate") detail["archived_at"] = "2026-01-01T00:00:00Z";
        else detail["image_url"] = "https://example.org/coffee.jpg";
        f.images.responses = {{{}, QNetworkReply::ContentNotFoundError}};
        auto read = [&](const QString& key) {
            f.network.responses = {{json(detail)}, {json({{"id", b.visualizerRoasterId}, {"name", "Original"}})}};
            bool done = false;
            f.sync.readBag({f.localB, b.visualizerBagId, key, true}, true, [&](const QString&) { done = true; });
            QTRY_VERIFY(done);
        };
        read(b.beanBaseId);
        QVERIFY(f.images.requests.isEmpty());
        CoffeeBag bag;
        withRawDb(f.path, "viz_inventory_result", [&](QSqlDatabase& db) {
            bag = CoffeeBagStorage::loadBagStatic(db, f.localB);
            QVERIFY(bag.inInventory);
            QCOMPARE(bag.coffeeName, scenario == "duplicate" ? b.coffeeName : QString("New"));
        });
        if (scenario == "photo") {
            QVERIFY(bag.beanBaseId.isEmpty());
            read(bag.beanBaseId);
            QCOMPARE(f.images.requests.size(), 1);
        }
    }

    void visualizerDuplicateShot()
    {
        SyncFixture f(freshDbPath());
        f.seed();
        withRawDb(f.path, "viz_duplicate_shot", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            VisualizerSync::ShotLink link;
            QVERIFY(ShotHistoryStorage::visualizerShotLinkStatic(db, f.shotId, &link));
            QVERIFY(q.exec("INSERT INTO shots(uuid,timestamp,profile_name,duration_seconds,visualizer_id) "
                           "VALUES('other',1001,'P',25,'s1')"));
            link.toBag = f.b.visualizerBagId;
            QVariantMap written, before;
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, f.shotId, {{"enjoyment",90}}, &written, &before, &link));
            QVERIFY(written.isEmpty());
            QHash<QString, VisualizerSync::ShotLink> links;
            QVERIFY(ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, {"s1"}, &links));
            QVERIFY(links.isEmpty());
        });
    }

    void visualizerFullBatch()
    {
        SyncFixture f(freshDbPath());
        f.seed();
        QJsonArray rows;
        const auto now = QDateTime::currentSecsSinceEpoch();
        withRawDb(f.path, "viz_batch", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            for (int i = 1; i <= 100; ++i) {
                const auto id = QString("s%1").arg(i);
                if (i > 1) {
                    QVERIFY(q.prepare("INSERT INTO shots(uuid,timestamp,profile_name,duration_seconds,visualizer_id,bean_values_id)"
                                      " SELECT ?,?,'P',25,?,bean_values_id FROM shots WHERE visualizer_id='s1'"));
                    q.addBindValue(id);
                    q.addBindValue(1000 + i);
                    q.addBindValue(id);
                    QVERIFY(q.exec());
                }
                rows.append(QJsonObject{{"id", id}, {"user_id","owner"}, {"updated_at",now},
                                        {"bean_brand","New"}, {"bean_type","Renamed"},
                                        {"coffee_bag_id", f.a.visualizerBagId}, {"espresso_enjoyment", i}});
            }
        });
        f.network.responses = {{json({{"paging", QJsonObject{{"pages",1},{"page",1},{"count",100}}},
                                      {"user_id","owner"},{"data",rows}})},
                               {R"({"paging":{"pages":0},"data":[]})"}};
        f.sync.start();
        QTRY_VERIFY(!f.sync.m_running);
        QCOMPARE(f.network.requests.size(), 2); // Full shot page and inventory list.
        QCOMPARE(f.network.requests.last().url().path(), "/api/coffee_bags");
        withRawDb(f.path, "viz_batch_result", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT count(*),sum(enjoyment),count(distinct bean_values_id),min(coffee_name) "
                           "FROM shots JOIN bean_values ON bean_values.id=shots.bean_values_id") && q.next());
            QCOMPARE(q.value(0).toInt(), 100);
            QCOMPARE(q.value(1).toInt(), 5050);
            QCOMPARE(q.value(2).toInt(), 1);
            QCOMPARE(q.value(3).toString(), f.a.coffeeName);
        });
    }

    void visualizerFullPages_data() { scenarios({"two-pages", "partial", "timeout", "overtaken", "missing-owner", "wrong-owner", "short", "overlap"}); }
    void visualizerFullPages()
    {
        QFETCH(QString, scenario);
        SyncFixture f(freshDbPath());
        f.seed();
        AppSettings store;
        const QString key = "visualizer/pullCursorWithBags";
        store.remove(key);
        const auto now = QDateTime::currentSecsSinceEpoch();
        auto page = [&](int n) {
            QJsonArray rows;
            const auto count = n == 1 ? 100 : 1;
            for (int i = 0; i < count; ++i) {
                QJsonObject row{{"id", n == 1 ? QString("external-%1").arg(i) : QString("s1")},
                                {"updated_at", now - n}, {"user_id", "owner"}, {"bean_brand", "Original"},
                                {"bean_type", "Remote label"}, {"coffee_bag_id", f.a.visualizerBagId},
                                {"espresso_enjoyment", 81}};
                if (n == 2 && scenario == "overlap") row["id"] = "external-99";
                if (n == 2 && scenario == "partial") row.remove("bean_type");
                if (n == 2 && scenario == "wrong-owner") row["user_id"] = "other";
                rows.append(row);
            }
            const int total = scenario == "short" ? 102 : 101;
            QJsonObject root{{"paging", QJsonObject{{"page",n},{"pages",2},{"count",total}}}, {"data",rows}};
            if (scenario != "missing-owner") root["user_id"] = "owner";
            return json(root);
        };
        f.network.responses = {{page(1)}};
        const bool failure = scenario != "two-pages" && scenario != "overtaken" && scenario != "overlap";
        if (failure)
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*Visualizer sync failed.*changed-shot list.*"));
        if (scenario == "timeout")
            f.network.responses.append({{}, QNetworkReply::TimeoutError, 0, 408});
        else
            f.network.responses.append({page(2), QNetworkReply::NoError, scenario == "overtaken" ? -1 : 0});
        f.network.responses.append({R"({"paging":{"pages":0},"data":[]})"});
        f.sync.start();
        if (scenario == "overtaken") {
            QTRY_COMPARE(f.network.requests.size(), 2);
            f.uploader.noteShotPush(f.shotId);
            release(f.network);
        }
        QTRY_VERIFY(!f.sync.m_running);
        QVERIFY(f.network.requests.at(0).url().query().contains("full=1"));
        QCOMPARE(f.network.requests.size(), scenario == "missing-owner" ? 1 : failure ? 2 : 3);
        if (scenario != "missing-owner") QVERIFY(f.network.requests.at(1).url().query().contains("page=2"));
        if (scenario != "two-pages") QVERIFY(!store.contains(key));
        else QCOMPARE(store.value(key).toLongLong(), now - 1);
        withRawDb(f.path, "viz_page", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT enjoyment,coffee_name FROM shots JOIN bean_values ON bean_values.id=shots.bean_values_id") && q.next());
            QCOMPARE(q.value(0).toInt(), scenario == "two-pages" ? 81 : 0);
            QCOMPARE(q.value(1).toString(), f.a.coffeeName);
        });
        if (scenario == "overtaken" || scenario == "overlap") {
            // The local push never landed. A complete retry can still see the older edit.
            const auto retry = json({{"paging",QJsonObject{{"page",1},{"pages",1},{"count",1}}},
                                     {"user_id","owner"},{"data",QJsonArray{QJsonObject{
                                         {"id","s1"},{"user_id","owner"},{"updated_at",now - 2},
                                         {"bean_brand","Original"},{"bean_type","A"},{"espresso_enjoyment",81}}}}});
            f.network.responses = {{retry},{R"({"paging":{"pages":0},"data":[]})"}};
            f.sync.start();
            QTRY_VERIFY(!f.sync.m_running);
            QCOMPARE(store.value(key).toLongLong(), now - 2);
            withRawDb(f.path, "viz_replayed", [&](QSqlDatabase& db) {
                QSqlQuery q(db);
                QVERIFY(q.exec("SELECT enjoyment FROM shots") && q.next());
                QCOMPARE(q.value(0).toInt(), 81);
            });
        }
    }

    void visualizerBag_scheduledAndReview()
    {
        SyncFixture f(freshDbPath());
        const auto& path = f.path;
        auto& shots = f.shots;
        auto& bags = f.bags;
        auto& network = f.network;
        auto& uploader = f.uploader;
        auto& settings = f.settings;
        auto& sync = f.sync;
        QVERIFY(shots.initialize(path));
        bags.initialize(path);
        const QString a = f.a.visualizerBagId;
        const QString b = f.b.visualizerBagId;
        const QString r = f.a.visualizerRoasterId;
        auto page = [&](const QJsonArray& rows) {
            return json({{"paging", QJsonObject{{"pages", 1}, {"page", 1}, {"count", int(rows.size())}}},
                         {"user_id", "owner"}, {"data", rows}});
        };
        QJsonObject original{{"id", a}, {"roaster_id", r}, {"name", "Old"}, {"archived_at", QJsonValue::Null}};
        QJsonObject target{{"id", b}, {"roaster_id", r}, {"name", "B"}, {"archived_at", QJsonValue::Null}};
        const QByteArray brand = json({{"id", r}, {"name", "Roaster"}});
        const QByteArray shot = json({{"id", "s1"}, {"coffee_bag_id", b}, {"bean_type", "Recipe title"}});
        QSignalSpy localBagEdit(&bags, &CoffeeBagStorage::bagVisualizerFieldsChanged);
        QSignalSpy localShotEdit(&shots, &ShotHistoryStorage::shotMetadataUpdated);
        f.completedBagPass();
        network.responses = {{page({original})}, {json(original)}, {brand}};
        sync.refreshBags();
        QTRY_VERIFY(!sync.m_running);
        QCOMPARE(network.requests.size(), 3);
        QCOMPARE(network.requests.last().url().path(), "/api/roasters/" + r);
        qint64 shotId = 0;
        withRawDb(path, "viz_inventory", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes(name,profile_title,drink_type,archived) VALUES('Recipe title','P','espresso',0)"));
            const auto recipeId = q.lastInsertId().toLongLong();
            for (int i = 1; i <= 4; ++i) {
                QVERIFY(q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, visualizer_id, bean_values_id) "
                                  "SELECT ?, ?, 'Recipe title', 25, ?, current_values_id FROM coffee_bags"));
                q.addBindValue(QString("fixture-%1").arg(i));
                q.addBindValue(1000 + i);
                q.addBindValue(QString("s%1").arg(i));
                QVERIFY(q.exec());
                QCOMPARE(q.numRowsAffected(), 1);
                if (i == 1) shotId = q.lastInsertId().toLongLong();
            }
            QVERIFY(q.exec(QString("UPDATE shots SET recipe_id=%1 WHERE id=%2").arg(recipeId).arg(shotId)));
        });
        QVERIFY(shotId > 0);
        QSignalSpy pulled(&shots, &ShotHistoryStorage::shotPulledFromVisualizer);
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        QJsonArray rows;
        for (int i = 1; i <= 4; ++i)
            rows.append(QJsonObject{{"id", QString("s%1").arg(i)}, {"updated_at", now}, {"user_id", "owner"}, {"bean_brand", "Roaster"},
                                    {"bean_type", "Recipe title"}, {"coffee_bag_id", b}});
        const QByteArray changed = page(rows);
        network.responses = {{changed}, {{}, QNetworkReply::ConnectionRefusedError}};
        AppSettings store;
        store.remove("visualizer/pullCursorWithBags");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*Visualizer sync failed.*shot or bag could not be synchronized.*"));
        sync.start();
        QTRY_VERIFY(!sync.m_running);
        QVERIFY(network.responses.isEmpty());
        QVERIFY(network.requests.at(3).url().query().contains("full=1"));
        QCOMPARE(network.requests.last().url().path(), "/api/coffee_bags/" + b);
        QVERIFY(!store.contains("visualizer/pullCursorWithBags"));
        QCOMPARE(pulled.size(), 0);
        // One detail and roaster lookup for the whole reassignment. Record the
        // counters at the inventory list request, before endPass resets them.
        QStringList examples;
        QList<int> moves;
        connect(&network, &QNetworkAccessManager::finished, &sync, [&](QNetworkReply* reply) {
            if (reply->url().path() == "/api/coffee_bags") {
                examples << sync.m_example;
                moves << sync.m_moved;
            }
        });
        auto pass = [&](bool first) {
            network.responses = {{changed}};
            if (first) {
                network.responses.append({json(target)});
                network.responses.append({brand});
            }
            network.responses.append({page({original, target})});
            network.responses.append({json(original)});
            if (!first) {
                network.responses.append({brand});
                network.responses.append({json(target)});
            }
            sync.start();
            QTRY_VERIFY(!sync.m_running);
            QVERIFY(network.responses.isEmpty());
            QCOMPARE(pulled.size(), 4);
            QCOMPARE(pulled.last()[2].toMap().value("beanType").toString(), QString("B"));
            QCOMPARE(store.value("visualizer/pullCursorWithBags").toLongLong(), now);
        };
        pass(true);
        pass(false);
        QCOMPARE(moves, QList<int>({4, 0}));
        QCOMPARE(examples.first().count("shot="), 1);
        QVERIFY(examples.last().isEmpty());

        // Review follows a reassignment outside the list window. The label
        // changed on the destination before the next inventory pass.
        original["name"] = "Latest";
        const QByteArray back = json({{"id", "s1"}, {"coffee_bag_id", a}});
        network.responses = {{back}, {json(original)}, {brand}};
        sync.refreshShot(shotId);
        QTRY_COMPARE(pulled.size(), 5);
        QCOMPARE(pulled.last()[2].toMap().value("beanType").toString(), QString("Latest"));
        QCOMPARE(store.value("visualizer/pullCursorWithBags").toLongLong(), now);

        // A stale reply or a disabled account must not start a bag lookup.
        for (int condition = 0; condition < 3; ++condition) {
            const auto count = network.requests.size();
            network.responses = {{shot, QNetworkReply::NoError, -1}};
            if (condition == 2) uploader.m_cmState = VisualizerUploader::CmState::PremiumNoCm;
            sync.refreshShot(shotId);
            QTRY_COMPARE(network.requests.size(), count + 1);
            if (condition == 0) uploader.noteShotPush(shotId);
            if (condition == 1) settings.visualizer()->setVisualizerUsername("another");
            release(network);
            QTRY_VERIFY(network.findChildren<QNetworkReply*>().isEmpty());
            QTRY_VERIFY(shots.isDbWorkIdle() && bags.isDbWorkIdle() && sync.m_resolving.isEmpty());
            settings.visualizer()->setVisualizerUsername("fixture");
            QCOMPARE(network.requests.size(), count + 1);
            QCOMPARE(pulled.size(), 5);
        }
        QTRY_VERIFY(shots.isDbWorkIdle() && bags.isDbWorkIdle());
        QVERIFY(sync.m_lastRecipeMatch.contains("source=" + a));
        QVERIFY(sync.m_lastRecipeMatch.contains("requested=" + b));
        QVERIFY(!sync.m_lastRecipeMatch.contains("Recipe title"));
        QCOMPARE(localBagEdit.size(), 0);
        QCOMPARE(localShotEdit.size(), 0);
        withRawDb(path, "viz_after_stale", [&](QSqlDatabase& db) {
            QHash<QString, VisualizerSync::ShotLink> links;
            QVERIFY(ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, {"s1"}, &links));
            QCOMPARE(links.value("s1").fromBag, a);
        });
        for (const auto& body : network.requestBodies)
            QVERIFY(body.isEmpty());
    }

    // Cross every local bean edit with independent rating and note edits.
    // Use a real recipe foreign key so a live recipe rename is visible separately
    // from both the label supplied by the shot API and the recorded coffee.
    void visualizerBag_mixedEdits()
    {
        namespace V = VisualizerSync;
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        withRawDb(path, "viz_mixed", [&](QSqlDatabase& db) {
            CoffeeBag a;
            a.roasterName = "Roaster";
            a.coffeeName = "Coffee A";
            a.visualizerBagId = "aa000000-0000-4000-8000-000000000001";
            CoffeeBag b = a;
            b.coffeeName = "Coffee B";
            b.visualizerBagId = "bb000000-0000-4000-8000-000000000002";
            const auto aId = CoffeeBagStorage::insertBagStatic(db, a);
            const auto bId = CoffeeBagStorage::insertBagStatic(db, b);
            QVERIFY(aId > 0 && bId > 0);
            const auto snapshot = CoffeeBagStorage::currentValuesIdStatic(db, aId);
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes (name, profile_title, drink_type, archived) "
                           "VALUES ('Morning', 'P', 'espresso', 0)"));
            const auto recipeId = q.lastInsertId();
            QVERIFY(q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, visualizer_id, "
                              "bean_values_id, recipe_id, enjoyment, espresso_notes) "
                              "VALUES ('mixed', 1000, 'P', 25, 'remote', ?, ?, 65, 'Local')"));
            q.addBindValue(snapshot);
            q.addBindValue(recipeId);
            QVERIFY(q.exec());
            const auto shotId = q.lastInsertId().toLongLong();
            QHash<QString, V::ShotLink> links;
            QVERIFY(ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, {"remote"}, &links));
            auto link = links.value("remote");
            QCOMPARE(link.shotId, shotId);
            QVERIFY(CoffeeBagStorage::updateBagFieldsStatic(db, aId, {{"coffeeName", "Later label"}}));
            QVERIFY(q.prepare("UPDATE recipes SET name = 'Evening' WHERE id = ?"));
            q.addBindValue(recipeId);
            QVERIFY(q.exec());

            const QList<quint32> beans{0, V::BeanBrand, V::BeanType, V::RoastDate, V::RoastLevel,
                                       V::CanonicalBean, V::CoffeeBag};
            const QList<quint32> scalars{0, V::Enjoyment, V::EspressoNotes, V::Enjoyment | V::EspressoNotes};
            for (const auto& destination : {QString(), a.visualizerBagId, b.visualizerBagId}) {
                link.toBag = destination;
                const auto remote = V::remoteShotValues({{"coffee_bag_id", destination}, {"bean_type", "Morning"},
                                                         {"bean_brand", "Wrong"}, {"espresso_enjoyment", 90},
                                                         {"espresso_notes", "<p>Remote</p>"}});
                for (auto bean : beans) {
                    for (auto scalar : scalars) {
                        QVERIFY(q.prepare("UPDATE shots SET bean_values_id = ?, visualizer_dirty = ?, "
                                          "enjoyment = 65, espresso_notes = 'Local' WHERE id = ?"));
                        q.addBindValue(snapshot);
                        q.addBindValue(bean | scalar);
                        q.addBindValue(shotId);
                        QVERIFY(q.exec());
                        QVariantMap written, before;
                        QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, shotId, remote, &written, &before, &link));
                        const bool moves = !bean && destination == b.visualizerBagId;
                        QCOMPARE(written.contains("bagId"), moves);
                        QVERIFY(q.exec("SELECT v.coffee_name, v.roaster_name, r.name, s.enjoyment, s.espresso_notes, "
                                       "s.visualizer_dirty FROM shots s JOIN bean_values v ON v.id = s.bean_values_id "
                                       "JOIN recipes r ON r.id = s.recipe_id WHERE s.visualizer_id = 'remote'"));
                        QVERIFY(q.next());
                        QCOMPARE(q.value(0).toString(), moves ? b.coffeeName : a.coffeeName);
                        QCOMPARE(q.value(1).toString(), a.roasterName);
                        QCOMPARE(q.value(2).toString(), QString("Evening"));
                        QCOMPARE(q.value(3).toInt(), scalar & V::Enjoyment ? 65 : 90);
                        QCOMPARE(q.value(4).toString(), scalar & V::EspressoNotes ? QString("Local") : QString("Remote"));
                        QCOMPARE(q.value(5).toUInt(), bean | scalar);
                        q.finish();
                    }
                }
            }
            // A duplicate link appearing between the network lookup and the
            // write makes either end ambiguous. Still take the unrelated score.
            QVERIFY(q.prepare("UPDATE shots SET bean_values_id = ?, visualizer_dirty = 0 WHERE id = ?"));
            q.addBindValue(snapshot);
            q.addBindValue(shotId);
            QVERIFY(q.exec());
            for (const auto& duplicate : {a, b}) {
                const auto extra = CoffeeBagStorage::insertBagStatic(db, duplicate);
                QVERIFY(extra > 0);
                QVERIFY(q.exec("UPDATE shots SET enjoyment = 65"));
                link.toBag = b.visualizerBagId;
                QVariantMap written, before;
                QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, shotId, {{"enjoyment", 90}}, &written, &before, &link));
                QCOMPARE(written.keys(), QStringList{"enjoyment"});
                QVERIFY(q.exec("UPDATE coffee_bags SET visualizer_bag_id = NULL WHERE id = " + QString::number(extra)));
            }

            // A name match is evidence only. Distinguish an incoming label,
            // a historical snapshot and a change introduced by reassignment.
            auto check = [&](const QString& title, const QString& label, const QString& destination,
                             const QString& expected) {
                QVERIFY(q.prepare("UPDATE recipes SET name = ? WHERE id = ?"));
                q.addBindValue(title);
                q.addBindValue(recipeId);
                QVERIFY(q.exec());
                link.remoteType = label;
                link.toBag = destination;
                QVariantMap changed, old;
                QString evidence;
                QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, shotId, {}, &changed, &old, &link, &evidence));
                if (expected.isEmpty()) QVERIFY(evidence.isEmpty());
                else QVERIFY2(evidence.startsWith(expected), qPrintable(evidence));
                QVERIFY(!evidence.contains(title));
                QVERIFY(!evidence.contains("Coffee"));
                QCOMPARE(changed.contains("bagId"), destination == b.visualizerBagId);
            };
            check("Evening", "Coffee A", {}, {});
            check("Evening", " EVENING ", {}, "before=0 shotApi=1 after=0 sourceBag=0");
            check("Roaster Coffee A", "Later label", {}, "before=1 shotApi=0 after=1 sourceBag=0");
            check("Coffee A", "Coffee A", {}, "before=1 shotApi=1 after=1 sourceBag=0");
            check("Coffee B", {}, b.visualizerBagId, "before=0 shotApi=absent after=1 sourceBag=0");
            QVERIFY(q.prepare("UPDATE shots SET bean_values_id = ? WHERE id = ?"));
            q.addBindValue(snapshot);
            q.addBindValue(shotId);
            QVERIFY(q.exec());

            // A late answer for the old upload must not even change the rating.
            QVERIFY(q.exec("UPDATE shots SET visualizer_id = 'replacement', enjoyment = 65"));
            QVariantMap written, before;
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, shotId, {{"enjoyment", 90}}, &written, &before, &link));
            QVERIFY(written.isEmpty());
            QVERIFY(q.exec("SELECT enjoyment, bean_values_id FROM shots WHERE visualizer_id = 'replacement'"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 65);
            QCOMPARE(q.value(1).toLongLong(), snapshot);
            q.finish();
        });
    }

    // A Visualizer bag of the same roast as a bag here with no Visualizer bag
    // links that bag rather than being refused on every pass, and the bag's
    // finished state here is what the next push sends.
    void visualizerBag_adoptsUnlinkedTwin()
    {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        withRawDb(path, "viz_twin", [&](QSqlDatabase& db) {
            using Result = CoffeeBagStorage::LinkResult;
            CoffeeBag local;
            local.roasterName = "Roaster";
            local.coffeeName = "Blend";
            local.roastDate = "2026-08-10";
            local.inInventory = false;
            const qint64 localId = CoffeeBagStorage::insertBagStatic(db, local);
            QVERIFY(localId > 0);
            const QString brand = "ee000000-0000-4000-8000-000000000005";
            const QJsonObject roaster{{"id", brand}, {"name", "Roaster"}};
            auto detailFor = [&](const QString& id) {
                return QJsonObject{{"id", id}, {"roaster_id", brand}, {"name", "Blend"},
                                   {"roast_date", "2026-08-10"}, {"archived_at", QJsonValue::Null}};
            };
            auto fieldsFor = [&](const QString& id) { return VisualizerSync::importedBag(detailFor(id), roaster); };
            auto adoptAs = [&](const QString& id) {
                return [detail = detailFor(id), brand](QSqlDatabase& tx, const CoffeeBag& twin) {
                    return VisualizerUploader::adoptBagInTransaction(tx, twin.toVariantMap(), detail, brand);
                };
            };
            const QString remote = "dd000000-0000-4000-8000-000000000004";
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, remote, fieldsFor(remote)), Result::Conflict);
            qint64 linked = 0;
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, remote, fieldsFor(remote), &linked, adoptAs(remote)),
                     Result::Adopted);
            QCOMPARE(linked, localId);
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, remote, {}, &linked), Result::Linked);
            QCOMPARE(linked, localId);
            QVERIFY(CoffeeBagStorage::loadBagStatic(db, localId).visualizerSyncPending);

            // A second Visualizer bag of that roast is a duplicate there: the
            // bag here keeps its link.
            const QString other = "ff000000-0000-4000-8000-000000000006";
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, other, fieldsFor(other), &linked, adoptAs(other)),
                     Result::Conflict);
            QCOMPARE(CoffeeBagStorage::loadBagStatic(db, localId).visualizerBagId, remote);

            // With several bags of that roast here, an unlinked one is taken
            // before a linked one even when only the linked one is open...
            QVERIFY(CoffeeBagStorage::updateBagFieldsStatic(db, localId, {{"inInventory", true}}));
            const qint64 finishedId = CoffeeBagStorage::insertBagStatic(db, local);
            const QString third = "ab000000-0000-4000-8000-000000000007";
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, third, fieldsFor(third), &linked, adoptAs(third)),
                     Result::Adopted);
            QCOMPARE(linked, finishedId);
            // ...and among unlinked ones, an open bag before a newer finished one.
            CoffeeBag open = local;
            open.inInventory = true;
            const qint64 openId = CoffeeBagStorage::insertBagStatic(db, open);
            QVERIFY(CoffeeBagStorage::insertBagStatic(db, local) > openId);
            const QString fourth = "ac000000-0000-4000-8000-000000000008";
            QCOMPARE(CoffeeBagStorage::resolveVisualizerBagStatic(db, fourth, fieldsFor(fourth), &linked, adoptAs(fourth)),
                     Result::Adopted);
            QCOMPARE(linked, openId);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT COUNT(*) FROM coffee_bags"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 4);
        });
    }

    void visualizerBag_movesOnlyCorrectedShots()
    {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        withRawDb(path, "viz_assignment", [&](QSqlDatabase& db) {
            using Result = CoffeeBagStorage::LinkResult;
            CoffeeBag source;
            source.roasterName = "Roaster";
            source.coffeeName = "Original";
            source.visualizerBagId = "aa000000-0000-4000-8000-000000000001";
            const qint64 sourceId = CoffeeBagStorage::insertBagStatic(db, source);
            QVERIFY(sourceId > 0);
            const qint64 original = CoffeeBagStorage::currentValuesIdStatic(db, sourceId);
            const QString target = "bb000000-0000-4000-8000-000000000002";
            const QString brand = "cc000000-0000-4000-8000-000000000003";
            QJsonObject detail{{"id", target}, {"roaster_id", brand}, {"name", "Original"},
                               {"archived_at", "2026-08-10T12:00:00Z"}};
            const QJsonObject roaster{{"id", brand}, {"name", "Roaster"}};
            auto resolve = [&] {
                return CoffeeBagStorage::resolveVisualizerBagStatic(db, target, VisualizerSync::importedBag(detail, roaster));
            };
            QCOMPARE(resolve(), Result::Conflict);
            detail["name"] = "Corrected";
            QCOMPARE(resolve(), Result::Imported);
            QCOMPARE(resolve(), Result::Linked);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT id, current_values_id, in_inventory FROM coffee_bags WHERE id <> " + QString::number(sourceId)));
            QVERIFY(q.next());
            const qint64 targetId = q.value(0).toLongLong();
            const qint64 corrected = q.value(1).toLongLong();
            QVERIFY(!q.value(2).toBool());
            QVERIFY(!q.next());

            QStringList ids;
            for (int i = 0; i < 6; ++i) {
                ids << QString("shot-%1").arg(i);
                QVERIFY(q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                                  "visualizer_id, bean_values_id) VALUES (?, ?, 'Recipe title', 25, ?, ?)"));
                q.addBindValue(ids.last());
                q.addBindValue(2000 + i);
                q.addBindValue(ids.last());
                q.addBindValue(original);
                QVERIFY(q.exec());
            }
            QHash<QString, VisualizerSync::ShotLink> links;
            QVERIFY(ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, ids, &links));
            QCOMPARE(links.size(), 6);
            QVariantMap written, previous;
            for (int i = 0; i < 5; ++i) {
                auto link = links.value(ids[i]);
                QCOMPARE(link.fromBag, source.visualizerBagId);
                link.toBag = target;
                if (i == 4)
                    QVERIFY(ShotHistoryStorage::markVisualizerDirtyStatic(db, link.shotId, VisualizerSync::CoffeeBag));
                QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, link.shotId, {{"enjoyment", 75}},
                                                                      &written, &previous, &link));
                QCOMPARE(written.value("enjoyment").toInt(), 75);
                if (i == 4) {
                    QVERIFY(!written.contains("bagId"));
                    continue;
                }
                QCOMPARE(previous.value("beanType").toString(), QString("Original"));
                QCOMPARE(written.value("beanType").toString(), QString("Corrected"));
                QCOMPARE(written.value("bagId").toLongLong(), targetId);
                QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, link.shotId, {}, &written, &previous, &link));
                QVERIFY(written.isEmpty());
            }
            QVERIFY(CoffeeBagStorage::updateBagFieldsStatic(db, targetId, {{"coffeeName", "New label"}}));
            QVERIFY(CoffeeBagStorage::currentValuesIdStatic(db, targetId) != corrected);
            QVERIFY(ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, ids, &links));
            auto same = links.value(ids.first());
            same.toBag = target;
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, same.shotId, {}, &written, &previous, &same));
            QVERIFY(written.isEmpty());
            QVERIFY(q.exec("SELECT bean_values_id, visualizer_dirty, profile_name FROM shots ORDER BY timestamp"));
            for (int i = 0; i < 6; ++i) {
                QVERIFY(q.next());
                QCOMPARE(q.value(0).toLongLong(), i < 4 ? corrected : original);
                QCOMPARE(q.value(1).toUInt(), i == 4 ? quint32(VisualizerSync::CoffeeBag) : 0u);
                QCOMPARE(q.value(2).toString(), QString("Recipe title"));
            }
        });
    }

    // visualizer-two-way-sync: an edit marks only the Visualizer fields whose
    // value it changes (a form re-saving everything must not), a send clears
    // only what it carried and only if no edit landed since, and a pull writes
    // around a field edited here and not yet sent without marking anything.
    void visualizerDirty_marksClearsAndGuardsPulls() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        using namespace VisualizerSync;

        qint64 shotId = 0;
        withRawDb(path, "vizdirty_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, enjoyment, "
                           "grinder_setting) VALUES ('viz-dirty', 1000, 'P', 25.0, 70, '2.4')"));
            shotId = q.lastInsertId().toLongLong();
        });
        QVERIFY(shotId > 0);

        withRawDb(path, "vizdirty_run", [&](QSqlDatabase& db) {
            quint32 dirty = 0;
            qint64 seq = 0;
            // Same rating (as a double and as a string), an empty barista over
            // NULL, a zero TDS over NULL: nothing moved, so neither the fields
            // nor the seq do.
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(
                db, shotId, {{"enjoyment", 70.0}, {"barista", QString()}, {"grinderSetting", "2.4"},
                             {"drinkTds", 0.0}}));
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, {{"enjoyment", "70"}}));
            // The refractometer temperature is saved but Visualizer has no field for it.
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, {{"drinkTdsTempC", 21.5}}));
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, 0u);
            QCOMPARE(seq, qint64(0));
            QCOMPARE(ShotHistoryStorage::loadShotRecordStatic(db, shotId).drinkTdsTempC, 21.5);

            // On a shot of its own, since a TDS change marks Visualizer fields: the
            // temperature belongs to the reading, so a TDS write without one keeps it
            // only while the TDS is unchanged, and 0 is stored as NULL like the insert.
            QSqlQuery seed(db);
            QVERIFY(seed.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, drink_tds, "
                              "drink_tds_temp_c) VALUES ('tds-temp', 1001, 'P', 25.0, 9.0, 21.5)"));
            const qint64 tempShot = seed.lastInsertId().toLongLong();
            const auto tempC = [&] { return ShotHistoryStorage::loadShotRecordStatic(db, tempShot).drinkTdsTempC; };
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, tempShot, {{"drinkTds", 9.0}}));
            QCOMPARE(tempC(), 21.5);
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, tempShot, {{"drinkTds", 9.1}}));
            QCOMPARE(tempC(), 0.0);
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, tempShot, {{"drinkTds", 9.2}, {"drinkTdsTempC", 22.0}}));
            QCOMPARE(tempC(), 22.0);
            // A Visualizer pull that changes the TDS clears it too, and says so. The edits
            // above are first marked sent, or the pull would rightly leave them alone.
            quint32 tempDirty = 0;
            qint64 tempSeq = 0;
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, tempShot, &tempDirty, &tempSeq));
            QVERIFY(ShotHistoryStorage::clearVisualizerDirtyStatic(db, tempShot, tempDirty, tempSeq));
            QVariantMap pulled;
            QVariantMap before;
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, tempShot, {{"drinkTds", 9.5}}, &pulled, &before));
            QCOMPARE(tempC(), 0.0);
            QVERIFY(pulled.contains("drinkTdsTempC"));
            QCOMPARE(pulled.value("drinkTdsTempC").toDouble(), 0.0);
            QCOMPARE(before.value("drinkTdsTempC").toDouble(), 22.0);
            // A pull does not touch a TDS edited here and not yet sent, nor its temperature.
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, tempShot, {{"drinkTds", 9.6}, {"drinkTdsTempC", 21.0}}));
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(db, tempShot, {{"drinkTds", 9.8}}, &pulled, &before));
            QCOMPARE(tempC(), 21.0);
            QVERIFY(!pulled.contains("drinkTdsTempC"));
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, tempShot, {{"drinkTdsTempC", 0.0}}));
            QVERIFY(seed.exec(QString("SELECT drink_tds_temp_c IS NULL FROM shots WHERE id = %1").arg(tempShot)));
            QVERIFY(seed.next());
            QVERIFY(seed.value(0).toBool());

            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, {{"enjoyment", 85}, {"barista", "Jeff"}}));
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, quint32(Enjoyment | Barista));

            // An edit after the send read its seq keeps every bit.
            const qint64 sentSeq = seq;
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, {{"enjoyment", 90}}));
            QVERIFY(ShotHistoryStorage::clearVisualizerDirtyStatic(db, shotId, Enjoyment | Barista, sentSeq));
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, quint32(Enjoyment | Barista));
            QVERIFY(ShotHistoryStorage::clearVisualizerDirtyStatic(db, shotId, Barista, seq));
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, quint32(Enjoyment));
            // A link marked unsent again outlives a send that carried it.
            QVERIFY(ShotHistoryStorage::markVisualizerDirtyStatic(db, shotId, VisualizerSync::CoffeeBag));
            QVERIFY(ShotHistoryStorage::clearVisualizerDirtyStatic(db, shotId, VisualizerSync::CoffeeBag, seq));
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, quint32(Enjoyment | VisualizerSync::CoffeeBag));
            QVERIFY(ShotHistoryStorage::clearVisualizerDirtyStatic(db, shotId, VisualizerSync::CoffeeBag, seq));

            // The pull takes the grind changed there and keeps the unsent rating.
            QVariantMap written;
            QVariantMap previous;
            QVERIFY(ShotHistoryStorage::applyVisualizerPullStatic(
                db, shotId, {{"enjoyment", 60}, {"grinderSetting", "2.6"}}, &written, &previous));
            QCOMPARE(written.keys(), QStringList{QStringLiteral("grinderSetting")});
            QCOMPARE(previous.value("grinderSetting").toString(), QStringLiteral("2.4"));
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("SELECT enjoyment, grinder_setting, visualizer_dirty FROM shots WHERE id = %1")
                               .arg(shotId)));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 90);
            QCOMPARE(q.value(1).toString(), QStringLiteral("2.6"));
            QCOMPARE(q.value(2).toUInt(), quint32(Enjoyment));
        });
    }

    // Migration 43 adds the sync columns to an existing database, with existing
    // shots starting clean (nothing unsent) and bags never seen.
    void v42ToV43AddsVisualizerSyncColumns() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        qint64 shotId = 0;
        withRawDb(path, "v43_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("DELETE FROM schema_version"));
            QVERIFY(q.exec("INSERT INTO schema_version (version) VALUES (42)"));
            QVERIFY(q.exec("ALTER TABLE shots DROP COLUMN visualizer_dirty"));
            QVERIFY(q.exec("ALTER TABLE shots DROP COLUMN visualizer_dirty_seq"));
            QVERIFY(q.exec("ALTER TABLE coffee_bags DROP COLUMN visualizer_seen"));
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                           "VALUES ('m43-a', 2000, 'P', 25.0)"));
            shotId = q.lastInsertId().toLongLong();
        });

        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v43_verify", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            quint32 dirty = 1;
            qint64 seq = 1;
            QVERIFY(ShotHistoryStorage::readVisualizerDirtyStatic(db, shotId, &dirty, &seq));
            QCOMPARE(dirty, 0u);
            QCOMPARE(seq, qint64(0));
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT visualizer_seen FROM coffee_bags LIMIT 0"));
        });
    }

    // Migration 45 offers every shot already on the Decent account for
    // re-upload (its times went as UTC), and no other shot.
    void v44ToV45MarksDecentShotsForResend() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v45_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("DELETE FROM schema_version"));
            QVERIFY(q.exec("INSERT INTO schema_version (version) VALUES (44)"));
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, decent_uploaded_at) "
                           "VALUES ('m45-uploaded', 2000, 'P', 25.0, 1000)"));
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                           "VALUES ('m45-not-uploaded', 3000, 'P', 25.0)"));
        });

        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v45_verify", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT uuid, decent_replace_pending FROM shots WHERE uuid LIKE 'm45-%' ORDER BY uuid"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QStringLiteral("m45-not-uploaded"));
            QCOMPARE(q.value(1).toInt(), 0);
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toString(), QStringLiteral("m45-uploaded"));
            QCOMPARE(q.value(1).toInt(), 1);
        });
    }

    // Migration 53 (#2185): a milk-free recipe stops naming a pitcher, so
    // activating it cannot recreate a deleted one. Milk recipes and a
    // deliberate Heater off are untouched; an absent hasMilk reads as no milk.
    void v52ToV53ClearsPitcherFromMilkFreeRecipes() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        const QString pitcher = QStringLiteral(
            "\"pitcherName\":\"Large Jug\",\"durationSec\":40,\"flow\":150,\"temperatureC\":160");
        const QList<QPair<QString, QString>> recipes = {
            {"m53-espresso", "{\"hasMilk\":false,\"milkWeightG\":220," + pitcher + "}"},
            {"m53-latte", "{\"hasMilk\":true,\"milkWeightG\":220," + pitcher + "}"},
            {"m53-heater-off", "{\"hasMilk\":false,\"heaterOff\":true}"},
            {"m53-no-flag", "{" + pitcher + "}"},
        };
        withRawDb(path, "v53_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("DELETE FROM schema_version"));
            QVERIFY(q.exec("INSERT INTO schema_version (version) VALUES (52)"));
            for (const auto& [name, steam] : recipes) {
                q.prepare("INSERT INTO recipes (name, profile_title, steam_json) VALUES (?, 'P', ?)");
                q.addBindValue(name);
                q.addBindValue(steam);
                QVERIFY(q.exec());
            }
        });

        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v53_verify", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT name, steam_json FROM recipes WHERE name LIKE 'm53-%'"));
            // Re-serialised through QJsonObject (sorted keys) so the comparison prints on failure.
            QHash<QString, QByteArray> steam;
            while (q.next())
                steam.insert(q.value(0).toString(), QJsonDocument(QJsonDocument::fromJson(
                    q.value(1).toString().toUtf8()).object()).toJson(QJsonDocument::Compact));
            QCOMPARE(steam.value("m53-espresso"), QByteArray(R"({"hasMilk":false})"));
            QCOMPARE(steam.value("m53-no-flag"), QByteArray("{}"));
            QCOMPARE(steam.value("m53-heater-off"), QByteArray(R"({"hasMilk":false,"heaterOff":true})"));
            QCOMPARE(steam.value("m53-latte"), QByteArray(
                R"({"durationSec":40,"flow":150,"hasMilk":true,"milkWeightG":220,"pitcherName":"Large Jug","temperatureC":160})"));
        });
    }

    // Migration 55 (recipes-link-bag-only): a recipe's bean becomes its bag.
    // Identity-only recipes link a same-bean bag of their kind (Bean Base id
    // first, then open before finished) or share one new finished bag; a
    // dangling link with an identity is relinked, one without is cleared; the
    // copied columns are gone. A created bag still wakes on restock.
    void v54ToV55LinksRecipeIdentitiesToBags() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v55_seed", [&](QSqlDatabase& db) {
            QVERIFY(ShotRowFixtures::restoreLegacyBeanShape(db));
            QSqlQuery q(db);
            QVERIFY(q.exec("DELETE FROM schema_version"));
            QVERIFY(q.exec("INSERT INTO schema_version (version) VALUES (54)"));
            for (const char* column : {"beanbase_id", "roaster_name", "coffee_name"})
                QVERIFY(q.exec(QString("ALTER TABLE recipes ADD COLUMN %1 TEXT").arg(QLatin1String(column))));
            QVERIFY(q.exec("INSERT INTO coffee_bags (id, roaster_name, coffee_name, beanbase_id, kind, in_inventory) VALUES "
                           "(1, 'Onyx', 'Geometry', 'bb-geo', 'coffee', 0), "
                           "(2, 'onyx', 'GEOMETRY', NULL, 'coffee', 1), "
                           "(3, 'Leaf', 'Sencha', NULL, 'tea', 1)"));
            // m55-canon: Bean Base match wins over the open name match.
            // m55-new-a/b: no bag of that bean -> one shared finished bag.
            // m55-tea-shots: no stored type, its shots used a tea bag.
            // m55-tea-water: no stored type, no profile, a hot-water block.
            // m55-dangling-id: bag 99 is gone, identity present.
            // m55-dangling-bare: bag 98 is gone, no identity.
            // m55-live: a live link keeps it, whatever identity was copied.
            QVERIFY(q.exec("INSERT INTO recipes (name, profile_title, drink_type, bag_id, beanbase_id, roaster_name, coffee_name, hot_water_json) VALUES "
                           "('m55-canon', 'P', 'espresso', NULL, 'bb-geo', 'Onyx', 'Geometry', NULL), "
                           "('m55-new-a', 'P', 'espresso', NULL, NULL, 'Roaster', 'Kenya', NULL), "
                           "('m55-new-b', 'P', 'latte', NULL, NULL, 'ROASTER', 'kenya', NULL), "
                           "('m55-tea-shots', 'P', NULL, NULL, NULL, 'Leaf', 'Sencha', NULL), "
                           "('m55-tea-water', '', NULL, NULL, NULL, 'Leaf', 'Gyokuro', '{\"hasWater\":true}'), "
                           "('m55-dangling-id', 'P', 'espresso', 99, NULL, 'Onyx', 'Geometry', NULL), "
                           "('m55-dangling-bare', 'P', 'espresso', 98, NULL, NULL, NULL, NULL), "
                           "('m55-live', 'P', 'espresso', 2, NULL, 'Leaf', 'Sencha', NULL)"));
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, recipe_id, bag_id) "
                           "SELECT 'm55-shot', 1000, 'P', 20.0, id, 3 FROM recipes WHERE name = 'm55-tea-shots'"));
            // SQLite refuses to drop an indexed column, so the first upgrade fails at its last drop.
            QVERIFY(q.exec("CREATE INDEX m55_blocker ON recipes(coffee_name)"));
        });

        {
            ShotHistoryStorage s;
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("migration 55 incomplete at coffee_name"));
            initAndClose(path, s);
        }
        withRawDb(path, "v55_rolled_back", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), 54);
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT COUNT(*) FROM coffee_bags") && q.next());
            QCOMPARE(q.value(0).toInt(), 3);
            QVERIFY(q.exec("SELECT bag_id FROM recipes WHERE name = 'm55-canon'") && q.next());
            QVERIFY(q.value(0).isNull());
            QVERIFY(q.exec("DROP INDEX m55_blocker"));
        });
        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v55_verify", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            QSqlQuery q(db);
            const QStringList dropped{"beanbase_id", "roaster_name", "coffee_name"};
            QVERIFY(q.exec("PRAGMA table_info(recipes)"));
            while (q.next())
                QVERIFY2(!dropped.contains(q.value(1).toString()), qPrintable(q.value(1).toString()));
            QHash<QString, qint64> bagOf;
            QVERIFY(q.exec("SELECT name, COALESCE(bag_id, 0) FROM recipes WHERE name LIKE 'm55-%'"));
            while (q.next())
                bagOf.insert(q.value(0).toString(), q.value(1).toLongLong());
            QCOMPARE(bagOf.value("m55-canon"), qint64(1));
            QCOMPARE(bagOf.value("m55-dangling-id"), qint64(2));
            QCOMPARE(bagOf.value("m55-dangling-bare"), qint64(0));
            QCOMPARE(bagOf.value("m55-live"), qint64(2));
            QCOMPARE(bagOf.value("m55-tea-shots"), qint64(3));
            const qint64 created = bagOf.value("m55-new-a");
            QVERIFY(created > 3);
            QCOMPARE(bagOf.value("m55-new-b"), created);
            const CoffeeBag createdBag = CoffeeBagStorage::loadBagStatic(db, created);
            QCOMPARE(createdBag.kind, QString("coffee"));
            QVERIFY(!createdBag.inInventory);
            const CoffeeBag water = CoffeeBagStorage::loadBagStatic(db, bagOf.value("m55-tea-water"));
            QCOMPARE(water.kind, QString("tea"));
            QCOMPARE(water.coffeeName, QString("Gyokuro"));

            CoffeeBag restock; restock.roasterName = "Roaster"; restock.coffeeName = "Kenya";
            const qint64 restockId = CoffeeBagStorage::insertBagStatic(db, restock);
            // Both Kenya recipes wake (different drink types are not twins).
            QCOMPARE(RecipeStorage::relinkForRestockedBagStatic(db, restockId).size(), 2);
        });
    }

    // Migration 57 (limit-visualizer-bag-import): an imported bag nobody touched
    // goes; one reason to keep it is enough.
    void v56ToV57RemovesUnusedVisualizerBags() {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        const QHash<QString, QString> changes = {
            {"selected", "UPDATE coffee_bags SET last_used = 1500 WHERE id = %1"},
            {"edited", "UPDATE coffee_bags SET updated_at = 1500 WHERE id = %1"},
            {"finished", "UPDATE coffee_bags SET in_inventory = 0 WHERE id = %1"},
            {"later", "UPDATE coffee_bags SET created_at = 1000 + 3 * 86400, updated_at = 1000 + 3 * 86400 WHERE id = %1"},
            {"own", "UPDATE coffee_bags SET visualizer_bag_id = NULL WHERE id = %1"},
            // Older than the import, so it must not decide which day that was.
            {"older", "UPDATE coffee_bags SET created_at = 1, updated_at = 1, last_used = 1 WHERE id = %1"},
            {"recipe", "INSERT INTO recipes (name, profile_title, bag_id) VALUES ('m57', 'P', %1)"},
            {"shot", "INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, bean_values_id) "
                     "SELECT 'm57', 1000, 'P', 25, current_values_id FROM coffee_bags WHERE id = %1"},
        };
        withRawDb(path, "v57_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QStringList names = changes.keys();
            for (int i = 0; i < 10; ++i) names << QString("unused %1").arg(i);
            for (const QString& name : std::as_const(names)) {
                CoffeeBag bag;
                bag.roasterName = "Roaster";
                bag.coffeeName = name;
                bag.visualizerBagId = QUuid::createUuid().toString(QUuid::WithoutBraces);
                const qint64 id = CoffeeBagStorage::insertBagStatic(db, bag);
                QVERIFY(id > 0);
                QVERIFY(q.exec(QString("UPDATE coffee_bags SET created_at = 1000, updated_at = 1000 WHERE id = %1").arg(id)));
                if (changes.contains(name))
                    QVERIFY2(q.exec(changes.value(name).arg(id)), qPrintable(q.lastError().text()));
            }
        });
        // The second run finds only "later" unused: with the import all gone or
        // in use, a lone bag must not be taken for it.
        for (int run = 0; run < 2; ++run) {
            withRawDb(path, "v57_rewind", [&](QSqlDatabase& db) {
                QVERIFY(QSqlQuery(db).exec("UPDATE schema_version SET version = 56"));
            });
            { ShotHistoryStorage s; initAndClose(path, s); }
            withRawDb(path, "v57_verify", [&](QSqlDatabase& db) {
                QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
                QSqlQuery q(db);
                QVERIFY(q.exec("SELECT coffee_name FROM bean_values"));
                QStringList kept;
                while (q.next()) kept << q.value(0).toString();
                QStringList expected = changes.keys();
                kept.sort();
                expected.sort();
                QCOMPARE(kept, expected);
            });
        }
    }

    // Migration 56 (version-coffee-bags): each shot links a row holding what
    // it recorded — its bag's current row when equal (a legacy roast-date
    // format and bag markers aside), another row of its bag after a rename, a
    // placed bag when its own is gone — with imported bean notes kept.
    void v55ToV56LinksShotsToTheValuesTheyRecorded() {
        QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        qint64 bagId = 0;
        withRawDb(path, "v56_seed", [&](QSqlDatabase& db) {
            QVERIFY(ShotRowFixtures::restoreLegacyBeanShape(db));
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE schema_version SET version = 55"));
            QVERIFY(q.exec("INSERT INTO coffee_bags (roaster_name, coffee_name, roast_date, beanbase_json) "
                           "VALUES ('Prodigal', 'Peru Honey V2', '2026-01-05', "
                           "'{\"origin\":\"Peru\",\"linkDead\":true}')"));
            bagId = q.lastInsertId().toLongLong();
            const auto shot = [&](const QString& uuid, const QVariant& bag, const QString& coffee,
                                  const QString& roast, const QString& blob, const QString& notes) {
                q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, bag_id, "
                          "bean_brand, bean_type, roast_date, beanbase_json, bean_notes, espresso_notes) "
                          "VALUES (?, 1000, 'P', 30, ?, ?, ?, ?, ?, ?, 'tasty')");
                q.addBindValue(uuid); q.addBindValue(bag);
                q.addBindValue(coffee.isEmpty() ? QString() : QStringLiteral("Prodigal"));
                q.addBindValue(coffee); q.addBindValue(roast);
                q.addBindValue(blob.isEmpty() ? QVariant() : QVariant(blob));
                q.addBindValue(notes.isEmpty() ? QVariant() : QVariant(notes));
                QVERIFY(q.exec());
            };
            shot("same", bagId, "Peru Honey V2", "2026/01/05", R"({"linkChecked":true,"origin":"Peru"})", {});
            shot("renamed-a", bagId, "Peru Honey", "2026-01-05", R"({"origin":"Peru"})", {});
            shot("renamed-b", bagId, "Peru Honey", "2026-01-05", R"({"origin":"Peru"})", {});
            shot("gone-bag", 999, "Geometry", "", {}, "Imported notes");
            shot("no-bean", QVariant(), "", "", {}, {});
            // The coffee bag's names on a bag-less tea shot: a tea bag of its own.
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, beverage_type, "
                           "bean_brand, bean_type, roast_date) VALUES ('tea', 1000, 'P', 30, 'tea', "
                           "'Prodigal', 'Peru Honey V2', '2026-01-05')"));
        });
        { ShotHistoryStorage s; initAndClose(path, s); }

        withRawDb(path, "v56_verify", [&](QSqlDatabase& db) {
            QCOMPARE(getSchemaVersion(db), ShotHistoryStorage::kCurrentSchemaVersion);
            QVERIFY(!hasColumn(db, "shots", "bean_brand"));
            QVERIFY(!hasColumn(db, "coffee_bags", "roaster_name"));
            const auto row = [&](const char* uuid) {
                QSqlQuery q(db);
                q.prepare("SELECT s.bean_values_id, v.bag_id, v.coffee_name, v.bean_notes, v.beanbase_json "
                          "FROM shots s LEFT JOIN bean_values v ON v.id = s.bean_values_id WHERE s.uuid = ?");
                q.addBindValue(QString::fromLatin1(uuid));
                QVariantList r;
                if (q.exec() && q.next())
                    for (int i = 0; i < 5; ++i) r << q.value(i);
                return r;
            };
            const qint64 current = CoffeeBagStorage::currentValuesIdStatic(db, bagId);
            QCOMPARE(row("same").value(0).toLongLong(), current);
            const QVariantList renamed = row("renamed-a");
            QVERIFY(renamed.value(0).toLongLong() != current);
            QCOMPARE(renamed.value(1).toLongLong(), bagId);
            QCOMPARE(renamed.value(2).toString(), QString("Peru Honey"));
            QCOMPARE(row("renamed-b").value(0), renamed.value(0));
            const QVariantList gone = row("gone-bag");
            QVERIFY(gone.value(1).toLongLong() > 0 && gone.value(1).toLongLong() != bagId);
            QCOMPARE(gone.value(3).toString(), QString("Imported notes"));
            QVERIFY(!CoffeeBagStorage::loadBagStatic(db, gone.value(1).toLongLong()).inInventory);
            QVERIFY(row("no-bean").value(0).isNull());
            const qint64 teaBag = row("tea").value(1).toLongLong();
            QVERIFY(teaBag > 0 && teaBag != bagId);
            QCOMPARE(CoffeeBagStorage::loadBagStatic(db, teaBag).kind, QString("tea"));
            // The marker stayed on the bag, out of its values.
            QVERIFY(!row("same").value(4).toString().contains("link"));
            QVERIFY(CoffeeBagStorage::loadBagStatic(db, bagId).beanBaseData.contains("linkDead"));
            // shots_fts was rebuilt without the bean text.
            QSqlQuery fts(db);
            QVERIFY(fts.exec("SELECT COUNT(*) FROM shots_fts WHERE shots_fts MATCH 'tasty'") && fts.next());
            QCOMPARE(fts.value(0).toInt(), 5);
        });
    }

    // ==========================================
    // Schema version has exactly one row
    // ==========================================

    void schemaVersionSingleRow() {
        QString path = freshDbPath();
        ShotHistoryStorage storage;
        initAndClose(path, storage);

        withRawDb(path, "single_row", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.exec("SELECT COUNT(*) FROM schema_version");
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 1);
        });
    }

    // ==========================================
    // lastSavedShotId seed at initialize() (review-page sticky-sync gate
    // input — the gate compares synchronously with no fallback, so this
    // seed is the only thing keeping "most recent shot" correct across
    // app restarts)
    // ==========================================

    void lastSavedShotIdSeededFromMaxId() {
        QString path = freshDbPath();

        // Empty DB: MAX(id) is NULL -> toLongLong() -> 0 (the load-bearing
        // conversion the code comment promises).
        {
            ShotHistoryStorage s;
            QVERIFY(s.initialize(path));
            QCOMPARE(s.lastSavedShotId(), qint64(0));
            s.close();
        }

        // Insert three shots, then construct a SECOND instance — modelling an
        // app restart (distinct from the save-time assignment, which only
        // covers the session the shot was pulled in).
        qint64 newestId = -1;
        withRawDb(path, "seed_insert", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            for (int i = 0; i < 3; i++) {
                q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                          "VALUES (:u, :t, 'P', 25.0)");
                q.bindValue(":u", QString("seed-uuid-%1").arg(i));
                q.bindValue(":t", 1000 + i);
                QVERIFY(q.exec());
                newestId = q.lastInsertId().toLongLong();
            }
        });
        {
            ShotHistoryStorage s;
            QVERIFY(s.initialize(path));
            QCOMPARE(s.lastSavedShotId(), newestId);
            s.close();
        }

        // Delete the newest row; a fresh instance must seed the surviving
        // MAX(id), not the deleted id and not 0 (catches a future rewrite
        // that caches the value instead of querying live).
        withRawDb(path, "seed_delete", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("DELETE FROM shots WHERE id = %1").arg(newestId)));
        });
        {
            ShotHistoryStorage s;
            QVERIFY(s.initialize(path));
            QCOMPARE(s.lastSavedShotId(), newestId - 1);
            s.close();
        }
    }

    // loadShotRecordStatic reads equipment_id/rpm by positional index (39/40);
    // guard the round-trip and the NULL→0 mapping so a future SELECT-list edit
    // that shifts those columns fails loudly.
    void v22_shotEquipmentRpmRoundTrip() {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        qint64 withEq = -1, without = -1;
        withRawDb(path, "v22_rt_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                      "equipment_id, rpm, grinder_setting) VALUES ('eq-1', 1000, 'P', 30, ?, ?, '2.4')");
            q.addBindValue((qint64)7); q.addBindValue(1400);
            QVERIFY(q.exec()); withEq = q.lastInsertId().toLongLong();
            QSqlQuery q2(db);
            QVERIFY(q2.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                            "VALUES ('eq-2', 2000, 'P', 30)"));
            without = q2.lastInsertId().toLongLong();
        });
        withRawDb(path, "v22_rt_load", [&](QSqlDatabase& db) {
            const ShotRecord r = ShotHistoryStorage::loadShotRecordStatic(db, withEq);
            QCOMPARE(r.equipmentId, (qint64)7);
            QCOMPARE(r.rpm, (qint64)1400);
            const ShotRecord r2 = ShotHistoryStorage::loadShotRecordStatic(db, without);
            QCOMPARE(r2.equipmentId, (qint64)0);   // NULL equipment_id -> 0
            QCOMPARE(r2.rpm, (qint64)0);           // NULL rpm -> 0
        });
    }

    // add-ai-taste-intake: loadShotRecordStatic reads taste_balance/taste_body by
    // positional index (52/53, appended to the SELECT), and convertShotRecord
    // copies them into the projection. Guard the full write→read→project round-trip
    // so a SELECT-list edit that shifts those columns fails loudly.
    // add-shot-flow-calibration: the same guard v22 and v33 established for
    // their positionally-read columns. flow_calibration is read as
    // query.value(56) in loadShotRecordStatic(), so a future SELECT-list edit
    // that shifts it would silently load the wrong field. This walks the
    // production path: write, load into a ShotRecord, project. It also pins the
    // 0-means-unrecorded contract, which is the reason the column is nullable.
    void v39_flowCalibrationReadRoundTrip() {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        qint64 recorded = -1, unrecorded = -1;
        withRawDb(path, "v39_rt_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                           "flow_calibration) VALUES ('flowcal-rt', 1000, 'P', 30, 1.35)"));
            recorded = q.lastInsertId().toLongLong();
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                           "VALUES ('flowcal-rt-null', 1001, 'P', 30)"));
            unrecorded = q.lastInsertId().toLongLong();
        });
        QVERIFY(recorded > 0 && unrecorded > 0);
        withRawDb(path, "v39_rt_load", [&](QSqlDatabase& db) {
            const ShotRecord r = ShotHistoryStorage::loadShotRecordStatic(db, recorded);
            QCOMPARE(r.flowCalibration, 1.35);
            const ShotProjection p = ShotHistoryStorage::convertShotRecord(r);
            QCOMPARE(p.flowCalibration, 1.35);
            QCOMPARE(p.toVariantMap().value(QStringLiteral("flowCalibration")).toDouble(), 1.35);

            // A NULL column must arrive as 0 and then vanish from the payload —
            // never as 1.0, which is a real multiplier.
            const ShotRecord n = ShotHistoryStorage::loadShotRecordStatic(db, unrecorded);
            QCOMPARE(n.flowCalibration, 0.0);
            QVERIFY(!ShotHistoryStorage::convertShotRecord(n).toVariantMap()
                         .contains(QStringLiteral("flowCalibration")));
        });
    }

    void v33_tasteAxesReadRoundTrip() {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }
        qint64 shotId = -1;
        withRawDb(path, "v33_rt_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds) "
                           "VALUES ('taste-rt', 1000, 'P', 30)"));
            shotId = q.lastInsertId().toLongLong();
            QVariantMap meta;
            meta["tasteBalance"] = QStringLiteral("sour");
            meta["tasteBody"] = QStringLiteral("heavy");
            QVERIFY(ShotHistoryStorage::updateShotMetadataStatic(db, shotId, meta));
        });
        QVERIFY(shotId > 0);
        withRawDb(path, "v33_rt_load", [&](QSqlDatabase& db) {
            const ShotRecord r = ShotHistoryStorage::loadShotRecordStatic(db, shotId);
            QCOMPARE(r.tasteBalance, QStringLiteral("sour"));
            QCOMPARE(r.tasteBody, QStringLiteral("heavy"));
            const ShotProjection p = ShotHistoryStorage::convertShotRecord(r);
            QCOMPARE(p.tasteBalance, QStringLiteral("sour"));
            QCOMPARE(p.tasteBody, QStringLiteral("heavy"));
        });
    }

    // loadShotRecordStatic resolves grinder brand/model/burrs through the
    // equipment_id JOIN (the per-shot columns are gone — migration 23) and
    // derives equipmentState from the package's in_inventory + superseded_by
    // lineage (add-equipment-packages 4.1 / 4b.7). Also pins that grinder
    // identity is NOT in shots_fts anymore (search resolves via the pointer).
    void v23_grinderResolvesViaJoinAndLineage() {
        const QString path = freshDbPath();
        { ShotHistoryStorage s; initAndClose(path, s); }

        qint64 curShot = -1, olderShot = -1, retiredShot = -1, noEqShot = -1;
        withRawDb(path, "v23_join_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            // A newer package, an in-inventory current one, an "older" (superseded
            // by the newer) and a "retired" (out of inventory, no successor).
            QVERIFY(q.exec("INSERT INTO equipment_packages (name, in_inventory) VALUES ('New', 1)"));
            const qint64 newer = q.lastInsertId().toLongLong();
            QVERIFY(q.exec("INSERT INTO equipment_packages (name, in_inventory) VALUES ('Cur', 1)"));
            const qint64 cur = q.lastInsertId().toLongLong();
            q.prepare("INSERT INTO equipment_packages (name, in_inventory, superseded_by) VALUES ('Old', 0, ?)");
            q.addBindValue(newer); QVERIFY(q.exec());
            const qint64 older = q.lastInsertId().toLongLong();
            QVERIFY(q.exec("INSERT INTO equipment_packages (name, in_inventory) VALUES ('Ret', 0)"));
            const qint64 retired = q.lastInsertId().toLongLong();

            auto addGrinder = [&](qint64 pkg, const QString& brand, const QString& model, const QString& burrs) {
                QSqlQuery gi(db);
                gi.prepare("INSERT INTO equipment_items (package_id, kind, brand, model, attrs) "
                           "VALUES (?, 'grinder', ?, ?, ?)");
                gi.addBindValue(pkg); gi.addBindValue(brand); gi.addBindValue(model);
                gi.addBindValue(QString(R"({"burrs":"%1","rpmCapable":true})").arg(burrs));
                QVERIFY(gi.exec());
            };
            addGrinder(cur, "Niche", "Zero", "63mm conical");
            addGrinder(older, "Turin", "DF83V", "83mm flat steel");
            addGrinder(retired, "Mazzer", "Major", "83mm");

            // Basket on the current package only — pins the loadShotRecordStatic
            // basket JOIN, which reads eb.brand/eb.model by POSITIONAL index
            // (cols 44/45). A future SELECT-list edit that shifts those columns
            // would silently mis-resolve the basket; this assertion catches it.
            QSqlQuery bi(db);
            bi.prepare("INSERT INTO equipment_items (package_id, kind, brand, model, attrs) "
                       "VALUES (?, 'basket', 'Decent', '18g Ridgeless', '{}')");
            bi.addBindValue(cur);
            QVERIFY(bi.exec());

            // Puck prep on the current package — pins the loadShotRecordStatic
            // puckprep JOIN, which reads epp.model by POSITIONAL index (col 46).
            // The canonical flag string lives in the item's `model` column.
            QSqlQuery pi(db);
            pi.prepare("INSERT INTO equipment_items (package_id, kind, brand, model, attrs) "
                       "VALUES (?, 'puckprep', NULL, 'shaker,wdt', '{}')");
            pi.addBindValue(cur);
            QVERIFY(pi.exec());

            auto addShot = [&](const QString& uuid, qint64 pkg) -> qint64 {
                QSqlQuery s(db);
                s.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, "
                          "equipment_id, grinder_setting) VALUES (?, 1000, 'P', 30, ?, '2.4')");
                s.addBindValue(uuid);
                s.addBindValue(pkg > 0 ? QVariant(pkg) : QVariant());
                return s.exec() ? s.lastInsertId().toLongLong() : -1;
            };
            curShot = addShot("cur-1", cur);
            olderShot = addShot("old-1", older);
            retiredShot = addShot("ret-1", retired);
            noEqShot = addShot("noeq-1", 0);
            QVERIFY(curShot > 0 && olderShot > 0 && retiredShot > 0 && noEqShot > 0);
        });

        withRawDb(path, "v23_join_load", [&](QSqlDatabase& db) {
            const ShotRecord cur = ShotHistoryStorage::loadShotRecordStatic(db, curShot);
            QCOMPARE(cur.grinderBrand, QString("Niche"));
            QCOMPARE(cur.grinderModel, QString("Zero"));
            QCOMPARE(cur.grinderBurrs, QString("63mm conical"));  // json_extract path
            QCOMPARE(cur.basketBrand, QString("Decent"));         // cols 44/45 JOIN
            QCOMPARE(cur.basketModel, QString("18g Ridgeless"));
            QCOMPARE(cur.puckPrep, QString("shaker,wdt"));        // col 46 JOIN
            QCOMPARE(cur.equipmentState, QString(""));            // in inventory -> current

            const ShotRecord older = ShotHistoryStorage::loadShotRecordStatic(db, olderShot);
            QCOMPARE(older.grinderModel, QString("DF83V"));
            QCOMPARE(older.basketBrand, QString(""));             // no basket item -> empty
            QCOMPARE(older.equipmentState, QString("older"));     // superseded

            const ShotRecord ret = ShotHistoryStorage::loadShotRecordStatic(db, retiredShot);
            QCOMPARE(ret.grinderModel, QString("Major"));
            QCOMPARE(ret.equipmentState, QString("retired"));     // gone, no successor

            const ShotRecord noeq = ShotHistoryStorage::loadShotRecordStatic(db, noEqShot);
            QCOMPARE(noeq.grinderBrand, QString(""));             // NULL JOIN -> empty
            QCOMPARE(noeq.basketBrand, QString(""));              // NULL JOIN -> empty basket
            QCOMPARE(noeq.puckPrep, QString(""));                 // NULL JOIN -> empty puck prep
            QCOMPARE(noeq.equipmentState, QString(""));           // no package

            // Grinder identity is NOT FTS-indexed anymore: a search for a grinder
            // brand finds nothing through shots_fts (it resolves via equipment_id).
            QSqlQuery fts(db);
            QVERIFY(fts.exec("SELECT rowid FROM shots_fts WHERE shots_fts MATCH 'Niche'"));
            QVERIFY2(!fts.next(), "grinder brand must not be findable via FTS after migration 23");
        });
    }

    // .shot file import (importShotRecord) must preserve the parsed grinder
    // identity by find-or-creating an equipment package and linking equipment_id
    // — the per-shot grinder columns are gone (migration 23), so without the link
    // imported shots would resolve to a blank grinder.
    void v23_importShotRecordLinksEquipment() {
        const QString path = freshDbPath();
        qint64 shotId = -1;
        {
            ShotHistoryStorage s;
            QVERIFY(s.initialize(path));
            ShotRecord rec;
            rec.summary.uuid = QStringLiteral("import-grinder-1");
            rec.summary.timestamp = 1000;
            rec.summary.profileName = QStringLiteral("P");
            rec.summary.duration = 30.0;
            rec.grinderBrand = QStringLiteral("Niche");
            rec.grinderModel = QStringLiteral("Zero");
            rec.grinderBurrs = QStringLiteral("63mm conical");
            rec.grinderSetting = QStringLiteral("12");
            shotId = s.importShotRecord(rec);
            QVERIFY(shotId > 0);
            s.close();
        }
        withRawDb(path, "v23_import_verify", [&](QSqlDatabase& db) {
            const ShotRecord r = ShotHistoryStorage::loadShotRecordStatic(db, shotId);
            QVERIFY2(r.equipmentId > 0, "imported shot must be linked to an equipment package");
            QCOMPARE(r.grinderBrand, QString("Niche"));
            QCOMPARE(r.grinderModel, QString("Zero"));
            QCOMPARE(r.grinderBurrs, QString("63mm conical"));   // resolved via the package's grinder item
            QCOMPARE(r.grinderSetting, QString("12"));           // per-shot dial-in stays on the row
        });
    }

    // Free-text shot-history search must still find a grinder name even though
    // grinder identity is no longer in shots_fts (migration 23) — it resolves the
    // term against equipment_items and matches via the equipment_id pointer
    // (add-equipment-packages 4b.6). Regression guard for "search 'niche' finds
    // nothing".
    void v23_grinderFreeTextSearchResolvesViaPointer() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));

        // One shot whose ONLY association with "niche" is its grinder package
        // (bean/profile/notes deliberately don't contain the term), plus a
        // control shot on a different grinder.
        withRawDb(path, "v23_search_seed", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO equipment_packages (name, in_inventory) VALUES ('Niche Zero', 1)"));
            const qint64 niche = q.lastInsertId().toLongLong();
            QVERIFY(q.exec("INSERT INTO equipment_packages (name, in_inventory) VALUES ('Other', 1)"));
            const qint64 other = q.lastInsertId().toLongLong();
            auto addGrinder = [&](qint64 pkg, const QString& brand, const QString& model) {
                QSqlQuery gi(db);
                gi.prepare("INSERT INTO equipment_items (package_id, kind, brand, model, attrs) "
                           "VALUES (?, 'grinder', ?, ?, '{\"burrs\":\"63mm\"}')");
                gi.addBindValue(pkg); gi.addBindValue(brand); gi.addBindValue(model);
                QVERIFY(gi.exec());
            };
            addGrinder(niche, "Niche", "Zero");
            addGrinder(other, "Mazzer", "Major");
            CoffeeBag bean;
            bean.roasterName = "SomeBean";
            const qint64 valuesId = ShotRowFixtures::beanValuesFor(db, 0, bean);
            QSqlQuery sh(db);
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, equipment_id, bean_values_id) "
                       "VALUES ('s-niche', 1000, 'P', 30, ?, ?)");
            sh.addBindValue(niche); sh.addBindValue(valuesId); QVERIFY(sh.exec());
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, equipment_id, bean_values_id) "
                       "VALUES ('s-other', 2000, 'P', 30, ?, ?)");
            sh.addBindValue(other); sh.addBindValue(valuesId); QVERIFY(sh.exec());
        });

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // "niche" matches only the Niche-package shot, via the pointer.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "niche"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);   // total == 1

        // A term in no grinder/bean/profile matches nothing.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "zzz-no-match"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        s.close();
    }

    // ---- Recipe identity on the shot list (history-recipe-identity) ----------
    //
    // Recipe name/type/archived are resolved LIVE by shots.recipe_id, never
    // snapshotted onto the shot, and a recipe's name is not in shots_fts (which
    // is external-content on `shots`, so it can only index shots columns). These
    // guard the resulting query: the display join, the free-text clause that
    // reaches the other table, the `recipe:` keyword's narrower scope, the exact
    // id filter, and the LIKE escaping.

    // The list row carries the recipe's identity, and a recipe-less shot carries
    // none of it — the two cases the row layout branches on.
    void recipeIdentityOnShotListRow() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        RecipeSeed seed;
        seedRecipeShots(path, seed);

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {}, 0, 50);
        QVERIFY(spy.wait(3000));

        QVariantMap byUuid;
        const QVariantList rows = spy.last().at(2).toList();
        for (const QVariant& v : rows) {
            const QVariantMap m = v.toMap();
            byUuid.insert(m.value("uuid").toString(), m);
        }
        QCOMPARE(rows.size(), 4);

        const QVariantMap monday = byUuid.value("s-monday").toMap();
        QCOMPARE(monday.value("recipeId").toLongLong(), seed.mondayId);
        QCOMPARE(monday.value("recipeName").toString(), QString("Dad Monday"));
        QCOMPARE(monday.value("recipeDrinkType").toString(), QString("latte"));
        QCOMPARE(monday.value("recipeArchived").toBool(), false);

        const QVariantMap archived = byUuid.value("s-archived").toMap();
        QCOMPARE(archived.value("recipeArchived").toBool(), true);

        // No recipe: the LEFT JOIN yields nulls, which must read as empty rather
        // than as some other shot's recipe.
        const QVariantMap none = byUuid.value("s-none").toMap();
        QCOMPARE(none.value("recipeId").toLongLong(), 0LL);
        QVERIFY(none.value("recipeName").toString().isEmpty());
        QVERIFY(none.value("recipeDrinkType").toString().isEmpty());
        QCOMPARE(none.value("recipeArchived").toBool(), false);

        s.close();
    }

    // A bare free-text term must reach the recipe name, which lives in another
    // table and cannot be in shots_fts. Without the OR'd subquery this returns 0
    // — the "typing my recipe's name finds nothing" gap.
    void recipeNameMatchesBareFreeText() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        RecipeSeed seed;
        seedRecipeShots(path, seed);
        Q_UNUSED(seed)

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // "monday" appears in no bean, profile or note — only in a recipe name.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "monday"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(2).toList().size(), 1);
        // The count query runs against a DIFFERENT `FROM` (no `recipes` join) with
        // the same disjunction string, so this checks the qualified names stay
        // valid without the join. (It is no longer the "two independently built
        // strings" risk an earlier version of this comment described — this change
        // hoisted both to one shared `freeTextMatch`.)
        QCOMPARE(spy.last().at(3).toInt(), 1);

        // Word order must not matter — FTS treats space-separated terms as AND in
        // any order, and this clause has to agree or the same query returns
        // different answers depending on how the user typed it.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "monday dad"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().size(), 1);

        // Both terms must be present: "dad" matches two recipes, "dad vacation"
        // must match neither.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "dad vacation"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        // Archived recipes still match: the shot happened.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "vacation"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        s.close();
    }

    // The `recipe:` keyword is narrower than bare text: recipe names only.
    void recipeKeywordScopesToRecipeName() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        RecipeSeed seed;
        seedRecipeShots(path, seed);
        Q_UNUSED(seed)

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // Single token: both "Dad Monday" and "Dad Tuesday".
        // Assert ROWS as well as the count on every case: the count query does not
        // join `recipes`, so a defect confined to the data query leaves the count
        // correct and the rows empty — the "shots: [] beside a non-zero total"
        // shape that made the MCP tool's failure invisible.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "dad"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);
        QCOMPARE(spy.last().at(2).toList().size(), 2);

        // Quoted form (the QML hands the inner text through): disambiguates.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "dad tuesday"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().size(), 1);

        // Keyword form is word-order independent too.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "tuesday dad"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        // Case-insensitive.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "DAD TUESDAY"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        // An explicitly empty QUOTED term must filter to NOTHING, never to
        // everything — the search box sends a whitespace sentinel for it. (A bare
        // `recipe:` with a space after it is deliberately NOT this case: the
        // keyword does not match at all and the following word searches normally,
        // because "recipe: dad" returning zero shots was worse than the widening
        // it was meant to prevent.)
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", QStringLiteral(" ")}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        // Scoped: every seeded shot has bean_brand 'Roaster', but no recipe is
        // named that, so the keyword must return nothing where bare text would
        // have returned everything.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "Roaster"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        s.close();
    }

    // The tap-through filters by ID, so it is unmoved by a rename and is not
    // confused by a second recipe with the same name.
    void recipeIdFilterIsExact() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        RecipeSeed seed;
        seedRecipeShots(path, seed);

        // A SECOND recipe named exactly "Dad Monday", with its own shot. A
        // name-based filter would conflate the two; an id-based one must not.
        withRawDb(path, "recipe_twin", [&](QSqlDatabase& db) {
            QSqlQuery r(db);
            QVERIFY(r.exec("INSERT INTO recipes (name, profile_title, drink_type, archived) "
                           "VALUES ('Dad Monday', 'P', 'espresso', 0)"));
            const qint64 twin = r.lastInsertId().toLongLong();
            QSqlQuery sh(db);
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, recipe_id) "
                       "VALUES ('s-twin', 5000, 'P', 30, ?)");
            sh.addBindValue(twin); QVERIFY(sh.exec());
        });

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeId", seed.mondayId}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().size(), 1);
        QCOMPARE(spy.last().at(2).toList().first().toMap().value("uuid").toString(),
                 QString("s-monday"));

        // The name both share matches two shots, proving the id filter above was
        // doing something a name filter could not.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "dad monday"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);

        s.close();
    }

    // ---- Bag identity on the shot list (history-bag-filter) -----------------
    //
    // Same two scopes as recipe above: an exact id (the Custom widget's "this
    // bag" action) and a `bag:` keyword substring. What is worth guarding here
    // and is NOT a repeat of the recipe cases: a bag filter must be strictly
    // narrower than the bean filter beside it (two bags of one coffee), the
    // keyword spans three columns rather than one, and an unset filter must not
    // be confusable with "match the NULL bag_id rows".

    // The exact filter isolates ONE bag, where the bean filter over the same
    // rows returns all of them. If these two ever return the same set, the bag
    // filter has silently become a bean filter.
    void bagIdFilterIsNarrowerThanBean() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        BagSeed seed;
        seedBagShots(path, seed);

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // Assert rows as well as the count throughout: the count query does not
        // carry the display join, so a defect confined to the data query leaves
        // a correct total beside empty rows.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagId", seed.julyId}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);
        QCOMPARE(spy.last().at(2).toList().size(), 2);

        const auto july = spy.last().at(2).toList();
        s.requestShotsFilteredForRequest(QStringLiteral("review"),
                                         {{"bagId", seed.julyId}, {"idsOnly", true}}, 0, 5000);
        QVERIFY(spy.wait(3000));
        const QVariantList expectedIds{july.first().toMap().value("id"), july.last().toMap().value("id")};
        QCOMPARE(spy.last().at(2).toList(), expectedIds);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagId", seed.augustId}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().first().toMap().value("uuid").toString(),
                 QString("b-august-1"));

        // Same coffee, no bag scope: both bags. This is the widening the bean
        // action deliberately keeps.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"beanBrand", " roaster"}, {"beanType", "ETHIOPIA GUJI"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 3);

        s.close();
    }

    // An unset bagId must be a no-op, and must never be spelled the same way as
    // "the rows with no bag". The guard is bagIdIsSet(); with a hand-rolled `>= 0` a 0
    // would emit `bag_id = 0`, matching nothing while looking like a filter.
    void bagIdUnsetIsNotAFilter() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        BagSeed seed;
        seedBagShots(path, seed);
        Q_UNUSED(seed)

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // -1 is parseFilterMap's default for an absent key; 0 is what a
        // present-but-malformed value parses to. Both mean unset — every shot,
        // including the NULL-bag one. (QML sends neither: the widget helper
        // returns no filter at all when there is no active bag.)
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagId", -1}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 4);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagId", 0}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 4);

        s.close();
    }

    // A pre-bag shot (NULL bag_id) belongs to no bag, so no bag filter may
    // return it.
    //
    // The EXACT form gets this free from SQL's three-valued logic — `bag_id = ?`
    // never matches NULL whatever the id — so there is nothing here for a bag
    // test to earn. (An earlier version of this test claimed a rewrite to
    // `IFNULL(bag_id,0)` would break it silently; checked against sqlite3, that
    // rewrite returns identical rows. The claim was wrong and the assertion it
    // justified could not fail.) What IS worth pinning is the KEYWORD form: it
    // resolves through a subquery over coffee_bags, where a NULL bag_id landing
    // in an `IN (...)` is a real shape to get wrong.
    void bagKeywordExcludesPreBagShots() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        BagSeed seed;
        seedBagShots(path, seed);
        Q_UNUSED(seed)

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // "roaster" is in both bags' values; the bean-less shot has none.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "roaster"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 3);
        const QVariantList rows = spy.last().at(2).toList();
        QCOMPARE(rows.size(), 3);
        for (const QVariant& v : rows)
            QVERIFY(v.toMap().value("uuid").toString() != QLatin1String("b-prebag"));

        s.close();
    }

    // The `bag:` keyword spans coffee name, roaster AND roast date as ONE
    // identity string, so terms from different fields combine. Per-column ORs
    // would pass every single-term case here and fail the mixed one.
    void bagKeywordSpansIdentityFields() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        BagSeed seed;
        seedBagShots(path, seed);
        Q_UNUSED(seed)

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // Coffee name alone: both bags.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "guji"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 3);
        QCOMPARE(spy.last().at(2).toList().size(), 3);

        // Roast date alone narrows to one bag.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "2026-08"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        // Terms drawn from DIFFERENT columns, ANDed: neither column contains
        // both words, so this is the case a per-column OR gets wrong.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "guji 2026-07"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);
        QCOMPARE(spy.last().at(2).toList().size(), 2);

        // Word order must not matter, matching `recipe:` and FTS.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "2026-07 guji"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);

        // Case-insensitive.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "GUJI"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 3);

        // An explicitly empty quoted term (`bag:""`) is the whitespace sentinel
        // the search box sends: filter to NOTHING, never to everything.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", QStringLiteral(" ")}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        // Scoped to bags: "ristretto" is in every seeded shot's profile_name and
        // in no bag field, so the keyword must return nothing where the same
        // word as free text returns everything. Both halves asserted — the
        // zero alone would also be produced by a keyword that matches nothing
        // at all, which is the shape a broken clause takes.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "ristretto"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 0);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "ristretto"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 4);

        // Free text mixes a bean word with a shots_fts word: the bean is no
        // longer in shots_fts, so each word may match either side.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "ristretto guji"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 3);
        QCOMPARE(spy.last().at(2).toList().size(), 3);

        // Bean words fold case and accents as shots_fts does: "cafe" finds
        // "Café", "RÖSTEREI" finds "Rösterei".
        withRawDb(path, "bag_accent_seed", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = QString::fromUtf8("Rösterei");
            bag.coffeeName = QString::fromUtf8("Café Kiambu");
            const qint64 bagId = CoffeeBagStorage::insertBagStatic(db, bag);
            QSqlQuery sh(db);
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, bean_values_id) "
                       "VALUES ('b-accent', 5000, 'P', 30, ?)");
            sh.addBindValue(CoffeeBagStorage::currentValuesIdStatic(db, bagId));
            QVERIFY(sh.exec());
        });
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "cafe"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", QString::fromUtf8("RÖSTEREI kiambu")}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        s.close();
    }

    // LIKE metacharacters in a BAG's identity are matched literally.
    //
    // The decoy has to SHARE the literal prefix, or the test cannot fail: with
    // "Plain Kenya" as the second bag — the first version of this — the term
    // "100%" unescaped becomes '%100%%', which still needs the substring "100"
    // and so still matches only the first bag. Deleting escapeLikeWildcards left
    // it green. "100 Kenya" is the decoy that distinguishes them, the same shape
    // recipeNameLikeMetacharactersAreLiteral uses ("50% off" vs "50 off").
    //
    // The escaping itself is shared with the recipe keyword (both go through
    // likeContainsLiteral), so this is insurance rather than new coverage. It
    // earns a slot in an existing file — milliseconds of build — because the bag
    // clause matches a CONCATENATED expression over a different table, and the
    // one thing this pins is that the term, not the expression, is what gets
    // escaped.
    void bagTermLikeMetacharactersAreLiteral() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));
        withRawDb(path, "bag_meta_seed", [&](QSqlDatabase& db) {
            CoffeeBag bag;
            bag.roasterName = "R";
            bag.coffeeName = "100% Kenya";
            bag.roastDate = "2026-07-04";
            const qint64 pct = CoffeeBagStorage::insertBagStatic(db, bag);
            bag.coffeeName = "100 Kenya";
            bag.roastDate = "2026-07-05";
            const qint64 plain = CoffeeBagStorage::insertBagStatic(db, bag);
            QSqlQuery sh(db);
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, bean_values_id) "
                       "VALUES ('b-pct', 1000, 'P', 30, ?)");
            sh.addBindValue(CoffeeBagStorage::currentValuesIdStatic(db, pct)); QVERIFY(sh.exec());
            sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, bean_values_id) "
                       "VALUES ('b-plain', 2000, 'P', 30, ?)");
            sh.addBindValue(CoffeeBagStorage::currentValuesIdStatic(db, plain)); QVERIFY(sh.exec());
        });

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        // '%' is a literal here. Unescaped it is a wildcard, so "100%" would
        // match "100 Kenya" too and the count would read 2.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "100%"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().first().toMap().value("uuid").toString(),
                 QString("b-pct"));

        // Positive control: without the metacharacter both bags match, so the 1
        // above is the escaping working and not the term simply missing.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"bagTerm", "100"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 2);

        s.close();
    }

    // LIKE metacharacters in a recipe name are matched literally. A missed escape
    // does not crash — it silently turns a user's '%' into a wildcard, so this is
    // the only thing that would catch it.
    void recipeNameLikeMetacharactersAreLiteral() {
        const QString path = freshDbPath();
        ShotHistoryStorage s;
        QVERIFY(s.initialize(path));

        withRawDb(path, "recipe_meta", [&](QSqlDatabase& db) {
            auto add = [&](const QString& name, const QString& uuid, qint64 ts) {
                QSqlQuery ri(db);
                ri.prepare("INSERT INTO recipes (name, profile_title, drink_type, archived) VALUES (?, 'P', 'espresso', 0)");
                ri.addBindValue(name);
                QVERIFY(ri.exec());
                const qint64 id = ri.lastInsertId().toLongLong();
                QSqlQuery sh(db);
                sh.prepare("INSERT INTO shots (uuid, timestamp, profile_name, duration_seconds, recipe_id) "
                           "VALUES (?, ?, 'P', 30, ?)");
                sh.addBindValue(uuid); sh.addBindValue(ts); sh.addBindValue(id);
                QVERIFY(sh.exec());
            };
            add("50% off",    "s-pct",   1000);
            add("50 off",     "s-plain", 2000);   // '%' as a wildcard would also match this
            add("a_b",        "s-under", 3000);
            add("axb",        "s-any",   4000);   // '_' as a wildcard would also match this
            add("Bob's Brew", "s-quote", 5000);   // an unescaped quote would break the SQL
        });

        QSignalSpy spy(&s, &ShotHistoryStorage::shotsFilteredRequestReady);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "50% off"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);
        QCOMPARE(spy.last().at(2).toList().size(), 1);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "a_b"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"recipeName", "Bob's"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        // Same escaping, but through the free-text path, which builds an inline
        // SQL literal instead of a bind — a different function with the same
        // failure mode.
        s.requestShotsFilteredForRequest(QStringLiteral("test"), {{"searchText", "Bob's"}}, 0, 50);
        QVERIFY(spy.wait(3000));
        QCOMPARE(spy.last().at(3).toInt(), 1);

        s.close();
        // The last request's thread is freed by the event loop, and no later test pumps it.
        QTRY_VERIFY(s.isDbWorkIdle());
    }

    // Migration 40: the grind picker's reads must be served by a COVERING index,
    // not merely by an index that exists. An index SQLite declines to use, or
    // uses non-covering, buys nothing — and that is the silent failure a future
    // edit introduces: add a column to the SELECT, reorder the WHERE, change
    // grinderModelMatchSql, and the plan falls back to `SCAN shots` with every
    // test still green. That scan cost 435 ms and 483 ms on a 5,788-shot field
    // database, so the PLAN is what is under test.
    //
    // The WHERE half comes from grinderModelMatchSql() so a change to the
    // matching rule reaches this test. The SELECT half is spelled out — it is
    // what makes the index covering, and tracking production there would defeat
    // the assertion.
    void migration40IndexesCoverTheGrindStepQueries() {
        QString path = freshDbPath();
        ShotHistoryStorage storage;
        initAndClose(path, storage);

        withRawDb(path, "m40_plan", [](QSqlDatabase& db) {
            QVERIFY(hasIndex(db, "idx_shots_equip_grind"));
            QVERIFY(hasIndex(db, "idx_shots_equip_rpm"));

            // Rows so the planner is choosing against real content rather than
            // an empty table. Deliberately NO ANALYZE: nothing in src/history
            // ever runs it, so a shipped database has no sqlite_stat1 and SQLite
            // plans these from default row-count estimates. Creating stats here
            // would assert a configuration no install is in — and if a future
            // change made the indexed plan win only WITH stats, this would stay
            // green while every real database fell back to a full scan.
            ShotRow r;
            r.grinderBrand = QStringLiteral("DF");
            r.grinderModel = QStringLiteral("DF83V");
            for (int i = 0; i < 12; ++i) {
                r.uuid = QStringLiteral("m40-%1").arg(i);
                r.timestamp = 1700000000 + i;
                r.profileName = QStringLiteral("p");
                r.grinderSetting = QString::number(1.0 + i * 0.5);
                r.rpm = 600 + i * 100;
                QVERIFY(ShotRowFixtures::insertShot(db, r) > 0);
            }
            const QString match = ShotHistoryStorage::grinderModelMatchSql(QStringLiteral(":model"));
            const struct { const char* label; QString sql; QString index; } cases[] = {
                { "grind_setting",
                  QStringLiteral("SELECT DISTINCT grinder_setting FROM shots "
                                 "WHERE grinder_setting IS NOT NULL AND grinder_setting != '' "
                                 "AND ") + match,
                  QStringLiteral("idx_shots_equip_grind") },
                { "rpm",
                  QStringLiteral("SELECT DISTINCT rpm FROM shots "
                                 "WHERE rpm IS NOT NULL AND rpm > 0 AND ") + match,
                  QStringLiteral("idx_shots_equip_rpm") },
            };

            for (const auto& c : cases) {
                QSqlQuery q(db);
                QVERIFY2(q.prepare(QStringLiteral("EXPLAIN QUERY PLAN ") + c.sql),
                         qPrintable(QStringLiteral("%1: prepare failed: %2")
                                        .arg(QLatin1String(c.label), q.lastError().text())));
                q.bindValue(QStringLiteral(":model"), QStringLiteral("DF83V"));
                QVERIFY2(q.exec(), qPrintable(q.lastError().text()));

                QString plan;
                while (q.next())
                    plan += q.value(q.record().count() - 1).toString() + QLatin1Char(';');

                QVERIFY2(plan.contains(QStringLiteral("COVERING INDEX ") + c.index),
                         qPrintable(QStringLiteral("%1: expected a covering scan of %2, got: %3")
                                        .arg(QLatin1String(c.label), c.index, plan)));
                QVERIFY2(!plan.contains(QStringLiteral("SCAN shots")),
                         qPrintable(QStringLiteral("%1: fell back to a full table scan: %2")
                                        .arg(QLatin1String(c.label), plan)));
            }
        });
    }

};

QTEST_MAIN(tst_DbMigration)
#include "tst_dbmigration.moc"
