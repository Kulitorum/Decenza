#include "equipmentstorage.h"
#include "equipmentlogging.h"
#include "core/dbutils.h"
#include "core/grinderaliases.h"
#include "core/basketaliases.h"
#include "core/puckprep.h"
#include "editableprecondition.h"
#include "referenceddelete.h"
#include "storagecolumns.h"

#include <QSet>
#include <QSqlQuery>
#include <QPointer>
#include <QSqlError>
#include <QSqlDatabase>
#include <QSqlRecord>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QRegularExpression>
#include <QThread>
#include <QDebug>

#include <algorithm>
#include <tuple>

#include <utility>

namespace {

// The calib_* anchor columns are kept out on purpose: see CalibrationAnchors.
using PkgCol = StorageColumns::Column<EquipmentPackage>;
#define COL(kind, sqlName, member) StorageColumns::kind<&EquipmentPackage::member>(sqlName, #member)

constexpr PkgCol kCols[] = {
    COL(readOnly, "id",                 id),
    COL(str,      "name",               name),
    COL(boolean,  "in_inventory",       inInventory),
    COL(str,      "last_grind_setting", lastGrindSetting),
    COL(positive, "last_rpm",           lastRpm),
    COL(positive, "last_used",          lastUsedEpoch),
    // Non-writable: set only by the copy-on-write path's raw UPDATE (paired with
    // in_inventory=0), never via INSERT or the generic field-update map, so the
    // superseded_by / in_inventory coupling can't be half-set.
    COL(readOnly, "superseded_by",      supersededBy),
};

#undef COL

const QString& packageColumnList() {
    static const QString cols = StorageColumns::sqlList(kCols);
    return cols;
}

const QHash<QString, const PkgCol*>& packageColumnForKey() {
    static const auto map = StorageColumns::writableByKey(kCols);
    return map;
}

EquipmentPackage packageFromQueryRow(const QSqlQuery& query) {
    EquipmentPackage pkg;
    StorageColumns::readRow(pkg, query, kCols);
    return pkg;
}

EquipmentItem grinderItemFromQueryRow(const QSqlQuery& query) {
    EquipmentItem item;
    item.id = query.value(0).toLongLong();
    item.packageId = query.value(1).toLongLong();
    item.kind = query.value(2).toString();
    item.brand = query.value(3).toString();
    item.model = query.value(4).toString();
    item.setAttrsFromJson(query.value(5).toString());
    // Older rows carry a stored "rpmCapable" in attrs; it is ignored on purpose.
    if (item.kind == QStringLiteral("grinder"))
        item.rpmCapable = EquipmentStorage::deriveRpmCapable(item.brand, item.model);
    return item;
}

const char* kItemColumns = "id, package_id, kind, brand, model, attrs";

bool hasCalibrationColumns(QSqlDatabase& db)
{
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA table_info(equipment_packages)")))
        return false;
    while (q.next())
        if (q.value(1).toString() == QLatin1String("calib_fine_shot_id"))
            return true;
    return false;
}

// `where` is a fixed literal.
QVector<EquipmentPackageView> loadPackageViews(QSqlDatabase& db, const char* where);

const char* anchorColumn(const QString& side)
{
    if (side == QLatin1String("fine")) return "calib_fine_shot_id";
    if (side == QLatin1String("coarse")) return "calib_coarse_shot_id";
    return nullptr;
}


} // namespace

