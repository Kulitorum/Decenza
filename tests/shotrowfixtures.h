#pragma once

// Shared DB fixtures: stand up a real SQLite shot row from a designated
// initialiser, and run work against a scoped raw connection.
//
// Extracted from tst_dialing_blocks.cpp when a second test file needed the same
// seeding. `withRawDb` had by then been hand-copied into four more test files
// (tst_dbmigration, tst_equipment, tst_recipestorage, tst_coffeebags) and had
// already drifted two ways: all four used a bare `db.open()` with no assertion,
// so a failed open ran the work body against a closed handle and every query
// silently did nothing (only tst_dialing_blocks, the source here, checked it);
// and only tst_dbmigration and tst_coffeebags set `PRAGMA foreign_keys = ON`, so
// tst_equipment and tst_recipestorage were not enforcing the constraints the
// production `withTempDb()` enforces. The version here is the union — it asserts
// the open AND sets the pragma — and the copies are gone. See CLAUDE.md's rule
// about centralising anything produced at more than one site.
//
// Include from a QTest translation unit: withRawDb uses QVERIFY2, and
// insertShot's failure path emits a qWarning that QTest::failOnWarning() will
// surface.

#include <QtTest>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include "history/shothistorystorage.h"
#include "history/shotprojection.h"
#include "history/equipmentstorage.h"
#include "history/coffeebagstorage.h"
#include "network/beanbase_blob.h"
#include "profile/beveragetype.h"
#include "history/upgradefloor.h"

namespace ShotRowFixtures {

// One shot's input fields. Keep this near-identical to ShotSaveData so
// the parameter list is grep-able from the production save path.
// Every member carries an explicit default initializer, including the QStrings.
// A bare `QString x;` has no default member initializer, so GCC's
// -Wmissing-field-initializers (part of -Wextra) fires on every designated
// initialisation below that omits it — and omitting most fields is the entire
// point of these fixtures. clang does not warn here, so this only showed up on
// the Linux build.
struct ShotRow {
    QString uuid{};
    qint64 timestamp = 0;
    QString profileName{};
    QString profileKbId{};
    QString beverageType = QStringLiteral("espresso");
    double duration = 30.0;
    double finalWeight = 36.0;
    double doseWeight = 18.0;
    QString beanBrand{};
    QString beanType{};
    QString roastLevel{};
    QString grinderBrand{};
    QString grinderModel{};
    QString grinderBurrs{};
    // Present = the package is keyed on grinder AND basket, so two rows sharing
    // a grinder but differing here land in two packages.
    QString basketBrand{};
    QString basketModel{};
    QString grinderSetting{};
    // Grinder RPM → shots.rpm. 0 by default, which is also what "not
    // recorded" looks like, so existing fixtures are unaffected and the
    // adherence comparison skips the field exactly as it does in the wild.
    qint64 rpm = 0;
    int enjoyment = 0;
    QString espressoNotes{};
    // Issue #1158: profile snapshot + SAW target. Empty/0 by
    // default so existing fixtures are unaffected (pourControl /
    // targetWeightG simply stay absent, exactly as before this PR).
    QString profileJson{};
    double targetWeight = 0.0;  // → shots.yield_override
    // #1164 finding #3: per-shot temperature override → shots
    // .temperature_override. 0 by default so existing fixtures are
    // unaffected (the field stays absent / hoist-neutral, as before).
    double temperatureOverride = 0.0;
    // #1161: why the shot ended → shots.stopped_by. "" by default so
    // existing fixtures are unaffected (sparse-omitted from the blocks).
    QString stoppedBy{};
    // Bean storage lifecycle (bean-freshness-followup), recorded in the shot's
    // bean values row with the names above. "" by default.
    QString frozenDate{};
    QString defrostDate{};
    QString storageHint{};
    QString openedDate{};
};

// Run work with a scoped raw SQLite connection on `path`. The connection is
// removed deterministically when `work` returns so Qt does not warn about open
// connections.
template<typename Work>
void withRawDb(const QString& path, const QString& connName, Work&& work)
{
    // The open check does NOT use QVERIFY2 directly: that expands to `return`,
    // which would skip removeDatabase() below and leave the name registered. The
    // next addDatabase() with the same name then warns "duplicate connection
    // name", and QTest::failOnWarning() turns that into a second, misleading
    // failure in an unrelated test. Capture the result, always remove, then assert.
    QString openError;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(path);
        if (!db.open())
            openError = db.lastError().text();
        else {
            QSqlQuery (db).exec(QStringLiteral("PRAGMA foreign_keys = ON"));
            work(db);
        }
    }
    QSqlDatabase::removeDatabase(connName);
    QVERIFY2(openError.isEmpty(), qPrintable(openError));
}

