#pragma once

#include <QObject>
#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include <QtQmlIntegration/qqmlintegration.h>
class QSqlDatabase;
class QSqlQuery;
class SerialDbWorker;

// Kinds: "grinder", "basket" (add-basket-equipment), "puckprep"
// (add-puckprep-equipment). A new kind is new rows with their own `attrs`, no schema
// migration (add-equipment-packages). A grinder's attrs = { "burrs": "..." };
// `rpmCapable` is never stored but re-derived from the grinder registry on every
// read (grinderItemFromQueryRow). A basket has NO attrs: every spec is derived from
// BasketAliases at read time. A puckprep item stores PuckPrep::canonical in `model`
// (core/puckprep.h).
struct EquipmentItem {
    qint64 id = 0;
    qint64 packageId = 0;
    QString kind = QStringLiteral("grinder");
    QString brand;
    QString model;

    // Grinder only.
    QString burrs;
    bool rpmCapable = false;

    bool isValid() const { return id > 0; }
    QString attrsJson() const;
    void setAttrsFromJson(const QString& json);
};

// Selected by dye/activeEquipmentId, snapshotted in shots.equipment_id. At most one
// grinder, OPTIONAL since add-recipe-wizard-tea (a basket-only tea setup). Switching
// to a package applies its last dial to dye/grinderSetting and dye/grinderRpm.
struct EquipmentPackage {
    qint64 id = 0;

    QString name;            // optional; UI falls back to "{brand} {model}"
    bool inInventory = true; // soft-delete: removed packages keep their row

    QString lastGrindSetting;
    qint64 lastRpm = 0;      // 0 = unset

    qint64 lastUsedEpoch = 0; // MRU ordering (bumped on selection / shot save)

    // Copy-on-write lineage: a forked-from package is soft-deleted and points here
    // at the fork's id. 0 = not superseded.
    qint64 supersededBy = 0;

    bool isValid() const { return id > 0; }
    QVariantMap toVariantMap() const;
    static EquipmentPackage fromVariantMap(const QVariantMap& map);
};

// Grind-calibration anchors (add-grinder-ugs-calibration), 0 = unset. Deliberately
// not EquipmentPackage members, so
// an insert, a copy-on-write fork or the generic field update can never copy or
// set them — only the dedicated helpers below write these columns.
struct CalibrationAnchors {
    qint64 fineShotId = 0;
    qint64 coarseShotId = 0;
};

// shotCount is a per-query aggregate, not a package field; it drives the card's
// delete-vs-remove action like InventoryBag. An absent basket or puck prep is an
// invalid item (id == 0).
struct EquipmentPackageView {
    EquipmentPackage package;
    EquipmentItem grinder;
    EquipmentItem basket;
    EquipmentItem puckPrep;
    qint64 shotCount = 0;
    QVariantMap toVariantMap() const;
};

// The six identity components an edit can enrich. See
// EquipmentStorage::isEnrichmentOf.
//
// `hasGrinder` is the presence of a grinder ROW: giving a grinder-less package one
// is a real identity change, while a grinder row with blank fields is missing
// data. The loaders return a default-constructed item either way.
struct PackageIdentity {
    bool hasGrinder = false;
    QString grinderBrand;
    QString grinderModel;
    QString burrs;
    QString basketBrand;
    QString basketModel;
    QString puckPrep;   // canonical flag string
};

// `error` is a stable token so every caller words the refusal itself rather than
// parsing prose.
struct EquipmentMergeResult {
    bool ok = false;
    qint64 shotsMoved = 0;
    qint64 recipesMoved = 0;
    QString error;  // "", "samePackage", "sourceNotFound", "targetNotFound", "sqlFailed"
};

// Tables created by ShotHistoryStorage migration 22. The *Static helpers are
// synchronous on a caller-provided connection, shared with the migration, device
// import and tests.
class EquipmentStorage : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("EquipmentStorage is created in C++ and reached via MainController")

    // PuckPrep::flagLabels(): [{key, labelKey, label}] in display order.
    Q_PROPERTY(QVariantList puckPrepFlags READ puckPrepFlags CONSTANT)