// ---------------------------------------------------------------------------
// EquipmentItem attrs (de)serialization
// ---------------------------------------------------------------------------
QString EquipmentItem::attrsJson() const
{
    // rpmCapable is NOT persisted: it is re-derived on every read, like a basket's
    // specs, so a registry correction reaches existing packages.
    if (kind != QStringLiteral("grinder"))
        return QStringLiteral("{}");
    QJsonObject obj;
    if (!burrs.isEmpty())
        obj.insert(QStringLiteral("burrs"), burrs);
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void EquipmentItem::setAttrsFromJson(const QString& json)
{
    const QJsonObject obj = QJsonDocument::fromJson(json.toUtf8()).object();
    burrs = obj.value(QStringLiteral("burrs")).toString();
}

// ---------------------------------------------------------------------------
// EquipmentPackage / EquipmentPackageView round-trip
// ---------------------------------------------------------------------------
QVariantMap EquipmentPackage::toVariantMap() const
{
    return StorageColumns::toMap(*this, kCols);
}

EquipmentPackage EquipmentPackage::fromVariantMap(const QVariantMap& map)
{
    EquipmentPackage pkg;
    StorageColumns::fromMap(pkg, map, kCols);
    return pkg;
}

QVariantMap EquipmentPackageView::toVariantMap() const
{
    QVariantMap map = package.toVariantMap();
    map.insert(QStringLiteral("grinderBrand"), grinder.brand);
    map.insert(QStringLiteral("grinderModel"), grinder.model);
    map.insert(QStringLiteral("grinderBurrs"), grinder.burrs);
    map.insert(QStringLiteral("rpmCapable"), grinder.rpmCapable);
    // Specs are looked up, not stored, so a curated-DB refinement flows to every
    // package.
    map.insert(QStringLiteral("basketBrand"), basket.brand);
    map.insert(QStringLiteral("basketModel"), basket.model);
    if (!basket.brand.isEmpty() || !basket.model.isEmpty()) {
        if (const BasketAliases::BasketEntry* e =
                BasketAliases::findEntry(basket.brand, basket.model)) {
            map.insert(QStringLiteral("basketWallProfile"), BasketAliases::wallProfileName(e->wall));
            map.insert(QStringLiteral("basketRelativeFlow"), BasketAliases::flowRateName(e->flow));
            map.insert(QStringLiteral("basketPrecision"), e->precision);
            map.insert(QStringLiteral("basketDoseMinG"), e->doseMinG);
            map.insert(QStringLiteral("basketDoseMaxG"), e->doseMaxG);
            map.insert(QStringLiteral("basketSummary"), BasketAliases::summary(*e));
        }
    }
    // Puck prep's derived `distribution` is deliberately NOT emitted: it is an
    // AI-only signal, computed for buildCurrentBeanBlock and the MCP equipment tools.
    const QString puckCanon = puckPrep.model;
    if (!puckCanon.isEmpty()) {
        for (const QString& k : PuckPrep::flagKeys())
            map.insert(QStringLiteral("puckPrep_") + k, PuckPrep::has(puckCanon, k));
        map.insert(QStringLiteral("puckPrepCanonical"), puckCanon);
    }
    map.insert(QStringLiteral("shotCount"), shotCount);
    return map;
}

// ---------------------------------------------------------------------------
// EquipmentStorage
// ---------------------------------------------------------------------------
QVariantList EquipmentStorage::puckPrepFlags()
{
    return PuckPrep::flagRows();
}

EquipmentStorage::EquipmentStorage(QObject* parent)
    : QObject(parent)
{
}

EquipmentStorage::~EquipmentStorage()
{
    *m_destroyed = true;
    // Stop the worker while `this` is still alive: ~SerialDbWorker discards queued
    // tasks and waits for the in-flight one, whose result callback m_destroyed
    // suppresses.
    m_dbWorker.reset();
}

void EquipmentStorage::initialize(const QString& dbPath)
{
    m_dbPath = dbPath;
}

bool EquipmentStorage::isDbWorkIdle() const
{
    return !m_dbWorker || m_dbWorker->isIdle();
}

void EquipmentStorage::runAsync(const QString& connPrefix,
                                std::function<void(QSqlDatabase&)> work,
                                std::function<void(bool dbOpened)> done)
{
    if (m_dbPath.isEmpty()) {
        EQUIP_WARN_STDERR("Store", QString("not initialized, dropping %1").arg(connPrefix));
        return;
    }
    if (!m_dbWorker)
        m_dbWorker = std::make_unique<SerialDbWorker>(QStringLiteral("EquipmentStorageWorker"));
    m_dbWorker->run(m_dbPath, connPrefix, std::move(work), std::move(done), this, m_destroyed);
}

void EquipmentStorage::requestInventoryWithCompletion(QObject* context,
                                                       InventoryCompletion completion)
{
    requestInventoryInternal(context, std::move(completion), false);
}

void EquipmentStorage::requestInventoryInternal(QObject* context,
                                                InventoryCompletion completion, bool archived)
{
    if (m_dbPath.isEmpty()) {
        const QString reason = QStringLiteral("Equipment database is not initialized");
        if (completion && context)
            completion(false, {}, reason);
        return;
    }
    auto packages = std::make_shared<QVariantList>();
    const QPointer<QObject> safeContext(context);
    runAsync(archived ? QStringLiteral("equip_archived") : QStringLiteral("equip_inv"),
        [packages, archived](QSqlDatabase& db) {
            const QVector<EquipmentPackageView> inventory = archived
                ? loadArchivedStatic(db) : loadInventoryStatic(db);
            for (const EquipmentPackageView& entry : inventory)
                packages->append(entry.toVariantMap());
        },
        // Keep open failures distinct from a genuine empty inventory, so consumers
        // do not enable writes against an unknown package list.
        [packages, safeContext, context, callback = std::move(completion)](bool dbOpened) {
            const QString reason = dbOpened ? QString() : QStringLiteral("Could not open equipment database");
            if (callback && context && safeContext)
                callback(dbOpened, *packages, reason);
        });
}

void EquipmentStorage::requestArchivedWithCompletion(QObject* context, InventoryCompletion completion)
{
    requestInventoryInternal(context, std::move(completion), true);
}

void EquipmentStorage::requestRestorePackageWithCompletion(
    qint64 packageId, QObject* context, PackageUpdateCompletion completion)
{
    const QPointer<QObject> safeContext(context);
    if (m_dbPath.isEmpty()) {
        if (completion && safeContext)
            completion(packageId, packageId, false, QStringLiteral("dbUnavailable"));
        return;
    }
    auto ok = std::make_shared<bool>(false);
    auto failReason = std::make_shared<QString>();
    runAsync("equip_restore",
        [packageId, ok, failReason](QSqlDatabase& db) {
            *ok = restorePackageStatic(db, packageId, failReason.get());
        },
        [this, packageId, ok, failReason, safeContext,
         callback = std::move(completion)](bool dbOpened) {
            if (!dbOpened) *failReason = QStringLiteral("dbUnavailable");
            if (*ok)
                emit packagesChanged();
            if (callback && safeContext)
                callback(packageId, packageId, *ok, *failReason);
        });
}

void EquipmentStorage::requestMergePackagesWithCompletion(
    qint64 sourceId, qint64 targetId, QObject* context, PackageUpdateCompletion completion)
{
    const QPointer<QObject> safeContext(context);
    auto result = std::make_shared<EquipmentMergeResult>();
    result->error = QStringLiteral("dbUnavailable");
    const auto finish = [this, sourceId, targetId, result, safeContext, callback = std::move(completion)](bool) {
        if (result->ok) {
            emit packageSuperseded(sourceId, targetId);
            emit packagesChanged();
        }
        if (callback && safeContext)
            callback(sourceId, result->ok ? targetId : sourceId, result->ok, result->error);
    };
    if (m_dbPath.isEmpty()) {
        finish(false);
        return;
    }
    runAsync("equip_merge",
        [sourceId, targetId, result](QSqlDatabase& db) { *result = mergePackagesStatic(db, sourceId, targetId); },
        finish);
}

void EquipmentStorage::requestPackage(qint64 packageId)
{
    requestPackageInternal(packageId, nullptr, {}, true);
}

void EquipmentStorage::requestPackageWithCompletion(qint64 packageId, QObject* context,
                                                      PackageReadCompletion completion)
{
    requestPackageInternal(packageId, context, std::move(completion), false);
}

void EquipmentStorage::requestPackageInternal(qint64 packageId, QObject* context,
                                              PackageReadCompletion completion,
                                              bool emitLegacySignals)
{
    const QPointer<QObject> safeContext(context);
    if (m_dbPath.isEmpty()) {
        const QString reason = QStringLiteral("Equipment database is not initialized");
        if (completion && context && safeContext)
            completion(packageId, false, {}, reason);
        return;
    }
    auto result = std::make_shared<QVariantMap>();
    runAsync("equip_get",
        [packageId, result](QSqlDatabase& db) {
            const EquipmentPackageView view = loadPackageViewStatic(db, packageId);
            if (view.package.isValid())
                *result = view.toVariantMap();
        },
        // An empty packageReady means a real not-found only: an open failure emits
        // nothing, so selection consumers keep their state.
        [this, packageId, result, safeContext, context,
         callback = std::move(completion), emitLegacySignals](bool dbOpened) {
            const QString reason = dbOpened ? QString() : QStringLiteral("Could not open equipment database");
            if (emitLegacySignals && dbOpened)
                emit packageReady(packageId, *result);
            if (callback && context && safeContext)
                callback(packageId, dbOpened, *result, reason);
        });
}

qint64 EquipmentStorage::createPackageStatic(QSqlDatabase& db, const QVariantMap& packageMap,
                                            EquipmentPackageView* view, QString* failReason,
                                            bool* reused)
{
    EquipmentPackage pkg = EquipmentPackage::fromVariantMap(packageMap);
    pkg.lastUsedEpoch = QDateTime::currentSecsSinceEpoch();
    const QString brand = packageMap.value(QStringLiteral("grinderBrand")).toString();
    const QString model = packageMap.value(QStringLiteral("grinderModel")).toString();
    const QString burrs = packageMap.value(QStringLiteral("grinderBurrs")).toString();
    const QString basketBrand = packageMap.value(QStringLiteral("basketBrand")).toString();
    const QString basketModel = packageMap.value(QStringLiteral("basketModel")).toString();
    const QString puckPrep = PuckPrep::canonicalMerged(QString(), packageMap);
    // Recreating archived gear restores that package rather than duplicating it.
    qint64 id = findPackageByGrinderIdentityStatic(db, brand, model, burrs, 0,
                                                   basketBrand, basketModel, puckPrep,
                                                   /*includeArchived*/ true);
    if (id > 0 && !loadPackageStatic(db, id).inInventory
        && !restorePackageStatic(db, id, failReason))
        return -1;
    if (reused)
        *reused = id > 0;
    if (id <= 0) {
        // block-duplicate-active-names: the dialog shows the cause, ShotServer's
        // POST /api/equipment answers 409, MCP names it.
        if (findPackageByNameStatic(db, pkg.name, 0) > 0) {
            if (failReason)
                *failReason = QStringLiteral("nameInUse");
            return -1;
        }
        id = createPackageWithGrinderStatic(db, pkg, brand, model, burrs,
                                            basketBrand, basketModel, puckPrep);
        if (id <= 0 && failReason)
            *failReason = QStringLiteral("insertFailed");
    }
    if (id > 0 && view)
        *view = loadPackageViewStatic(db, id);
    return id;
}

void EquipmentStorage::requestCreatePackageWithCompletion(
    const QVariantMap& packageMap, QObject* completionContext,
    PackageCreateCompletion completion)
{
    QPointer<QObject> contextGuard(completionContext);
    auto newId = std::make_shared<qint64>(-1);
    auto created = std::make_shared<QVariantMap>();
    runAsync("equip_create",
        [packageMap, newId, created](QSqlDatabase& db) {
            EquipmentPackageView view;
            QString failReason;
            *newId = createPackageStatic(db, packageMap, &view, &failReason);
            if (*newId > 0)
                *created = view.toVariantMap();
            else if (!failReason.isEmpty())
                (*created)[QStringLiteral("error")] = failReason;
        },
        // Write: complete regardless — *newId is -1 on failure, a terminal status.
        [this, newId, created, contextGuard, completion](bool) {
            if (*newId > 0)
                emit packagesChanged();
            if (completion && contextGuard)
                completion(*newId, *created);
        });
}

void EquipmentStorage::requestUpdatePackage(qint64 packageId, const QVariantMap& fields)
{
    requestUpdatePackageImpl(packageId, fields, nullptr, {}, std::nullopt, std::nullopt, true);
}

void EquipmentStorage::requestUpdatePackageWithCompletion(
    qint64 packageId, const QVariantMap& fields, QObject* context,
    PackageUpdateCompletion completion, std::optional<QString> expectedName,
    std::optional<QVariantMap> expectedEditable)
{
    requestUpdatePackageImpl(packageId, fields, context, std::move(completion),
                             std::move(expectedName), std::move(expectedEditable), false);
}

void EquipmentStorage::requestUpdatePackageImpl(
    qint64 packageId, const QVariantMap& fields, QObject* completionContext,
    PackageUpdateCompletion completion, std::optional<QString> expectedName,
    std::optional<QVariantMap> expectedEditable,
    bool emitLegacyCompletionSignals)
{
    QPointer<QObject> contextGuard(completionContext);
    if (m_dbPath.isEmpty()) {
        EQUIP_WARN_STDERR("Update",
                          QString("requestUpdatePackage on uninitialized storage, package %1")
                              .arg(packageId));
        if (emitLegacyCompletionSignals)
            emit packageUpdated(packageId, false);
        if (completion && contextGuard)
            completion(packageId, packageId, false, QStringLiteral("updateFailed"));
        return;
    }
    if ((expectedName && expectedEditable)
        || (expectedName && (fields.size() != 1 || !fields.contains(QStringLiteral("name"))))) {
        if (emitLegacyCompletionSignals)
            emit packageUpdated(packageId, false);
        if (completion && contextGuard)
            completion(packageId, packageId, false, QStringLiteral("invalidPrecondition"));
        return;
    }
    auto success = std::make_shared<bool>(false);
    // Set when the failure has a caller-actionable cause.
    auto failReason = std::make_shared<QString>();
    // An identity edit may return a DIFFERENT package id (a fork or a merge
    // target); non-identity fields (e.g. name) apply to that package.
    auto resultId = std::make_shared<qint64>(packageId);
    runAsync("equip_update",
        [packageId, fields, success, resultId, failReason, expectedName,
         expectedEditable](QSqlDatabase& db) {
            bool any = false;
            std::unique_ptr<DbWriteTxn> outerTransaction;
            if (expectedEditable) {
                const QStringList requiredKeys{
                    QStringLiteral("name"), QStringLiteral("grinderBrand"),
                    QStringLiteral("grinderModel"), QStringLiteral("grinderBurrs"),
                    QStringLiteral("basketBrand"), QStringLiteral("basketModel"),
                    QStringLiteral("puckPrepCanonical")};
                if (!EditablePrecondition::hasExactStringFields(*expectedEditable, requiredKeys)) {
                    *failReason = QStringLiteral("invalidPrecondition");
                    return;
                }
                outerTransaction = std::make_unique<DbWriteTxn>(
                    DbWriteTxn::begin(db, "equipment editable snapshot precondition"));
                if (!outerTransaction->ok()) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                if (currentPackageIdStatic(db, packageId) != packageId
                    || !EditablePrecondition::mapMatches(*expectedEditable,
                                                         editableSnapshotStatic(db, packageId))) {
                    *failReason = QStringLiteral("expectedEditableConflict");
                    return;
                }
            }
            if (expectedName) {
                // The precondition must also serialize against writers using a
                // separate SQLite connection (for example MCP tools), not just
                // requests queued on this EquipmentStorage worker.
                DbWriteTxn txn = DbWriteTxn::begin(db, "equipment name precondition update");
                if (!txn.ok()) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                QSqlQuery currentName(db);
                currentName.prepare("SELECT name FROM equipment_packages WHERE id = ?");
                currentName.addBindValue(packageId);
                if (!currentName.exec() || !currentName.next()) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                const QString currentRawName = currentName.value(0).toString();
                currentName.finish();
                if (!EditablePrecondition::rawStringMatches(*expectedName, currentRawName)) {
                    *failReason = QStringLiteral("expectedNameConflict");
                    return;
                }
                const QString newName = fields.value(QStringLiteral("name")).toString().trimmed();
                if (QString::compare(newName, currentRawName.trimmed(), Qt::CaseInsensitive) != 0
                    && findPackageByNameStatic(db, newName, packageId) > 0) {
                    *failReason = QStringLiteral("nameInUse");
                    return;
                }
                if (!updatePackageFieldsStatic(db, packageId, fields)) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                if (!txn.commit()) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                *success = true;
                return;
            }
            // block-duplicate-active-names, checked before anything is applied so a
            // rejected rename is a clean no-op.
            //
            // Gated on the name CHANGING, not on its presence: both save paths send
            // `name` on every save, and derived names ("{brand} {model}", see
            // createPackageWithGrinderStatic) repeat by design, so a presence test
            // would block Save on gear the user never named. Pre-existing
            // duplicates stay; this rule is now-and-future only.
            if (fields.contains(QStringLiteral("name"))) {
                const QString newName = fields.value(QStringLiteral("name")).toString().trimmed();
                const QString oldName = loadPackageStatic(db, packageId).name.trimmed();
                const bool renamed = QString::compare(newName, oldName, Qt::CaseInsensitive) != 0;
                if (renamed && findPackageByNameStatic(db, newName, packageId) > 0) {
                    EQUIP_WARN_STDERR("Update",
                                      QString("rejecting rename of package %1 to %2 - already used by another in-inventory package")
                                          .arg(packageId)
                                          .arg(newName));
                    *success = false;
                    *resultId = packageId;
                    *failReason = QStringLiteral("nameInUse");
                    return;
                }
            }
            const bool touchesGrinder = fields.contains(QStringLiteral("grinderBrand"))
                || fields.contains(QStringLiteral("grinderModel"))
                || fields.contains(QStringLiteral("grinderBurrs"));
            const bool touchesBasket = fields.contains(QStringLiteral("basketBrand"))
                || fields.contains(QStringLiteral("basketModel"));
            const bool touchesPuckPrep = PuckPrep::mapTouches(fields);
            if (touchesGrinder || touchesBasket || touchesPuckPrep) {
                // Editing a retired or deleted package would add a second copy of its gear.
                if (currentPackageIdStatic(db, packageId) != packageId) {
                    *failReason = QStringLiteral("updateFailed");
                    return;
                }
                const EquipmentItem cur = loadGrinderItemStatic(db, packageId);
                const EquipmentItem curBasket = loadBasketItemStatic(db, packageId);
                const EquipmentItem curPuck = loadPuckPrepItemStatic(db, packageId);
                const QString brand = fields.value(QStringLiteral("grinderBrand"), cur.brand).toString();
                const QString model = fields.value(QStringLiteral("grinderModel"), cur.model).toString();
                const QString burrs = fields.value(QStringLiteral("grinderBurrs"), cur.burrs).toString();
                const QString bBrand = fields.value(QStringLiteral("basketBrand"), curBasket.brand).toString();
                const QString bModel = fields.value(QStringLiteral("basketModel"), curBasket.model).toString();
                const QString puck = PuckPrep::canonicalMerged(curPuck.model, fields);
                *resultId = supersedeOrEditStatic(db, packageId, brand, model, burrs,
                                                  bBrand, bModel, puck,
                                                  outerTransaction != nullptr);
                if (*resultId <= 0) {
                    // The identity edit rolled back (lock, or a genuine SQL error).
                    // Stop here rather than applying the remaining fields: a save
                    // that persists the rename but drops the burr change, and
                    // reports success, is the worst of the three outcomes.
                    EQUIP_WARN_STDERR("Update",
                                      QString("identity edit failed for package %1 - reporting the whole update as failed")
                                          .arg(packageId));
                    *success = false;
                    *resultId = packageId;  // signals carry a real id, not the sentinel
                    return;
                }
                any = true;
            }
            QVariantMap pkgFields = fields;
            pkgFields.remove(QStringLiteral("grinderBrand"));
            pkgFields.remove(QStringLiteral("grinderModel"));
            pkgFields.remove(QStringLiteral("grinderBurrs"));
            pkgFields.remove(QStringLiteral("basketBrand"));
            pkgFields.remove(QStringLiteral("basketModel"));
            for (const QString& k : PuckPrep::flagKeys())
                pkgFields.remove(QStringLiteral("puckPrep_") + k);
            if (!pkgFields.isEmpty()) {
                // NOT `|| any`: a successful identity edit must not mask a failed
                // rename. The identity edit committed in its own transaction and
                // cannot be undone from here, so the honest report is failure.
                const bool fieldsUpdated = updatePackageFieldsStatic(db, *resultId, pkgFields);
                if (!fieldsUpdated) {
                    EQUIP_WARN_STDERR("Update",
                                      QString("package-field update failed for %1 - reporting the whole update as failed")
                                          .arg(*resultId));
                    *success = false;
                    // Report the id the CALLER asked about, as the identity
                    // branch does: the ShotServer handler filters on `updatedId ==
                    // packageId` and would otherwise never answer the request.
                    *resultId = packageId;
                    // `any` is true here only if the identity edit already
                    // committed, so name which of the two failures this is: the
                    // save is half-applied and re-submitting it is not a no-op.
                    *failReason = any && !outerTransaction
                        ? QStringLiteral("partiallyApplied") : QStringLiteral("updateFailed");
                    return;
                }
                any = true;
            }
            if (outerTransaction && !outerTransaction->commit()) {
                *resultId = packageId;
                *failReason = QStringLiteral("updateFailed");
                return;
            }
            *success = any;
        },
        // Write: emit regardless — *success is false on open failure, the
        // terminal status callers wait on.
        [this, packageId, resultId, success, failReason, contextGuard, completion,
         emitLegacyCompletionSignals](bool) {
            // Before packageUpdated: a surface that re-activates the result id on
            // packageUpdated must find caches already following the fork.
            if (*success && *resultId != packageId)
                emit packageSuperseded(packageId, *resultId);
            if (emitLegacyCompletionSignals)
                emit packageUpdated(*resultId, *success);
            if (*success)
                emit packagesChanged();
            if (completion && contextGuard) {
                const QString reason = *success ? QString()
                                                : failReason->isEmpty()
                                                      ? QStringLiteral("updateFailed")
                                                      : *failReason;
                completion(packageId, *resultId, *success, reason);
            }
        });
}

void EquipmentStorage::requestTouchLastUsed(qint64 packageId)
{
    runAsync("equip_touch",
        [packageId](QSqlDatabase& db) {
            QSqlQuery query(db);
            query.prepare("UPDATE equipment_packages SET last_used = :now, "
                          "updated_at = strftime('%s', 'now') WHERE id = :id");
            query.bindValue(":now", QDateTime::currentSecsSinceEpoch());
            query.bindValue(":id", packageId);
            if (!query.exec())
                EQUIP_WARN_STDERR("Store",
                                  QString("touch last_used failed: %1")
                                      .arg(query.lastError().text()));
        },
        [](bool) {});
}

void EquipmentStorage::requestDeletePackageWithCompletion(
    qint64 packageId, QObject* context, PackageDeleteCompletion completion)
{
    QPointer<QObject> contextGuard(context);
    auto success = std::make_shared<bool>(false);
    runAsync("equip_delete",
        [packageId, success](QSqlDatabase& db) {
            // Hard delete is for mistaken creations; any reference leaves only
            // Remove (soft-delete): a shot (history), another package's
            // superseded_by (a dangling lineage pointer), or a recipe. The recipes
            // table is counted only when it exists — RecipeStorage creates it on
            // its own first initialize, and a missing table would fail the
            // pre-check and block every delete.
            const bool hasRecipes = db.tables().contains(QStringLiteral("recipes"));
            const QString countSql = QStringLiteral(
                "SELECT "
                "(SELECT COUNT(*) FROM shots WHERE equipment_id = :id) + "
                "(SELECT COUNT(*) FROM equipment_packages WHERE superseded_by = :id)")
                + (hasRecipes ? QStringLiteral(" + (SELECT COUNT(*) FROM recipes WHERE equipment_id = :id)")
                              : QString());
            QString failure;
            const auto result = ReferencedDelete::run(
                db, countSql, packageId, "equipment package delete",
                [](QSqlDatabase& transactionDb, qint64 id, QString* error) {
                    QSqlQuery delItems(transactionDb);
                    delItems.prepare(QStringLiteral("DELETE FROM equipment_items WHERE package_id = :id"));
                    delItems.bindValue(QStringLiteral(":id"), id);
                    if (!delItems.exec()) {
                        if (error)
                            *error = delItems.lastError().text();
                        return false;
                    }
                    QSqlQuery delPackage(transactionDb);
                    delPackage.prepare(QStringLiteral("DELETE FROM equipment_packages WHERE id = :id"));
                    delPackage.bindValue(QStringLiteral(":id"), id);
                    if (!delPackage.exec() || delPackage.numRowsAffected() != 1) {
                        if (error)
                            *error = delPackage.lastError().text();
                        return false;
                    }
                    return true;
                }, nullptr, &failure);
            *success = result == ReferencedDelete::Result::Deleted;
            if (result == ReferencedDelete::Result::Referenced) {
                EQUIP_WARN_STDERR("Delete",
                                  QString("refusing to delete package %1 with references")
                                      .arg(packageId));
            } else if (!*success) {
                EQUIP_WARN_STDERR("Delete",
                                  QString("delete of package %1 failed: %2")
                                      .arg(packageId).arg(failure));
            }
        },
        // Write: emit regardless — *success is false on open failure, terminal.
        [this, packageId, success, contextGuard, completion](bool) {
            if (*success)
                emit packagesChanged();
            if (completion && contextGuard)
                completion(packageId, *success);
        });
}

// ---------------------------------------------------------------------------
// Static helpers
// ---------------------------------------------------------------------------
bool EquipmentStorage::ensureTablesStatic(QSqlDatabase& db)
{
    QSqlQuery query(db);
    const bool okPkg = query.exec(R"(
        CREATE TABLE IF NOT EXISTS equipment_packages (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            name TEXT,
            in_inventory INTEGER NOT NULL DEFAULT 1,
            last_grind_setting TEXT,
            last_rpm INTEGER,
            last_used INTEGER,
            superseded_by INTEGER,
            calib_fine_shot_id INTEGER,
            calib_coarse_shot_id INTEGER,
            created_at INTEGER DEFAULT (strftime('%s', 'now')),
            updated_at INTEGER DEFAULT (strftime('%s', 'now'))
        )
    )");
    if (!okPkg) {
        EQUIP_WARN_STDERR("Schema",
                          QString("failed to create equipment_packages table: %1")
                              .arg(query.lastError().text()));
        return false;
    }
    const bool okItem = query.exec(R"(
        CREATE TABLE IF NOT EXISTS equipment_items (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            package_id INTEGER NOT NULL,
            kind TEXT NOT NULL,
            brand TEXT,
            model TEXT,
            attrs TEXT,
            created_at INTEGER DEFAULT (strftime('%s', 'now')),
            updated_at INTEGER DEFAULT (strftime('%s', 'now'))
        )
    )");
    if (!okItem) {
        EQUIP_WARN_STDERR("Schema",
                          QString("failed to create equipment_items table: %1")
                              .arg(query.lastError().text()));
        return false;
    }
    query.exec("CREATE INDEX IF NOT EXISTS idx_equipment_inventory ON equipment_packages(in_inventory, last_used DESC)");
    query.exec("CREATE INDEX IF NOT EXISTS idx_equipment_items_package ON equipment_items(package_id, kind)");
    return true;
}

qint64 EquipmentStorage::insertPackageStatic(QSqlDatabase& db, const EquipmentPackage& pkg)
{
    QSqlQuery query(db);
    StorageColumns::prepareInsert(query, QStringLiteral("equipment_packages"), pkg, kCols);
    if (!query.exec()) {
        EQUIP_WARN_STDERR("Store",
                          QString("package insert failed: %1")
                              .arg(query.lastError().text()));
        return -1;
    }
    return query.lastInsertId().toLongLong();
}

qint64 EquipmentStorage::insertItemStatic(QSqlDatabase& db, const EquipmentItem& item)
{
    QSqlQuery query(db);
    query.prepare("INSERT INTO equipment_items (package_id, kind, brand, model, attrs) "
                  "VALUES (:package_id, :kind, :brand, :model, :attrs)");
    query.bindValue(":package_id", item.packageId);
    query.bindValue(":kind", item.kind);
    query.bindValue(":brand", nullIfEmpty(item.brand));
    query.bindValue(":model", nullIfEmpty(item.model));
    query.bindValue(":attrs", item.attrsJson());
    if (!query.exec()) {
        EQUIP_WARN_STDERR("Store", QString("item insert failed: %1").arg(query.lastError().text()));
        return -1;
    }
    return query.lastInsertId().toLongLong();
}

qint64 EquipmentStorage::createPackageWithGrinderStatic(QSqlDatabase& db, EquipmentPackage pkg,
                                                        const QString& brand, const QString& model,
                                                        const QString& burrs,
                                                        const QString& basketBrand,
                                                        const QString& basketModel,
                                                        const QString& puckPrep)
{
    // A basket-only tea setup (add-recipe-wizard-tea).
    const bool grinderLess = brand.trimmed().isEmpty() && model.trimmed().isEmpty()
        && burrs.trimmed().isEmpty();
    // Persisted so it survives identity edits (the id, never the name, is the
    // permanent handle). Deliberately not unique: same-grinder packages differing
    // only by basket or puck prep both derive "{brand} {model}".
    // block-duplicate-active-names applies to user-entered names, in
    // createPackageStatic and requestUpdatePackage; the direct callers (migration,
    // device import) reproduce gear the user owns.
    if (pkg.name.trimmed().isEmpty())
        pkg.name = grinderLess
            ? (basketBrand.trimmed() + QLatin1Char(' ') + basketModel.trimmed()).trimmed()
            : (brand.trimmed() + QLatin1Char(' ') + model.trimmed()).trimmed();
    const qint64 packageId = insertPackageStatic(db, pkg);
    if (packageId <= 0)
        return -1;
    auto dropPackage = [&]() {
        QSqlQuery dp(db);
        dp.prepare("DELETE FROM equipment_packages WHERE id = :id");
        dp.bindValue(":id", packageId);
        // On the direct (non-transactional) create path a failed cleanup orphans
        // the package row; the fork path's outer transaction rolls it back anyway.
        if (!dp.exec())
            EQUIP_WARN_STDERR("Create",
                              QString("rollback drop of package %1 failed (possible orphan): %2")
                                  .arg(packageId)
                                  .arg(dp.lastError().text()));
    };
    if (!grinderLess) {
        EquipmentItem grinder;
        grinder.packageId = packageId;
        grinder.kind = QStringLiteral("grinder");
        grinder.brand = brand;
        grinder.model = model;
        grinder.burrs = burrs;
        if (insertItemStatic(db, grinder) <= 0) {
            // A package that ASKED for a grinder but lost the item would resolve
            // to a blank grinder everywhere.
            dropPackage();
            return -1;
        }
    }
    // The optional items are fatal on failure too: a half-built package would
    // silently lose an identity the caller asked for.
    auto dropAll = [&]() {
        QSqlQuery di(db);
        di.prepare("DELETE FROM equipment_items WHERE package_id = :id");
        di.bindValue(":id", packageId);
        if (!di.exec())
            EQUIP_WARN_STDERR("Create",
                              QString("rollback delete of items for package %1 failed (possible orphan): %2")
                                  .arg(packageId)
                                  .arg(di.lastError().text()));
        dropPackage();
    };
    if (!basketBrand.trimmed().isEmpty() || !basketModel.trimmed().isEmpty()) {
        EquipmentItem basket;
        basket.packageId = packageId;
        basket.kind = QStringLiteral("basket");
        basket.brand = basketBrand.trimmed();
        basket.model = basketModel.trimmed();
        if (insertItemStatic(db, basket) <= 0) {
            dropAll();
            return -1;
        }
    }
    // Re-canonicalized: the dedup compares it with a plain '='.
    const QString puckCanon = PuckPrep::recanonical(puckPrep);
    if (!puckCanon.isEmpty()) {
        EquipmentItem puck;
        puck.packageId = packageId;
        puck.kind = QStringLiteral("puckprep");
        puck.model = puckCanon;
        if (insertItemStatic(db, puck) <= 0) {
            dropAll();
            return -1;
        }
    }
    return packageId;
}

EquipmentPackage EquipmentStorage::loadPackageStatic(QSqlDatabase& db, qint64 packageId)
{
    QSqlQuery query(db);
    query.prepare(QString("SELECT %1 FROM equipment_packages WHERE id = :id").arg(packageColumnList()));
    query.bindValue(":id", packageId);
    if (!query.exec() || !query.next())
        return EquipmentPackage();
    return packageFromQueryRow(query);
}

qint64 EquipmentStorage::currentPackageIdStatic(QSqlDatabase& db, qint64 packageId)
{
    // Every non-enrichment edit adds a hop, so the chain is unbounded in length;
    // the visited set only stops a cycle, which nothing should create.
    QSet<qint64> visited;
    while (packageId > 0 && !visited.contains(packageId)) {
        visited.insert(packageId);
        const EquipmentPackage pkg = loadPackageStatic(db, packageId);
        if (!pkg.isValid())
            return 0;
        if (pkg.inInventory)
            return pkg.id;
        packageId = pkg.supersededBy;
    }
    return 0;
}

EquipmentItem EquipmentStorage::loadGrinderItemStatic(QSqlDatabase& db, qint64 packageId)
{
    QSqlQuery query(db);
    query.prepare(QString("SELECT %1 FROM equipment_items "
                          "WHERE package_id = :id AND kind = 'grinder' ORDER BY id LIMIT 1")
                      .arg(QLatin1String(kItemColumns)));
    query.bindValue(":id", packageId);
    if (!query.exec() || !query.next())
        return EquipmentItem();
    return grinderItemFromQueryRow(query);
}

EquipmentItem EquipmentStorage::loadBasketItemStatic(QSqlDatabase& db, qint64 packageId)
{
    QSqlQuery query(db);
    query.prepare(QString("SELECT %1 FROM equipment_items "
                          "WHERE package_id = :id AND kind = 'basket' ORDER BY id LIMIT 1")
                      .arg(QLatin1String(kItemColumns)));
    query.bindValue(":id", packageId);
    if (!query.exec() || !query.next())
        return EquipmentItem();
    return grinderItemFromQueryRow(query);  // generic item read (kind/brand/model)
}

bool EquipmentStorage::setBasketItemStatic(QSqlDatabase& db, qint64 packageId,
                                           const QString& brand, const QString& model)
{
    const QString b = brand.trimmed();
    const QString m = model.trimmed();
    const EquipmentItem cur = loadBasketItemStatic(db, packageId);
    const bool wantNone = b.isEmpty() && m.isEmpty();

    // A statement affecting 0 rows is success (see header), so numRowsAffected()
    // is not checked.
    if (wantNone) {
        if (!cur.isValid())
            return true;
        QSqlQuery del(db);
        del.prepare("DELETE FROM equipment_items WHERE package_id = :id AND kind = 'basket'");
        del.bindValue(":id", packageId);
        if (!del.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("basket clear failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(del.lastError().text()));
            return false;
        }
        return true;
    }

    if (cur.isValid()) {
        QSqlQuery upd(db);
        upd.prepare("UPDATE equipment_items SET brand = :brand, model = :model, attrs = '{}', "
                    "updated_at = strftime('%s', 'now') WHERE package_id = :id AND kind = 'basket'");
        upd.bindValue(":brand", nullIfEmpty(b));
        upd.bindValue(":model", nullIfEmpty(m));
        upd.bindValue(":id", packageId);
        if (!upd.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("basket update failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(upd.lastError().text()));
            return false;
        }
        return true;
    }

    EquipmentItem basket;
    basket.packageId = packageId;
    basket.kind = QStringLiteral("basket");
    basket.brand = b;
    basket.model = m;
    return insertItemStatic(db, basket) > 0;
}

EquipmentItem EquipmentStorage::loadPuckPrepItemStatic(QSqlDatabase& db, qint64 packageId)
{
    QSqlQuery query(db);
    query.prepare(QString("SELECT %1 FROM equipment_items "
                          "WHERE package_id = :id AND kind = 'puckprep' ORDER BY id LIMIT 1")
                      .arg(QLatin1String(kItemColumns)));
    query.bindValue(":id", packageId);
    if (!query.exec() || !query.next())
        return EquipmentItem();
    return grinderItemFromQueryRow(query);  // generic item read
}

EquipmentPackageView EquipmentStorage::loadPackageViewStatic(QSqlDatabase& db, qint64 packageId)
{
    EquipmentPackageView view;
    view.package = loadPackageStatic(db, packageId);
    if (!view.package.isValid())
        return view;
    view.grinder = loadGrinderItemStatic(db, packageId);
    view.basket = loadBasketItemStatic(db, packageId);
    view.puckPrep = loadPuckPrepItemStatic(db, packageId);
    QSqlQuery shots(db);
    shots.prepare("SELECT COUNT(*) FROM shots WHERE equipment_id = ?");
    shots.addBindValue(packageId);
    if (shots.exec() && shots.next())
        view.shotCount = shots.value(0).toLongLong();
    return view;
}

bool EquipmentStorage::setPuckPrepItemStatic(QSqlDatabase& db, qint64 packageId,
                                             const QString& puckPrep)
{
    // The identity dedup compares `model` with a plain '='; this also drops
    // unknown tokens.
    const QString canon = PuckPrep::recanonical(puckPrep);
    const EquipmentItem cur = loadPuckPrepItemStatic(db, packageId);

    if (canon.isEmpty()) {
        if (!cur.isValid())
            return true;
        QSqlQuery del(db);
        del.prepare("DELETE FROM equipment_items WHERE package_id = :id AND kind = 'puckprep'");
        del.bindValue(":id", packageId);
        if (!del.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("puckprep clear failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(del.lastError().text()));
            return false;
        }
        return true;
    }

    if (cur.isValid()) {
        QSqlQuery upd(db);
        upd.prepare("UPDATE equipment_items SET brand = NULL, model = :model, attrs = '{}', "
                    "updated_at = strftime('%s', 'now') WHERE package_id = :id AND kind = 'puckprep'");
        upd.bindValue(":model", canon);
        upd.bindValue(":id", packageId);
        if (!upd.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("puckprep update failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(upd.lastError().text()));
            return false;
        }
        return true;
    }

    EquipmentItem puck;
    puck.packageId = packageId;
    puck.kind = QStringLiteral("puckprep");
    puck.model = canon;
    return insertItemStatic(db, puck) > 0;
}

QVector<EquipmentPackageView> EquipmentStorage::loadInventoryStatic(QSqlDatabase& db)
{
    return loadPackageViews(db, "in_inventory = 1");
}

QVector<EquipmentPackageView> EquipmentStorage::loadArchivedStatic(QSqlDatabase& db)
{
    return loadPackageViews(db, "in_inventory = 0 AND superseded_by IS NULL");
}

bool EquipmentStorage::restorePackageStatic(QSqlDatabase& db, qint64 packageId,
                                            QString* failReason)
{
    const EquipmentPackage pkg = loadPackageStatic(db, packageId);
    if (!pkg.isValid() || pkg.inInventory || pkg.supersededBy > 0) {
        if (failReason) *failReason = QStringLiteral("notArchived");
        return false;
    }
    QSqlQuery q(db);
    q.prepare("UPDATE equipment_packages SET in_inventory = 1, updated_at = strftime('%s','now') WHERE id = :id");
    q.bindValue(":id", packageId);
    if (!q.exec()) {
        EQUIP_WARN_STDERR("Identity",
                          QString("restore of package %1 failed: %2").arg(packageId).arg(q.lastError().text()));
        if (failReason) *failReason = QStringLiteral("sqlFailed");
        return false;
    }
    EQUIP_INFO_STDERR("Identity", QString("package %1 restored to inventory").arg(packageId));
    return true;
}

namespace {
QVector<EquipmentPackageView> loadPackageViews(QSqlDatabase& db, const char* where)
{
    QVector<EquipmentPackageView> views;
    QSqlQuery query(db);
    if (!query.exec(QString("SELECT %1, "
                            "(SELECT COUNT(*) FROM shots WHERE equipment_id = equipment_packages.id) AS shot_count "
                            "FROM equipment_packages WHERE %2 "
                            "ORDER BY last_used DESC, id DESC").arg(packageColumnList(), QLatin1String(where)))) {
        EQUIP_WARN_STDERR("Store",
                          QString("inventory query failed: %1")
                              .arg(query.lastError().text()));
        return views;
    }
    const int shotCountCol = query.record().indexOf("shot_count");
    QVector<qint64> ids;
    while (query.next()) {
        EquipmentPackageView view;
        view.package = packageFromQueryRow(query);
        if (shotCountCol >= 0)
            view.shotCount = query.value(shotCountCol).toLongLong();
        views.append(view);
        ids.append(view.package.id);
    }
    // Per-package reads: an inventory is a handful of rows.
    for (qsizetype i = 0; i < views.size(); ++i) {
        views[i].grinder = EquipmentStorage::loadGrinderItemStatic(db, ids.at(i));
        views[i].basket = EquipmentStorage::loadBasketItemStatic(db, ids.at(i));
        views[i].puckPrep = EquipmentStorage::loadPuckPrepItemStatic(db, ids.at(i));
    }
    return views;
}
} // namespace

QVariantMap EquipmentStorage::editableSnapshotStatic(QSqlDatabase& db, qint64 packageId)
{
    const EquipmentPackage package = loadPackageStatic(db, packageId);
    if (!package.isValid())
        return {};
    const EquipmentItem grinder = loadGrinderItemStatic(db, packageId);
    const EquipmentItem basket = loadBasketItemStatic(db, packageId);
    const EquipmentItem puckPrep = loadPuckPrepItemStatic(db, packageId);
    return {
        {QStringLiteral("name"), package.name},
        {QStringLiteral("grinderBrand"), grinder.brand},
        {QStringLiteral("grinderModel"), grinder.model},
        {QStringLiteral("grinderBurrs"), grinder.burrs},
        {QStringLiteral("basketBrand"), basket.brand},
        {QStringLiteral("basketModel"), basket.model},
        {QStringLiteral("puckPrepCanonical"), puckPrep.model},
    };
}

bool EquipmentStorage::updatePackageFieldsStatic(QSqlDatabase& db, qint64 packageId, const QVariantMap& fields)
{
    const QHash<QString, const PkgCol*>& kColumnFor = packageColumnForKey();
    QStringList assignments;
    QVariantList values;
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
        const PkgCol* col = kColumnFor.value(it.key(), nullptr);
        if (!col) {
            EQUIP_WARN_STDERR("Update", QString("ignoring unknown package field %1").arg(it.key()));
            continue;
        }
        assignments << QString("%1 = ?").arg(QString::fromLatin1(col->sql));
        EquipmentPackage scratch;
        col->set(scratch, it.value());
        values << col->bind(scratch);
    }
    if (assignments.isEmpty())
        return false;
    QSqlQuery query(db);
    query.prepare(QString("UPDATE equipment_packages SET %1, updated_at = strftime('%s', 'now') WHERE id = ?")
                      .arg(assignments.join(QStringLiteral(", "))));
    int pos = 0;
    for (const QVariant& value : values)
        query.bindValue(pos++, value);
    query.bindValue(pos, packageId);
    if (!query.exec()) {
        EQUIP_WARN_STDERR("Update",
                          QString("package update failed for %1 : %2")
                              .arg(packageId)
                              .arg(query.lastError().text()));
        return false;
    }
    return query.numRowsAffected() > 0;
}

bool EquipmentStorage::updateGrinderItemStatic(QSqlDatabase& db, qint64 packageId,
                                               const QString& brand, const QString& model,
                                               const QString& burrs)
{
    // Grinder-less packages exist since add-recipe-wizard-tea.
    const QString b = brand.trimmed();
    const QString m = model.trimmed();
    const QString bu = burrs.trimmed();
    const EquipmentItem cur = loadGrinderItemStatic(db, packageId);
    const bool wantNone = b.isEmpty() && m.isEmpty() && bu.isEmpty();

    if (wantNone) {
        if (!cur.isValid())
            return true;
        QSqlQuery del(db);
        del.prepare("DELETE FROM equipment_items WHERE package_id = :id AND kind = 'grinder'");
        del.bindValue(":id", packageId);
        if (!del.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("grinder clear failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(del.lastError().text()));
            return false;
        }
        return true;
    }

    EquipmentItem item;
    item.brand = b;
    item.model = m;
    item.burrs = bu;

    if (cur.isValid()) {
        QSqlQuery query(db);
        query.prepare("UPDATE equipment_items SET brand = :brand, model = :model, attrs = :attrs, "
                      "updated_at = strftime('%s', 'now') WHERE package_id = :id AND kind = 'grinder'");
        query.bindValue(":brand", nullIfEmpty(b));
        query.bindValue(":model", nullIfEmpty(m));
        query.bindValue(":attrs", item.attrsJson());
        query.bindValue(":id", packageId);
        if (!query.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("grinder item update failed for package %1 : %2")
                                  .arg(packageId)
                                  .arg(query.lastError().text()));
            return false;
        }
        return true;
    }

    item.packageId = packageId;
    item.kind = QStringLiteral("grinder");
    if (insertItemStatic(db, item) <= 0) {
        EQUIP_WARN_STDERR("Identity",
                          QString("grinder item insert failed for package %1")
                              .arg(packageId));
        return false;
    }
    return true;
}

qint64 EquipmentStorage::findPackageByGrinderIdentityStatic(QSqlDatabase& db, const QString& brand,
                                                            const QString& model, const QString& burrs,
                                                            qint64 excludeId,
                                                            const QString& basketBrand,
                                                            const QString& basketModel,
                                                            const QString& puckPrep,
                                                            bool includeArchived, bool* lookupOk)
{
    if (lookupOk) *lookupOk = false;
    // EVERY component (the grinder too, since add-recipe-wizard-tea) is read by a
    // correlated subquery anchored on the package row, so a package LACKING a
    // component matches an empty argument. The IFNULLs make a missing row '' rather
    // than a null QString; a null argument already compares equal to '' in Qt.
    //
    // Compared in C++, not SQL, as in findPackageByNameStatic: SQLite's LOWER()
    // folds ASCII only, so "Café" would be a distinct identity here while the name
    // gate calls it a duplicate. An inventory is tens of rows.
    //
    // Both sides are trimmed to agree with ShotHistoryStorage::grinderModelMatchSql,
    // which folds case AND whitespace: two matchers disagreeing about "is this the
    // same grinder?" lets a fork detach dial history (#1713). Puck prep stays an
    // exact compare of canonical strings.
    const auto sameToken = [](const QString& a, const QString& b) {
        return a.trimmed().compare(b.trimmed(), Qt::CaseInsensitive) == 0;
    };
    // The compare is exact, so canonicalize the argument like the stored value.
    const QString puckWanted = PuckPrep::recanonical(puckPrep);

    QSqlQuery query(db);
    query.prepare("SELECT p.id, "
                  "IFNULL((SELECT g.brand FROM equipment_items g "
                  "  WHERE g.package_id = p.id AND g.kind = 'grinder' ORDER BY g.id LIMIT 1),''), "
                  "IFNULL((SELECT g.model FROM equipment_items g "
                  "  WHERE g.package_id = p.id AND g.kind = 'grinder' ORDER BY g.id LIMIT 1),''), "
                  "IFNULL((SELECT json_extract(g.attrs,'$.burrs') FROM equipment_items g "
                  "  WHERE g.package_id = p.id AND g.kind = 'grinder' ORDER BY g.id LIMIT 1),''), "
                  "IFNULL((SELECT b.brand FROM equipment_items b "
                  "  WHERE b.package_id = p.id AND b.kind = 'basket' ORDER BY b.id LIMIT 1),''), "
                  "IFNULL((SELECT b.model FROM equipment_items b "
                  "  WHERE b.package_id = p.id AND b.kind = 'basket' ORDER BY b.id LIMIT 1),''), "
                  "IFNULL((SELECT pp.model FROM equipment_items pp "
                  "  WHERE pp.package_id = p.id AND pp.kind = 'puckprep' ORDER BY pp.id LIMIT 1),'') "
                  "FROM equipment_packages p "
                  // Archived (removed, not forked) packages count when asked, and an
                  // in-inventory match always wins over one.
                  + QString(includeArchived
                        ? "WHERE (p.in_inventory = 1 OR p.superseded_by IS NULL) AND p.id != :exclude "
                          "ORDER BY p.in_inventory DESC, p.id"
                        : "WHERE p.in_inventory = 1 AND p.id != :exclude ORDER BY p.id"));
    query.bindValue(":exclude", excludeId);
    if (!query.exec())
        return 0;
    while (query.next()) {
        if (sameToken(query.value(1).toString(), brand)
            && sameToken(query.value(2).toString(), model)
            && sameToken(query.value(3).toString(), burrs)
            && sameToken(query.value(4).toString(), basketBrand)
            && sameToken(query.value(5).toString(), basketModel)
            && query.value(6).toString() == puckWanted)
        {
            if (lookupOk) *lookupOk = true;
            return query.value(0).toLongLong();
        }
    }
    if (lookupOk) *lookupOk = !query.lastError().isValid();
    return 0;
}

qint64 EquipmentStorage::findPackageByNameStatic(QSqlDatabase& db, const QString& name, qint64 excludeId, bool* lookupOk)
{
    if (lookupOk) *lookupOk = false;
    const QString target = name.trimmed();
    if (target.isEmpty()) {
        if (lookupOk) *lookupOk = true;
        return 0;  // A blank name is derived from brand+model and never collides.
    }
    // Compared in C++, NOT in SQL: SQLite's LOWER() folds ASCII only, so
    // "Café"/"CAFÉ" would compare unequal here while the QML gate's JS
    // toLowerCase() (full Unicode) calls them equal. An inventory is tens of rows.
    QSqlQuery query(db);
    query.prepare("SELECT id, IFNULL(name,'') FROM equipment_packages "
                  "WHERE in_inventory = 1 AND id != :exclude ORDER BY id");
    query.bindValue(":exclude", excludeId);
    if (!query.exec())
        return 0;
    while (query.next()) {
        if (QString::compare(query.value(1).toString().trimmed(), target, Qt::CaseInsensitive) == 0) {
            if (lookupOk) *lookupOk = true;
            return query.value(0).toLongLong();
        }
    }
    if (lookupOk) *lookupOk = !query.lastError().isValid();
    return 0;
}

EquipmentMergeResult EquipmentStorage::mergePackagesStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId)
{
    EquipmentMergeResult probe = validateMergeStatic(db, sourceId, targetId);
    if (!probe.error.isEmpty())
        return probe;

    DbWriteTxn txn = DbWriteTxn::begin(db, "equipment package merge");
    if (!txn.ok()) {
        EQUIP_WARN_STDERR("Merge",
                          QString("merge of %1 into %2 could not start a transaction - nothing moved")
                              .arg(sourceId)
                              .arg(targetId));
        probe.error = QStringLiteral("sqlFailed");
        return probe;
    }
    EquipmentMergeResult result = mergePackagesUnlockedStatic(db, sourceId, targetId);
    if (!result.ok)
        return result;   // guard rolls back
    if (!txn.commit()) {
        EQUIP_WARN_STDERR("Merge", QString("merge commit failed: %1").arg(txn.commitError()));
        return EquipmentMergeResult{false, 0, 0, QStringLiteral("sqlFailed")};
    }
    EQUIP_INFO_STDERR("Merge",
                      QString("package %1 folded into %2 and deleted - %3 shots, %4 recipes moved")
                          .arg(sourceId)
                          .arg(targetId)
                          .arg(result.shotsMoved)
                          .arg(result.recipesMoved));
    return result;
}

EquipmentMergeResult EquipmentStorage::validateMergeStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId)
{
    EquipmentMergeResult result;
    if (sourceId == targetId || sourceId <= 0 || targetId <= 0) {
        result.error = QStringLiteral("samePackage");
        return result;
    }
    if (!loadPackageStatic(db, sourceId).isValid()) {
        result.error = QStringLiteral("sourceNotFound");
        return result;
    }
    if (!loadPackageStatic(db, targetId).isValid())
        result.error = QStringLiteral("targetNotFound");
    return result;
}

EquipmentMergeResult EquipmentStorage::mergePackagesUnlockedStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId)
{
    EquipmentMergeResult result = validateMergeStatic(db, sourceId, targetId);
    if (!result.error.isEmpty())
        return result;

    // Every table carrying equipment_id lives in this one database (RecipeStorage
    // opens the shot history file); missing one leaves a row pointing at the
    // package deleted below.
    //
    // A table that does not exist yet is skipped: each storage class creates its
    // own on first initialize, so a merge can run before RecipeStorage has (and the
    // equipment tests create only what they exercise). It has no rows to repoint.
    const QStringList presentTables = db.tables();
    auto repoint = [&](const char* table, qint64* moved) -> bool {
        if (!presentTables.contains(QLatin1String(table)))
            return true;
        QSqlQuery q(db);
        q.prepare(QString("UPDATE %1 SET equipment_id = :to WHERE equipment_id = :from")
                      .arg(QLatin1String(table)));
        q.bindValue(":to", targetId);
        q.bindValue(":from", sourceId);
        if (!q.exec()) {
            EQUIP_WARN_STDERR("Merge",
                              QString("merge repoint failed on %1 : %2")
                                  .arg(table)
                                  .arg(q.lastError().text()));
            return false;
        }
        *moved = q.numRowsAffected() > 0 ? q.numRowsAffected() : 0;
        return true;
    };
    if (!repoint("shots", &result.shotsMoved)
        || !repoint("recipes", &result.recipesMoved)) {
        result.error = QStringLiteral("sqlFailed");
        return result;
    }

    // Lineage: anything superseded BY the source is now superseded by the target.
    // The target itself is excluded — it may be the very package that superseded
    // the source (undoing a fork is the common case), and rewriting that row here
    // would point the survivor at itself.
    QSqlQuery lineage(db);
    lineage.prepare("UPDATE equipment_packages SET superseded_by = :to, "
                    "updated_at = strftime('%s','now') "
                    "WHERE superseded_by = :from AND id != :to");
    lineage.bindValue(":to", targetId);
    lineage.bindValue(":from", sourceId);
    if (!lineage.exec()) {
        EQUIP_WARN_STDERR("Merge",
                          QString("merge lineage re-point failed: %1")
                              .arg(lineage.lastError().text()));
        result.error = QStringLiteral("sqlFailed");
        return result;
    }

    // The survivor holds the history, so it has to be selectable: clear any
    // supersession pointing at the package about to be deleted, and un-retire it.
    //
    // Un-retire ONLY when nothing else supersedes it. A target retired by a THIRD
    // package (A retired into B, B into C, then A folded into B) is still retired;
    // reviving it would put a duplicate carrying its successor's name in the
    // inventory, where loadInventoryStatic and findPackageByGrinderIdentityStatic
    // (both keyed on in_inventory) treat it as live gear and a merge target.
    QSqlQuery revive(db);
    revive.prepare("UPDATE equipment_packages SET "
                   "in_inventory = CASE WHEN superseded_by IS NULL OR superseded_by = :from "
                   "                    THEN 1 ELSE in_inventory END, "
                   "superseded_by = CASE WHEN superseded_by = :from THEN NULL ELSE superseded_by END, "
                   "updated_at = strftime('%s','now') WHERE id = :to");
    revive.bindValue(":from", sourceId);
    revive.bindValue(":to", targetId);
    if (!revive.exec()) {
        EQUIP_WARN_STDERR("Merge",
                          QString("merge target revive failed: %1")
                              .arg(revive.lastError().text()));
        result.error = QStringLiteral("sqlFailed");
        return result;
    }

    // The source's shots now belong to the target, so its calibration anchors are
    // valid there: fill each side the target has unset, keep the target's own.
    if (hasCalibrationColumns(db)) {
        QSqlQuery anchors(db);
        anchors.prepare("UPDATE equipment_packages SET "
                        "calib_fine_shot_id = COALESCE(calib_fine_shot_id, "
                        "  (SELECT calib_fine_shot_id FROM equipment_packages WHERE id = :from)), "
                        "calib_coarse_shot_id = COALESCE(calib_coarse_shot_id, "
                        "  (SELECT calib_coarse_shot_id FROM equipment_packages WHERE id = :from)) "
                        "WHERE id = :to");
        anchors.bindValue(":from", sourceId);
        anchors.bindValue(":to", targetId);
        if (!anchors.exec()) {
            EQUIP_WARN_STDERR("Merge",
                              QString("merge calibration-anchor carry failed: %1")
                                  .arg(anchors.lastError().text()));
            result.error = QStringLiteral("sqlFailed");
            return result;
        }
    }

    QSqlQuery delItems(db);
    delItems.prepare("DELETE FROM equipment_items WHERE package_id = :id");
    delItems.bindValue(":id", sourceId);
    QSqlQuery delPkg(db);
    delPkg.prepare("DELETE FROM equipment_packages WHERE id = :id");
    delPkg.bindValue(":id", sourceId);
    if (!delItems.exec() || !delPkg.exec()) {
        EQUIP_WARN_STDERR("Merge",
                          QString("merge source delete failed: %1")
                              .arg(delPkg.lastError().text()));
        result.error = QStringLiteral("sqlFailed");
        return result;
    }
    result.ok = true;
    // DEBUG, and worded as staged: this writes inside the caller's transaction and
    // has committed nothing. The outcome line belongs to whoever commits
    // (mergePackagesStatic).
    EQUIP_LOG_STDERR("Merge",
                     QString("staged fold of package %1 into %2 - %3 shots, %4 recipes")
                         .arg(sourceId)
                         .arg(targetId)
                         .arg(result.shotsMoved)
                         .arg(result.recipesMoved));
    return result;
}

bool EquipmentStorage::isEnrichmentOf(const PackageIdentity& before, const PackageIdentity& after)
{
    // toCaseFolded, not toLower: they are DIFFERENT Unicode tables (CaseFold vs
    // LowerCase, qtbase/src/corelib/text/qstring.cpp:7211 and :7194) and only the
    // former matches Qt::CaseInsensitive, which is what
    // findPackageByGrinderIdentityStatic compares with. They disagree on e.g. Greek
    // final sigma.
    const auto norm = [](const QString& s) { return s.trimmed().toCaseFolded(); };
    const auto filledIn = [&norm](const QString& b, const QString& a) {
        return norm(b).isEmpty() || norm(b) == norm(a);
    };

    // "No grinder" is a real, matchable value (a tea setup). Its shots were pulled
    // with nothing ground: calling a new grinder enrichment would make them report
    // a grinder that never touched them.
    const bool gainingAGrinder = !before.hasGrinder
        && !(after.grinderBrand.trimmed().isEmpty()
             && after.grinderModel.trimmed().isEmpty()
             && after.burrs.trimmed().isEmpty());
    if (gainingAGrinder)
        return false;

    // The absence of a BASKET or a puck prep is not the same kind of absence: no
    // espresso is pulled without a basket, so an unrecorded one is a basket nobody
    // wrote down, exactly like unrecorded burrs. Tea genuinely has no grinder.
    return filledIn(before.grinderBrand, after.grinderBrand)
        && filledIn(before.grinderModel, after.grinderModel)
        && filledIn(before.burrs, after.burrs)
        && filledIn(before.basketBrand, after.basketBrand)
        && filledIn(before.basketModel, after.basketModel)
        && (before.puckPrep.isEmpty() || before.puckPrep == after.puckPrep);  // both canonical
}

qint64 EquipmentStorage::supersedeOrEditStatic(QSqlDatabase& db, qint64 packageId,
                                               const QString& brand, const QString& model,
                                               const QString& burrs,
                                               const QString& basketBrand, const QString& basketModel,
                                               const QString& puckPrep,
                                               bool transactionAlreadyOpen)
{
    const EquipmentItem cur = loadGrinderItemStatic(db, packageId);
    const EquipmentItem curBasket = loadBasketItemStatic(db, packageId);
    const EquipmentItem curPuck = loadPuckPrepItemStatic(db, packageId);

    // An unsorted/non-canonical arg would otherwise read as a change and spuriously
    // fork.
    const QString puck = PuckPrep::recanonical(puckPrep);

    auto norm = [](const QString& s) { return s.trimmed().toLower(); };
    const bool unchanged = norm(cur.brand) == norm(brand)
        && norm(cur.model) == norm(model)
        && norm(cur.burrs) == norm(burrs)
        && norm(curBasket.brand) == norm(basketBrand)
        && norm(curBasket.model) == norm(basketModel)
        && curPuck.model == puck;  // both canonical
    if (unchanged)
        return packageId;

    // ENRICHMENT (isEnrichmentOf): every component that differs went from EMPTY to
    // a value. The user is RECORDING gear the package always had, not swapping it,
    // so it must not fork. Forking here was #1713: adding "Lebrew Sweet" to a
    // long-used Eureka retired the package the whole shot history hangs off. A
    // genuine burr swap still forks, as long as the old burrs were named.
    PackageIdentity before;
    before.hasGrinder   = cur.isValid();
    before.grinderBrand = cur.brand;
    before.grinderModel = cur.model;
    before.burrs        = cur.burrs;
    before.basketBrand  = curBasket.brand;
    before.basketModel  = curBasket.model;
    before.puckPrep     = curPuck.model;

    PackageIdentity after;
    // Clearing all three grinder fields deletes the row (updateGrinderItemStatic),
    // so the post-edit package really is grinder-less. isEnrichmentOf reads only
    // before.hasGrinder today; this matters once a "losing a grinder" term exists.
    after.hasGrinder   = !(brand.trimmed().isEmpty() && model.trimmed().isEmpty()
                           && burrs.trimmed().isEmpty());
    after.grinderBrand = brand;
    after.grinderModel = model;
    after.burrs        = burrs;
    after.basketBrand  = basketBrand;
    after.basketModel  = basketModel;
    after.puckPrep     = puck;   // canonical

    const bool enrichment = isEnrichmentOf(before, after);

    auto shotCount = [&]() -> qint64 {
        QSqlQuery q(db);
        q.prepare("SELECT COUNT(*) FROM shots WHERE equipment_id = :id");
        q.bindValue(":id", packageId);
        return (q.exec() && q.next()) ? q.value(0).toLongLong() : 0;
    };
    // Recipes are live references and follow the package; shots are
    // history and stay put. A table not created yet has no rows (see
    // mergePackagesUnlockedStatic for why skipping it is legitimate).
    const QStringList presentTables = db.tables();
    auto repointLiveRefs = [&](qint64 from, qint64 to) -> bool {
        if (!presentTables.contains(QStringLiteral("recipes")))
            return true;
        QSqlQuery q(db);
        q.prepare("UPDATE recipes SET equipment_id = :to WHERE equipment_id = :from");
        q.bindValue(":to", to);
        q.bindValue(":from", from);
        if (!q.exec()) {
            EQUIP_WARN_STDERR("Identity", QString("repoint recipes failed: %1").arg(q.lastError().text()));
            return false;
        }
        return true;
    };
    auto softDelete = [&](qint64 id, qint64 supersededBy) -> bool {
        QSqlQuery q(db);
        q.prepare("UPDATE equipment_packages SET in_inventory = 0, superseded_by = :by, "
                  "updated_at = strftime('%s','now') WHERE id = :id");
        q.bindValue(":by", supersededBy > 0 ? QVariant(supersededBy) : QVariant());
        q.bindValue(":id", id);
        if (!q.exec()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("soft-delete failed: %1")
                                  .arg(q.lastError().text()));
            return false;
        }
        return true;
    };

    // The whole identity edit must be atomic — a partial commit could repoint
    // recipes without retiring the old package (a duplicate live package).
    //
    // Failure returns -1, NOT packageId: packageId is also what a successful
    // edit-in-place returns, and callers only have `> 0` to test.
    //
    // Reads (findPackageByGrinderIdentityStatic) before it writes, so it takes
    // the write lock up front — see DbWriteTxn.
    std::unique_ptr<DbWriteTxn> ownedTransaction;
    if (!transactionAlreadyOpen) {
        ownedTransaction = std::make_unique<DbWriteTxn>(
            DbWriteTxn::begin(db, "equipment identity edit"));
        if (!ownedTransaction->ok()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("identity edit for package %1 could not start a transaction - leaving the package unchanged")
                                  .arg(packageId));
            return -1;
        }
    }
    // A preconditioned HTTP edit supplies an outer transaction so its snapshot
    // check, identity fork and remaining fields commit together; the caller then
    // owns rollback and commit.
    auto done = [&](qint64 result) -> qint64 {
        if (ownedTransaction && !ownedTransaction->commit()) {
            EQUIP_WARN_STDERR("Identity",
                              QString("identity edit commit failed for package %1 - %2")
                                  .arg(packageId)
                                  .arg(ownedTransaction->commitError()));
            return -1;
        }
        return result;
    };

    // Merge: another package already has this exact full identity. An archived one
    // counts and comes back to inventory, so an edit never duplicates archived gear.
    const qint64 mergeTarget = findPackageByGrinderIdentityStatic(db, brand, model, burrs, packageId,
                                                                  basketBrand, basketModel, puck,
                                                                  /*includeArchived*/ true);
    if (mergeTarget > 0) {
        if (!loadPackageStatic(db, mergeTarget).inInventory
            && !restorePackageStatic(db, mergeTarget))
            return -1;
        if (!repointLiveRefs(packageId, mergeTarget))
            return -1;
        if (shotCount() == 0) {
            // Inherit the lineage before the row goes: an older package superseded
            // BY this one would otherwise point at a deleted id.
            // requestDeletePackageWithCompletion refuses for this reason; here the
            // merge target is the natural successor, so re-point rather than refuse.
            QSqlQuery lineage(db);
            lineage.prepare("UPDATE equipment_packages SET superseded_by = :target, "
                            "updated_at = strftime('%s','now') WHERE superseded_by = :source");
            lineage.bindValue(":target", mergeTarget);
            lineage.bindValue(":source", packageId);
            if (!lineage.exec()) {
                EQUIP_WARN_STDERR("Identity",
                                  QString("lineage re-point failed for package %1 - %2")
                                      .arg(packageId)
                                      .arg(lineage.lastError().text()));
                return -1;
            }
            QSqlQuery di(db);
            di.prepare("DELETE FROM equipment_items WHERE package_id = :id");
            di.bindValue(":id", packageId);
            if (!di.exec()) return -1;
            QSqlQuery dp(db);
            dp.prepare("DELETE FROM equipment_packages WHERE id = :id");
            dp.bindValue(":id", packageId);
            if (!dp.exec()) return -1;
        } else if (!softDelete(packageId, mergeTarget)) {
            return -1;
        }
        const qint64 mergedId = done(mergeTarget);
        if (mergedId > 0 && ownedTransaction)
            EQUIP_INFO_STDERR("Identity",
                              QString("package %1 edit matched existing package %2 - merged into it")
                                  .arg(packageId)
                                  .arg(mergeTarget));
        return mergedId;
    }

    // Edit in place: an unused package (nothing to preserve), or an enrichment on
    // a used one (the shots keep pointing at the same package, which is the
    // point — their grinder simply gains the detail it always had).
    if (enrichment || shotCount() == 0) {
        if (!updateGrinderItemStatic(db, packageId, brand, model, burrs))
            return -1;
        if (!setBasketItemStatic(db, packageId, basketBrand, basketModel))
            return -1;
        if (!setPuckPrepItemStatic(db, packageId, puck))
            return -1;
        // Logged only once the commit has landed (done() returns -1 on a failed
        // one; see LOGGING.md), and naming which reason applied: that is the
        // question when a user asks why their grinder did not become a new one.
        const qint64 editedId = done(packageId);
        if (editedId > 0 && ownedTransaction)
            EQUIP_INFO_STDERR("Identity",
                              QString("package %1 edit applied in place (%2)")
                                  .arg(packageId)
                                  .arg(enrichment ? QStringLiteral("enrichment - filled in a component that was empty")
                                                  : QStringLiteral("package has no shots")));
        return editedId;
    }

    const EquipmentPackage old = loadPackageStatic(db, packageId);
    EquipmentPackage np;
    np.name = old.name;
    np.lastGrindSetting = old.lastGrindSetting;
    np.lastRpm = old.lastRpm;
    np.lastUsedEpoch = QDateTime::currentSecsSinceEpoch();
    const qint64 newId = createPackageWithGrinderStatic(db, np, brand, model, burrs,
                                                        basketBrand, basketModel, puck);
    if (newId <= 0)
        return -1;
    if (!repointLiveRefs(packageId, newId))
        return -1;
    if (!softDelete(packageId, newId))
        return -1;
    // The fork is the event that detaches history — grinder calibration matches on
    // model AND burrs, dial-in grouping keys on equipment_id — so it is logged at
    // INFO with both ids and what changed: "the app thinks I have a new grinder"
    // (#1713) is then one [Equipment] search in a submitted log.
    const qint64 forkedId = done(newId);
    if (forkedId > 0 && ownedTransaction) {
        // ONE multi-arg call, not a chain: chained .arg() also substitutes into
        // text a previous .arg() inserted, so a user-typed burrs value containing
        // "%7" would capture the model. The multi-arg overload replaces from the
        // original template in one pass (and takes only QStrings).
        EQUIP_INFO_STDERR("Identity",
                          QString("package %1 identity CHANGED - forked to package %2 "
                                  "(grinder \"%3 %4\" burrs \"%5\" -> \"%6 %7\" burrs \"%8\"); "
                                  "earlier shots stay on %1")
                              .arg(QString::number(packageId), QString::number(newId),
                                   cur.brand, cur.model, cur.burrs,
                                   brand, model, burrs));
    }
    return forkedId;
}