// The coffee bag tables as the app has them: the schema-41 baseline plus the
// bag half of migration 56. The one way a test builds bag tables directly.
inline bool createBagTables(QSqlDatabase& db)
{
    QString error;
    if (CoffeeBagStorage::ensureTableStatic(db) && CoffeeBagStorage::migrateBagValuesStatic(db, &error))
        return true;
    qWarning() << "createBagTables:" << error;
    return false;
}

// The bean_values row a fixture shot links, as the app's save and import link
// it: the bag's current row, or the typed bean placed by "Finding a bag for a
// bean". 0 when there is no bean.
inline qint64 beanValuesFor(QSqlDatabase& db, qint64 bagId, CoffeeBag bean,
                            const QString& beverageType = QStringLiteral("espresso"),
                            const QString& beanNotes = {})
{
    if (bagId > 0)
        return CoffeeBagStorage::currentValuesIdStatic(db, bagId);
    bean.kind = BeverageType::bagKind(beverageType);
    const qint64 id = CoffeeBagStorage::placeBeanStatic(db, bean, beanNotes);
    if (id < 0)
        qWarning() << "beanValuesFor: placing the bean failed";
    return id;
}

// Re-point one shot at the bean it recorded with `edit` applied, through the
// production correction (ShotHistoryStorage::updateShotMetadataStatic).
// Replaces a raw `UPDATE shots SET bean_brand = ...` from before bean values.
template<typename Edit>
inline bool editShotBean(QSqlDatabase& db, qint64 shotId, Edit&& edit)
{
    const ShotRecord record = ShotHistoryStorage::loadShotRecordStatic(db, shotId);
    const auto fields = [](const CoffeeBag& b) {
        return QVariantMap{{"beanBrand", b.roasterName}, {"beanType", b.coffeeName},
                           {"roastDate", b.roastDate}, {"roastLevel", b.roastLevel},
                           {"beanBaseJson", b.beanBaseData}, {"beanBaseId", b.beanBaseId},
                           {"frozenDate", b.frozenDate}, {"defrostDate", b.defrostDate},
                           {"storageHint", b.storageHint}, {"openedDate", b.openedDate}};
    };
    CoffeeBag bean;
    bean.roasterName = record.summary.beanBrand;
    bean.coffeeName = record.summary.beanType;
    bean.roastDate = record.roastDate;
    bean.roastLevel = record.roastLevel;
    bean.beanBaseData = record.beanBaseJson;
    bean.beanBaseId = BeanBaseBlob::canonicalId(record.beanBaseJson);
    bean.frozenDate = record.frozenDate;
    bean.defrostDate = record.defrostDate;
    bean.storageHint = record.storageHint;
    bean.openedDate = record.openedDate;
    const QVariantMap before = fields(bean);
    edit(bean);
    QVariantMap corrections;
    const QVariantMap after = fields(bean);
    for (auto it = after.cbegin(); it != after.cend(); ++it)
        if (it.value() != before.value(it.key()))
            corrections.insert(it.key(), it.value());
    if (corrections.isEmpty())
        return true;
    QString refusal;
    if (!ShotHistoryStorage::updateShotMetadataStatic(db, shotId, corrections, &refusal)) {
        qWarning() << "editShotBean failed:" << refusal;
        return false;
    }
    return true;
}