public:
    using InventoryCompletion = std::function<void(bool success, const QVariantList& packages,
                                                   const QString& failureReason)>;
    using PackageReadCompletion = std::function<void(qint64 packageId, bool success,
                                                     const QVariantMap& package,
                                                     const QString& failureReason)>;
    using PackageUpdateCompletion =
        std::function<void(qint64 requestedId, qint64 resultingId, bool success,
                           const QString& failureReason)>;
    using PackageCreateCompletion = std::function<void(qint64 packageId,
                                                       const QVariantMap& package)>;
    using PackageDeleteCompletion = std::function<void(qint64 packageId, bool success)>;

    explicit EquipmentStorage(QObject* parent = nullptr);
    ~EquipmentStorage();

    void initialize(const QString& dbPath);
    QString databasePath() const { return m_dbPath; }
    static QVariantList puckPrepFlags();

    // True when no background work is queued, running, or waiting to deliver
    // its result; see ShotHistoryStorage::isDbWorkIdle().
    bool isDbWorkIdle() const;

    void requestInventoryWithCompletion(QObject* context, InventoryCompletion completion);
    Q_INVOKABLE void requestPackage(qint64 packageId);         // packageReady()
    void requestPackageWithCompletion(qint64 packageId, QObject* context,
                                      PackageReadCompletion completion);
    // Archived = removed by the user (inInventory 0, no supersededBy); forks are not listed.
    void requestArchivedWithCompletion(QObject* context, InventoryCompletion completion);

    // For a writer that bypasses the async methods on its own connection (the shot
    // page's combined save). GUI thread, after the write commits.
    void notifyPackagesChangedExternally() { emit packagesChanged(); }

    // Async writes — all emit packagesChanged() on success.
    // The map carries package fields plus grinder identity (brand/model/burrs);
    // rpmCapable is derived from the registry, not taken from the map.
    void requestCreatePackageWithCompletion(const QVariantMap& package, QObject* context,
                                            PackageCreateCompletion completion);
    Q_INVOKABLE void requestUpdatePackage(qint64 packageId, const QVariantMap& fields); // packageUpdated()
    // Terminal status goes only to the completion (SettingsDye uses packageUpdated),
    // but packageSuperseded/packagesChanged still fire so native caches follow.
    void requestUpdatePackageWithCompletion(qint64 packageId, const QVariantMap& fields,
                                            QObject* context,
                                            PackageUpdateCompletion completion,
                                            std::optional<QString> expectedName = std::nullopt,
                                            std::optional<QVariantMap> expectedEditable = std::nullopt);
    // Back into inventory. Refused for a forked package ("notArchived").
    void requestRestorePackageWithCompletion(qint64 packageId, QObject* context,
                                             PackageUpdateCompletion completion);
    // mergePackagesStatic, followed by the app: the completion's id is the survivor.
    void requestMergePackagesWithCompletion(qint64 sourceId, qint64 targetId, QObject* context,
                                            PackageUpdateCompletion completion);
    Q_INVOKABLE void requestTouchLastUsed(qint64 packageId);              // bump MRU (no signal)
    // Deletes only when no shot, recipe or superseded_by references the package;
    // the completion's success is false when references exist.
    void requestDeletePackageWithCompletion(qint64 packageId, QObject* context,
                                            PackageDeleteCompletion completion);

    // --- Synchronous static helpers (caller provides the connection) ---

    static bool ensureTablesStatic(QSqlDatabase& db);

    static qint64 insertPackageStatic(QSqlDatabase& db, const EquipmentPackage& pkg);
    static qint64 insertItemStatic(QSqlDatabase& db, const EquipmentItem& item);
    // Returns the new package id, or -1. pkg is by value: a name is persisted at
    // creation (default "{brand} {model}") so it survives identity edits.
    static qint64 createPackageWithGrinderStatic(QSqlDatabase& db, EquipmentPackage pkg,
                                                 const QString& brand, const QString& model,
                                                 const QString& burrs,
                                                 const QString& basketBrand = QString(),
                                                 const QString& basketModel = QString(),
                                                 const QString& puckPrep = QString());

    // The create rule every surface shares: an in-inventory package with the same
    // full identity is returned instead of duplicated (*reused), and a name another
    // active package holds is refused. Returns the package id, or -1 with
    // *failReason "nameInUse" / "insertFailed"; *view is filled on success.
    static qint64 createPackageStatic(QSqlDatabase& db, const QVariantMap& packageMap,
                                      EquipmentPackageView* view, QString* failReason,
                                      bool* reused = nullptr);
    static EquipmentPackage loadPackageStatic(QSqlDatabase& db, qint64 packageId);
    // The in-inventory package `packageId` lives on as: itself, or the end of its
    // superseded_by chain (an identity edit forks it, or merges it into another).
    // 0 when the chain ends at a removed or missing package.
    static qint64 currentPackageIdStatic(QSqlDatabase& db, qint64 packageId);
    static EquipmentItem loadGrinderItemStatic(QSqlDatabase& db, qint64 packageId);
    // Invalid item (id == 0) when none.
    static EquipmentItem loadBasketItemStatic(QSqlDatabase& db, qint64 packageId);
    // Invalid item (id == 0) when none.
    static EquipmentItem loadPuckPrepItemStatic(QSqlDatabase& db, qint64 packageId);
    // The package with its items. An invalid package when it does not exist.
    static EquipmentPackageView loadPackageViewStatic(QSqlDatabase& db, qint64 packageId);
    static QVector<EquipmentPackageView> loadInventoryStatic(QSqlDatabase& db);
    static QVector<EquipmentPackageView> loadArchivedStatic(QSqlDatabase& db);
    // Return an archived package to inventory; false with *failReason ("notArchived",
    // "sqlFailed") when it does not. No name check: the unique-name rule applies to
    // renames only, and derived names ("Niche Zero") repeat by design.
    static bool restorePackageStatic(QSqlDatabase& db, qint64 packageId,
                                     QString* failReason = nullptr);

    static bool updatePackageFieldsStatic(QSqlDatabase& db, qint64 packageId,
                                          const QVariantMap& fields);
    static QVariantMap editableSnapshotStatic(QSqlDatabase& db, qint64 packageId);
    // Same set-semantics and return contract as setBasketItemStatic.
    static bool updateGrinderItemStatic(QSqlDatabase& db, qint64 packageId,
                                        const QString& brand, const QString& model,
                                        const QString& burrs);
    // Empty brand+model deletes the item ("no basket"). False ONLY on a genuine SQL
    // failure, never on a no-op, so a caller inside a transaction rolls back only on
    // a real error.
    static bool setBasketItemStatic(QSqlDatabase& db, qint64 packageId,
                                    const QString& brand, const QString& model);
    // An empty PuckPrep::canonical string deletes the item. Same return contract as
    // setBasketItemStatic.
    static bool setPuckPrepItemStatic(QSqlDatabase& db, qint64 packageId,
                                      const QString& puckPrep);

    // Returns the package id the caller should now treat as active:
    //   - identity unchanged                      -> same id (no-op)
    //   - another in-inventory package matches     -> merge: repoint this
    //       package's recipes to it, delete this package if unused else soft-delete
    //       it with superseded_by -> that id
    //   - package unused (no shots)                -> edit in place -> same id
    //   - every differing component was EMPTY      -> edit in place -> same id
    //       (enrichment: filling in gear the package always had, not a swap)
    //   - package used (>=1 shot)                  -> fork a new package (copies
    //       name + last dial), repoint recipes, soft-delete old (superseded_by) -> new id
    // "No basket" / "no puck prep" are distinct identity values. Shots are never
    // repointed: they keep the gear they were pulled with.
    static qint64 supersedeOrEditStatic(QSqlDatabase& db, qint64 packageId,
                                        const QString& brand, const QString& model,
                                        const QString& burrs,
                                        const QString& basketBrand, const QString& basketModel,
                                        const QString& puckPrep,
                                        bool transactionAlreadyOpen = false);

    // Fold `sourceId` into `targetId` and delete the source: every shot and
    // recipe pointing at the source is repointed at the target, lineage pointers
    // that named the source name the target instead, and a retired target is
    // brought back into inventory (the package that ends up holding the history
    // has to be selectable).
    //
    // This is the REPAIR for a package split by a fork that should never have
    // happened (#1713). It is destructive and NOT the inverse of a fork: the
    // source's identity is gone afterwards, and its shots then claim the target's
    // gear. Callers must have the user name both packages.
    //
    // Unlike the merge branch inside supersedeOrEditStatic — which matches on
    // identity, only considers in-inventory candidates, and leaves the source's
    // shots behind — this takes two explicit ids, accepts a RETIRED source or
    // target (that is the normal case when undoing a fork), and moves everything.
    static EquipmentMergeResult mergePackagesStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId);

    // The merge body without a transaction of its own, for a caller that already
    // owns one (mergePackagesStatic — DbWriteTxn refuses to nest, and
    // adopting an outer transaction would let a rejection leave partial writes
    // staged in it). Returns with `ok` false and the writes NOT undone; the
    // caller's rollback is what cleans up.
    static EquipmentMergeResult mergePackagesUnlockedStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId);

    // `error` is empty when the pair is mergeable.
    static EquipmentMergeResult validateMergeStatic(QSqlDatabase& db, qint64 sourceId, qint64 targetId);

    // Did `after` only ADD information to `before`? True when every component
    // whose value differs was EMPTY on `before` and carries a value on `after`.
    //
    // Deliberately asymmetric: empty -> value is enrichment, value -> different
    // value and value -> empty are real identity changes. Puck prep compares whole
    // canonical strings, so adding a technique to an existing routine is a change.
    static bool isEnrichmentOf(const PackageIdentity& before, const PackageIdentity& after);

    // Case-insensitive on every identity component; an empty param matches a package
    // lacking that component. 0 if none. Dedups on identity, NOT on grind/rpm.
    static qint64 findPackageByGrinderIdentityStatic(QSqlDatabase& db, const QString& brand,
                                                     const QString& model, const QString& burrs,
                                                     qint64 excludeId = 0,
                                                     const QString& basketBrand = QString(),
                                                     const QString& basketModel = QString(),
                                                     const QString& puckPrep = QString(),
                                                     bool includeArchived = false,
                                                     bool* lookupOk = nullptr);

    // IN-INVENTORY only; trimmed, case-insensitive; 0 if none. Backs
    // block-duplicate-active-names. A blank name never matches.
    static qint64 findPackageByNameStatic(QSqlDatabase& db, const QString& name,
                                          qint64 excludeId = 0, bool* lookupOk = nullptr);

    // The registry's variableRpm when brand/model matches an alias, else true (a
    // custom grinder shows the rpm field).
    static bool deriveRpmCapable(const QString& brand, const QString& model);

    // Device-transfer import (add-equipment-packages task 2.8), with new ids:
    // outIdMap[srcPackageId] = destPackageId, for the caller to remap
    // shots/recipes.equipment_id. In merge mode an
    // in-inventory source package whose grinder identity already exists in dest
    // maps to that existing package WITHOUT copying a duplicate package/items;
    // superseded (historical) packages always import as new rows. A source with
    // no equipment tables yields an empty map and returns true. Runs inside the
    // caller's destDb transaction; assumes the equipment tables exist in dest.
    static bool importEquipmentStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb, bool merge,
                                      QHash<qint64, qint64>& outIdMap);

    // Calibration anchors. `side` is "fine" or "coarse"; a shotId of 0 clears it.
    // Callers run at the current schema. Merge and import are the two paths that can
    // meet a database without the columns (an imported database), and they check.
    static CalibrationAnchors loadCalibrationAnchorsStatic(QSqlDatabase& db, qint64 packageId);
    static bool setCalibrationAnchorStatic(QSqlDatabase& db, qint64 packageId,
                                           const QString& side, qint64 shotId);

    // Device transfer, run after the shot import: carries each source package's
    // anchors to its destination package through both id maps, filling only sides
    // the destination has unset. A source without the columns imports nothing.
    static bool importCalibrationAnchorsStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb,
                                               const QHash<qint64, qint64>& packageIdMap,
                                               const QHash<qint64, qint64>& shotIdMap);