bool EquipmentStorage::deriveRpmCapable(const QString& brand, const QString& model)
{
    const GrinderAliases::GrinderEntry* entry = GrinderAliases::findEntry(brand, model);
    return entry ? entry->variableRpm : true;
}

bool EquipmentStorage::importEquipmentStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb, bool merge,
                                             QHash<qint64, qint64>& outIdMap)
{
    if (!merge) {
        // Items before packages: no FK cascade on these tables.
        QSqlQuery clr(destDb);
        if (!clr.exec("DELETE FROM equipment_items") || !clr.exec("DELETE FROM equipment_packages")) {
            EQUIP_WARN_STDERR("Import",
                              QString("failed to clear equipment for replace import: %1")
                                  .arg(clr.lastError().text()));
            return false;
        }
    }

    QSqlQuery srcPkgs(srcDb);
    if (!srcPkgs.exec(QString("SELECT %1 FROM equipment_packages").arg(packageColumnList()))) {
        EQUIP_WARN_STDERR("Import",
                          QString("failed to query source packages: %1")
                              .arg(srcPkgs.lastError().text()));
        return false;
    }
    QVector<EquipmentPackage> pkgs;
    while (srcPkgs.next())
        pkgs << packageFromQueryRow(srcPkgs);

    // superseded_by is a package->package pointer; remap it only after every
    // package has a dest id. Only packages we actually insert can carry a
    // lineage pointer (a merged-into existing package keeps its own).
    QHash<qint64, qint64> srcSupersededBy;       // srcId -> src superseded target
    QSet<qint64> newlyInsertedSrcIds;

    for (const EquipmentPackage& srcPkg : pkgs) {
        if (srcPkg.supersededBy > 0)
            srcSupersededBy.insert(srcPkg.id, srcPkg.supersededBy);

        EquipmentItem srcGrinder;
        {
            QSqlQuery gi(srcDb);
            gi.prepare(QString("SELECT %1 FROM equipment_items "
                               "WHERE package_id = :id AND kind = 'grinder' LIMIT 1").arg(kItemColumns));
            gi.bindValue(":id", srcPkg.id);
            if (gi.exec() && gi.next())
                srcGrinder = grinderItemFromQueryRow(gi);
        }
        EquipmentItem srcBasket = loadBasketItemStatic(srcDb, srcPkg.id);
        EquipmentItem srcPuck = loadPuckPrepItemStatic(srcDb, srcPkg.id);

        // Superseded (historical) packages always import as new rows so their
        // shots keep a distinct lineage.
        qint64 destId = -1;
        if (merge && srcPkg.inInventory
            && !(srcGrinder.brand.isEmpty() && srcGrinder.model.isEmpty())) {
            const qint64 existing = findPackageByGrinderIdentityStatic(
                destDb, srcGrinder.brand, srcGrinder.model, srcGrinder.burrs, 0,
                srcBasket.brand, srcBasket.model, srcPuck.model);
            if (existing > 0)
                destId = existing;
        }

        if (destId < 0) {
            EquipmentPackage destPkg = srcPkg;
            destPkg.id = 0;            // new autoincrement id (id is non-writable)
            destPkg.supersededBy = 0;  // remapped in the second pass (non-writable)
            destId = insertPackageStatic(destDb, destPkg);
            if (destId < 0)
                return false;
            // Copy the package's items (the loop is kind-agnostic). A failed items
            // SELECT is fatal: the package row already exists, and skipping its
            // items leaves the blank-grinder package createPackageWithGrinderStatic
            // deletes to avoid. Fail so the caller rolls back the import.
            QSqlQuery srcItems(srcDb);
            srcItems.prepare(QString("SELECT %1 FROM equipment_items WHERE package_id = :id").arg(kItemColumns));
            srcItems.bindValue(":id", srcPkg.id);
            if (!srcItems.exec()) {
                EQUIP_WARN_STDERR("Import",
                                  QString("import items query failed for package %1 : %2")
                                      .arg(srcPkg.id)
                                      .arg(srcItems.lastError().text()));
                return false;
            }
            while (srcItems.next()) {
                EquipmentItem item = grinderItemFromQueryRow(srcItems);
                item.packageId = destId;
                if (insertItemStatic(destDb, item) <= 0)
                    return false;
            }
            newlyInsertedSrcIds.insert(srcPkg.id);
        }
        outIdMap.insert(srcPkg.id, destId);
    }

    // Second pass: remap superseded_by through the id map. A src target absent
    // from the map (its package merged into an existing one) clears the pointer.
    for (auto it = srcSupersededBy.constBegin(); it != srcSupersededBy.constEnd(); ++it) {
        if (!newlyInsertedSrcIds.contains(it.key()))
            continue;
        const qint64 destId = outIdMap.value(it.key(), 0);
        if (destId <= 0)
            continue;
        const qint64 destTarget = outIdMap.value(it.value(), 0);
        QSqlQuery upd(destDb);
        upd.prepare("UPDATE equipment_packages SET superseded_by = :by WHERE id = :id");
        upd.bindValue(":by", destTarget > 0 ? QVariant(destTarget) : QVariant());
        upd.bindValue(":id", destId);
        if (!upd.exec()) {
            // A dropped lineage pointer renders a forked-from package as
            // "retired" instead of "older", so fail and let the caller roll back.
            EQUIP_WARN_STDERR("Import",
                              QString("import superseded_by remap failed for package %1 -> target %2 : %3")
                                  .arg(destId)
                                  .arg(destTarget)
                                  .arg(upd.lastError().text()));
            return false;
        }
    }

    const qsizetype merged = outIdMap.size() - newlyInsertedSrcIds.size();
    EQUIP_INFO_STDERR("Import",
                      QString("equipment import - %1 packages imported, %2 merged into existing, %3 superseded_by pointers remapped")
                          .arg(newlyInsertedSrcIds.size())
                          .arg(merged)
                          .arg(srcSupersededBy.size()));
    return true;
}