// Find-or-create the package for a fixture row's full equipment identity.
// findPackageByGrinderIdentityStatic already matches grinder AND basket AND puck
// prep; the previous fixture simply never passed the basket arguments, so every
// row landed in a grinder-only package.
inline qint64 findOrCreatePackage(QSqlDatabase& db, const ShotRow& r)
{
    const bool hasGrinder = !(r.grinderBrand.isEmpty() && r.grinderModel.isEmpty()
                              && r.grinderBurrs.isEmpty());
    const bool hasBasket = !(r.basketBrand.isEmpty() && r.basketModel.isEmpty());
    if (!hasGrinder && !hasBasket)
        return 0;  // no identity at all -> equipment_id stays NULL

    const qint64 found = EquipmentStorage::findPackageByGrinderIdentityStatic(
        db, r.grinderBrand, r.grinderModel, r.grinderBurrs, /*excludeId=*/0,
        r.basketBrand, r.basketModel);
    if (found > 0)
        return found;

    EquipmentPackage pkg;
    const qint64 id = EquipmentStorage::createPackageWithGrinderStatic(
        db, pkg, r.grinderBrand, r.grinderModel, r.grinderBurrs,
        r.basketBrand, r.basketModel);
    if (id <= 0)
        qWarning() << "findOrCreatePackage: package create failed";
    return id;
}

inline qint64 insertShot(QSqlDatabase& db, const ShotRow& r)
{
    // Grinder identity is no longer a per-shot column (migration 23) — it
    // resolves through equipment_id to a package's grinder item. Mirror the
    // production save path: find-or-create a package for this row's grinder
    // identity and link the shot to it. The per-shot grind setting stays on the
    // row. An empty identity leaves equipment_id NULL.
    const qint64 equipmentId = findOrCreatePackage(db, r);

    // shots.uuid is NOT NULL and a default QString binds as NULL, so every
    // ShotRow literal had to set it by hand. An empty uuid could never insert,
    // so filling it cannot change a passing test. Counter, not QUuid: fixtures
    // should be deterministic.
    QString uuid = r.uuid;
    if (uuid.isEmpty()) {
        static int autoUuid = 0;
        uuid = QStringLiteral("fixture-auto-%1").arg(++autoUuid);
    }

    CoffeeBag bean;
    bean.roasterName = r.beanBrand;
    bean.coffeeName = r.beanType;
    bean.roastLevel = r.roastLevel;
    bean.frozenDate = r.frozenDate;
    bean.defrostDate = r.defrostDate;
    bean.storageHint = r.storageHint;
    bean.openedDate = r.openedDate;
    const qint64 beanValuesId = beanValuesFor(db, 0, bean, r.beverageType);

    QSqlQuery q(db);
    q.prepare(QStringLiteral(R"(
        INSERT INTO shots (
            uuid, timestamp, profile_name, beverage_type,
            duration_seconds, final_weight, dose_weight,
            bean_values_id,
            grinder_setting, rpm, equipment_id,
            enjoyment, espresso_notes, profile_kb_id,
            profile_json, yield_override, temperature_override, stopped_by
        ) VALUES (
            :uuid, :timestamp, :profile_name, :beverage_type,
            :duration, :final_weight, :dose_weight,
            :bean_values_id,
            :grinder_setting, :rpm, :equipment_id,
            :enjoyment, :espresso_notes, :profile_kb_id,
            :profile_json, :yield_override, :temperature_override, :stopped_by
        )
    )"));
    q.bindValue(":uuid", uuid);
    q.bindValue(":timestamp", r.timestamp);
    q.bindValue(":profile_name", r.profileName);
    q.bindValue(":beverage_type", r.beverageType);
    q.bindValue(":duration", r.duration);
    q.bindValue(":final_weight", r.finalWeight);
    q.bindValue(":dose_weight", r.doseWeight);
    q.bindValue(":bean_values_id", beanValuesId > 0 ? QVariant(beanValuesId) : QVariant());
    q.bindValue(":grinder_setting", r.grinderSetting);
    // NULL when unset, matching a shot with no recorded RPM — a 0 here
    // would still read as "not recorded" downstream, but NULL is what the
    // app actually writes.
    q.bindValue(":rpm", r.rpm > 0 ? QVariant(r.rpm) : QVariant());
    q.bindValue(":equipment_id", equipmentId > 0 ? QVariant(equipmentId) : QVariant());
    q.bindValue(":enjoyment", r.enjoyment);
    q.bindValue(":espresso_notes", r.espressoNotes);
    q.bindValue(":profile_kb_id", r.profileKbId.isEmpty() ? QVariant() : r.profileKbId);
    q.bindValue(":profile_json", r.profileJson);
    q.bindValue(":yield_override", r.targetWeight);
    q.bindValue(":temperature_override", r.temperatureOverride);
    q.bindValue(":stopped_by", r.stoppedBy);
    if (!q.exec ()) {
        qWarning() << "insertShot failed:" << q.lastError().text();
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

// The AdviceScope for a DB whose shots all sit in one equipment package.
// Warns when there is more than one: picking either by convention is how a
// scoped read ends up tested against a pool it never uses.
inline AdviceScope soleScope(QSqlDatabase& db)
{
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT DISTINCT COALESCE(equipment_id, 0) FROM shots ORDER BY 1"))) {
        qWarning() << "soleScope: query failed:" << q.lastError().text();
        return AdviceScope(0);
    }
    QList<qint64> buckets;
    while (q.next())
        buckets.append(q.value(0).toLongLong());
    if (buckets.isEmpty())
        return AdviceScope(0);   // no shots yet: nothing to be ambiguous about
    if (buckets.size() != 1) {
        qWarning() << "soleScope: expected exactly one equipment bucket, found"
                   << buckets.size() << buckets
                   << "-- name the intended one with AdviceScope(id) instead";
        return AdviceScope(buckets.first());
    }
    return AdviceScope(buckets.first());
}

inline ShotProjection projectionForShot(QSqlDatabase& db, qint64 shotId)
{
    return ShotHistoryStorage::convertShotRecord(
        ShotHistoryStorage::loadShotRecordStatic(db, shotId));
}

// Schema introspection. Previously hand-copied byte-for-byte into tst_dbmigration
// and tst_coffeebags; hasIndex existed once and belongs with its siblings.
// NOTE: several tests assert the NEGATIVE (QVERIFY(!hasColumn(...)) after a
// column is dropped). A bare `return false` on failure would make those pass
// against a typo'd table name or a broken connection, so the failure path warns —
// QTest::failOnWarning() then turns it into a hard failure instead of a silent
// pass. SQLite answers PRAGMA table_info(<missing table>) with an empty result
// set rather than an error, so the table is checked explicitly.
inline bool hasTable(QSqlDatabase& db, const QString& table);

inline bool hasColumn(QSqlDatabase& db, const QString& table, const QString& column)
{
    if (!hasTable(db, table)) {
        qWarning() << "hasColumn: no such table" << table;
        return false;
    }
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) {
        qWarning() << "hasColumn: PRAGMA table_info failed for" << table
                   << "-" << q.lastError().text();
        return false;
    }
    while (q.next()) {
        if (q.value(1).toString() == column)
            return true;
    }
    return false;
}

inline bool hasTable(QSqlDatabase& db, const QString& table)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT name FROM sqlite_master WHERE type='table' AND name=?"));
    q.addBindValue(table);
    return q.exec() && q.next();
}