signals:
    void packageReady(qint64 packageId, const QVariantMap& package); // empty if not found
    void packageUpdated(qint64 packageId, bool success);
    // An update forked or merged `fromId` into `toId` (recipes moved with it).
    // Emitted immediately BEFORE packageUpdated(toId, true).
    void packageSuperseded(qint64 fromId, qint64 toId);
    void packagesChanged();

private:
    void requestInventoryInternal(QObject* context, InventoryCompletion completion, bool archived);
    void requestPackageInternal(qint64 packageId, QObject* context,
                                PackageReadCompletion completion, bool emitLegacySignals);
    void requestUpdatePackageImpl(qint64 packageId, const QVariantMap& fields,
                                   QObject* completionContext,
                                   PackageUpdateCompletion completion,
                                   std::optional<QString> expectedName,
                                   std::optional<QVariantMap> expectedEditable,
                                   bool emitLegacyCompletionSignals);

    // Run `work(db)` on a background thread, then `done(dbOpened)` on the main
    // thread. Read callers must skip their "Ready" emission when dbOpened is
    // false (open failure → empty result that must not be read as not-found).
    void runAsync(const QString& connPrefix,
                  std::function<void(QSqlDatabase&)> work,
                  std::function<void(bool dbOpened)> done);

    QString m_dbPath;
    std::shared_ptr<std::atomic<bool>> m_destroyed = std::make_shared<std::atomic<bool>>(false);
    // Serializes all background DB work onto one FIFO worker thread so successive
    // writes to the same row apply in submission order (see SerialDbWorker).
    std::unique_ptr<SerialDbWorker> m_dbWorker;
};