// ---------------------------------------------------------------------------
// Calibration anchors (add-grinder-ugs-calibration)
// ---------------------------------------------------------------------------

CalibrationAnchors EquipmentStorage::loadCalibrationAnchorsStatic(QSqlDatabase& db, qint64 packageId)
{
    CalibrationAnchors anchors;
    if (packageId <= 0)
        return anchors;
    QSqlQuery q(db);
    q.prepare("SELECT calib_fine_shot_id, calib_coarse_shot_id FROM equipment_packages WHERE id = :id");
    q.bindValue(":id", packageId);
    if (q.exec() && q.next()) {
        anchors.fineShotId = q.value(0).toLongLong();
        anchors.coarseShotId = q.value(1).toLongLong();
    }
    return anchors;
}

bool EquipmentStorage::setCalibrationAnchorStatic(QSqlDatabase& db, qint64 packageId,
                                                  const QString& side, qint64 shotId)
{
    const char* column = anchorColumn(side);
    if (!column || packageId <= 0)
        return false;
    QSqlQuery q(db);
    q.prepare(QString("UPDATE equipment_packages SET %1 = :shot, updated_at = strftime('%s','now') "
                      "WHERE id = :id").arg(QLatin1String(column)));
    q.bindValue(":shot", shotId > 0 ? QVariant(shotId) : QVariant());
    q.bindValue(":id", packageId);
    if (!q.exec()) {
        EQUIP_WARN_STDERR("GrindCalibration",
                          QString("set %1 anchor on package %2 failed: %3")
                              .arg(side).arg(packageId).arg(q.lastError().text()));
        return false;
    }
    return q.numRowsAffected() > 0;
}