inline bool hasIndex(QSqlDatabase& db, const QString& indexName)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT name FROM sqlite_master WHERE type='index' AND name=?"));
    q.addBindValue(indexName);
    return q.exec() && q.next();
}

// Migration 56 moved the bean onto bean_values rows. A test that rewinds a
// current DB below 56 puts the bag and shot bean columns back, filled from the
// rows, so the replayed chain sees the shape it ran on.
inline bool restoreLegacyBeanShape(QSqlDatabase& db)
{
    static const char* const valueColumns[] = {
        "roaster_name", "coffee_name", "roast_date", "roast_level", "beanbase_id", "beanbase_json",
        "frozen_date", "defrost_date", "storage_hint", "opened_date"};
    static const char* const shotColumns[] = {
        "bean_brand", "bean_type", "roast_date", "roast_level", "beanbase_id", "beanbase_json",
        "frozen_date", "defrost_date", "storage_hint", "opened_date", "bean_notes", "bag_id"};
    QStringList statements;
    for (const char* column : valueColumns)
        statements << QStringLiteral("ALTER TABLE coffee_bags ADD COLUMN %1 TEXT").arg(QLatin1String(column));
    for (const char* column : valueColumns)
        statements << QStringLiteral("UPDATE coffee_bags SET %1 = (SELECT v.%1 FROM bean_values v "
                                     "WHERE v.id = coffee_bags.current_values_id)").arg(QLatin1String(column));
    for (const char* column : shotColumns)
        statements << QStringLiteral("ALTER TABLE shots ADD COLUMN %1 %2")
                          .arg(QLatin1String(column), QLatin1String(column) == QLatin1String("bag_id")
                                                          ? QStringLiteral("INTEGER") : QStringLiteral("TEXT"));
    for (int i = 0; i < 12; ++i) {
        const QString source = i < 10 ? QLatin1String(valueColumns[i])
                                      : QLatin1String(i == 10 ? "bean_notes" : "bag_id");
        statements << QStringLiteral("UPDATE shots SET %1 = (SELECT v.%2 FROM bean_values v "
                                     "WHERE v.id = shots.bean_values_id)").arg(QLatin1String(shotColumns[i]), source);
    }
    statements << QStringLiteral("DROP VIEW IF EXISTS bags_current")
               << QStringLiteral("DROP INDEX IF EXISTS idx_shots_bean_values")
               << QStringLiteral("DROP TABLE IF EXISTS bean_values_fts")
               << QStringLiteral("DROP TABLE bean_values")
               << QStringLiteral("ALTER TABLE shots DROP COLUMN bean_values_id")
               << QStringLiteral("ALTER TABLE coffee_bags DROP COLUMN current_values_id")
               << QStringLiteral("ALTER TABLE coffee_bags DROP COLUMN beanbase_markers");
    QSqlQuery q(db);
    for (const QString& sql : statements) {
        if (!q.exec(sql)) {
            qWarning() << "restoreLegacyBeanShape:" << sql << "-" << q.lastError().text();
            return false;
        }
    }
    return true;
}