bool EquipmentStorage::importCalibrationAnchorsStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb,
                                                      const QHash<qint64, qint64>& packageIdMap,
                                                      const QHash<qint64, qint64>& shotIdMap)
{
    if (!hasCalibrationColumns(srcDb) || !hasCalibrationColumns(destDb))
        return true;
    QSqlQuery src(srcDb);
    if (!src.exec("SELECT id, calib_fine_shot_id, calib_coarse_shot_id FROM equipment_packages "
                  "WHERE calib_fine_shot_id IS NOT NULL OR calib_coarse_shot_id IS NOT NULL")) {
        EQUIP_WARN_STDERR("Import",
                          QString("failed to read source calibration anchors: %1")
                              .arg(src.lastError().text()));
        return false;
    }
    int carried = 0;
    while (src.next()) {
        const qint64 destPkg = packageIdMap.value(src.value(0).toLongLong(), 0);
        if (destPkg <= 0)
            continue;
        // `IS NULL` keeps an anchor the destination already has.
        for (int i = 0; i < 2; ++i) {
            const qint64 destShot = shotIdMap.value(src.value(1 + i).toLongLong(), 0);
            if (destShot <= 0)
                continue;
            const char* column = i == 0 ? "calib_fine_shot_id" : "calib_coarse_shot_id";
            QSqlQuery upd(destDb);
            upd.prepare(QString("UPDATE equipment_packages SET %1 = :shot WHERE id = :id AND %1 IS NULL")
                            .arg(QLatin1String(column)));
            upd.bindValue(":shot", destShot);
            upd.bindValue(":id", destPkg);
            if (!upd.exec()) {
                EQUIP_WARN_STDERR("Import",
                                  QString("calibration anchor remap failed for package %1: %2")
                                      .arg(destPkg).arg(upd.lastError().text()));
                return false;
            }
            carried += upd.numRowsAffected() > 0 ? 1 : 0;
        }
    }
    EQUIP_INFO_STDERR("Import", QString("equipment import - %1 calibration anchors carried").arg(carried));
    return true;
}