// Migration 52 dropped coffee_bags' dial columns. A test that rewinds a current
// DB below 52 puts them back so the replayed chain sees the shape it ran on
// (migrations 30 and 52 read coffee_bags.grinder_setting). Below 52 is below
// 56 too, so the bean shape comes back first.
inline bool restoreLegacyBagColumns(QSqlDatabase& db)
{
    if (hasColumn(db, QStringLiteral("shots"), QStringLiteral("bean_values_id")) && !restoreLegacyBeanShape(db))
        return false;
    QSqlQuery q(db);
    for (const char* column : {"grinder_setting TEXT", "equipment_id INTEGER", "rpm INTEGER"}) {
        if (!q.exec(QStringLiteral("ALTER TABLE coffee_bags ADD COLUMN %1").arg(QLatin1String(column)))) {
            qWarning() << "restoreLegacyBagColumns:" << column << "-" << q.lastError().text();
            return false;
        }
    }
    return true;
}

// Write the schema-41 fixture to `path` rewound one version below the upgrade
// floor. Returns the file's bytes, empty on any failure.
inline QByteArray writeBelowFloorDatabase(const QString& path)
{
    if (!QFile::copy(QStringLiteral(DECENZA_SOURCE_DIR "/tests/data/db/schema41.db"), path)
        || !QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner))
        return {};
    bool rewound = false;
    withRawDb(path, QStringLiteral("below_floor_rewind"), [&rewound](QSqlDatabase& db) {
        rewound = QSqlQuery(db).exec(QStringLiteral("UPDATE schema_version SET version = %1")
                                         .arg(UpgradeFloor::kSchemaVersion - 1));
    });
    QFile file(path);
    if (!rewound || !file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// Initialize, close, and let background DB work drain.
//
// Drains on the real condition (isDbWorkIdle) rather than a fixed sleep. The
// three hand-copied versions this replaces each spun `20 x msleep(25)` — half a
// second per call, and a timer standing in for a condition, which CLAUDE.md
// forbids precisely because it breaks on a slow device.
inline void initAndCloseStorage(const QString& path, ShotHistoryStorage& storage)
{
    // close() resets its m_db handle before removeDatabase, so there is no
    // "connection still in use" warning to ignore here.
    QVERIFY(storage.initialize(path));
    storage.close();
    QTRY_VERIFY(storage.isDbWorkIdle());
}

}  // namespace ShotRowFixtures
