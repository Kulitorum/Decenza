#pragma once

#include <QObject>
#include <QDate>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "core/coffeebagfields.h"
#include "network/visualizersync.h"

#include <QtQmlIntegration/qqmlintegration.h>
class QSqlDatabase;
class QJsonArray;
class QJsonObject;
class SerialDbWorker;

// Tea brewing data carried in a tea bag's beanBaseData blob
// (add-recipe-wizard-tea). An absent key means the vendor did not state it:
// consumers use defaults, never inferred values. brewTempC is always Celsius;
// steepTime stays a display string (no machine mapping).
struct TeaBrewingData {
    QString teaType;             // black/green/oolong/white/herbal/pu-erh; empty = unstated
    double brewTempC = 0;        // 0 = unstated
    double leafGramsPer100Ml = 0;// 0 = unstated
    QString steepTime;           // e.g. "3-5 minutes"; empty = unstated
};

// A coffee bag (bean-bag-inventory) IS the active bean state: shots link its
// current bean values at save time, edits write through to it, and "in
// inventory" doubles as idle-page visibility. String dates are ISO yyyy-MM-dd;
// empty = unset (stored NULL).
struct CoffeeBag {
    qint64 id = 0;

    // Identity
    QString roasterName;
    QString coffeeName;
    QString roastDate;       // empty = unknown roast date (allowed)
    QString roastLevel;
    QString beanBaseId;      // canonical UUID, empty = unlinked
    QString beanBaseData;    // compact-JSON canonical snapshot, empty = none

    // "coffee" | "tea" (add-recipe-wizard-tea), set at creation and never
    // edited after. Tea bags skip roast level, Bean Base linking and the
    // Visualizer canonical search; tea fields live in the beanBaseData blob.
    QString kind = QStringLiteral("coffee");

    // Lifecycle, on INDEPENDENT axes — nothing here gates or clears anything else.
    //   Freezer: frozenDate says the BAG is stored frozen; defrostDate says
    //     when the CURRENT PORTION left the freezer. Beans are frozen in
    //     portions, so frozenDate staying set after a thaw is correct.
    //   Container: storageHint is the PLAN for beans NOT in the freezer, valid
    //     in every freeze state. It has no "frozen" value: frozenDate alone
    //     decides frozen-ness.
    //   Use: openedDate is when the current portion left airtight storage —
    //     the sibling of defrostDate, not its non-frozen substitute.
    // History lives in the bean_values rows shots link. All are local-only
    // (never synced to Visualizer).
    QString frozenDate;
    QString defrostDate;
    QString storageHint;
    QString openedDate;
    QString notes;
    double startWeightG = 0; // 0 = unset; local-only, never synced to Visualizer
    bool inInventory = true;

    // Dose is remembered on the bag. Its yield spec below changes only through
    // an explicit bag edit, never from a shot save or bag selection.
    double doseWeightG = 0;  // 0 = unset
    // The bean's OWN yield spec ("none" | "absolute" | "ratio", see
    // src/core/yieldspec.h), not a deviation from the profile's target.
    // Local-only. Migration 34 left the legacy yield_override_g dead in place.
    double yieldValue = 0;   // 0 = unset (grams when absolute, multiplier when ratio)
    QString yieldMode = QStringLiteral("none");

    // Visualizer Coffee Management sync state
    QString visualizerBagId;
    QString visualizerRoasterId;
    // A deferred Visualizer push: set before each attempt, kept on retryable
    // failure or while CM is Unknown, drained by the upload read-back's retry.
    // visualizer=false in kCols, so writing it never triggers a push.
    bool visualizerSyncPending = false;
    // JSON object of each attribute's value as Visualizer was last known to hold
    // it, keyed by API name, "archived_at" included (VisualizerSync bag rules).
    QString visualizerSeen;

    qint64 lastUsedEpoch = 0; // bumped on selection and shot save (MRU ordering)

    bool isValid() const { return id > 0; }
    QVariantMap toVariantMap() const;
    static CoffeeBag fromVariantMap(const QVariantMap& map);

    bool isTea() const { return kind == QLatin1String("tea"); }

    // Empty/invalid JSON or absent keys land on the struct defaults.
    static TeaBrewingData teaBrewingFromBlob(const QString& beanBaseData);

    // Unset first, as {value, labelKey, label}. Inline so the translation-key
    // registry can list the labels without linking bag storage.
    using StorageHintOption = CoffeeBagFields::StorageHintOption;
    inline static constexpr auto& kStorageHintOptions = CoffeeBagFields::kStorageHintOptions;
    static QVariantList storageHintOptions() { return CoffeeBagFields::storageHintOptions(); }
    // The non-empty values of storageHintOptions().
    static const QStringList& storageHintValues();
    // Accepts "" (unset) or any canonical value; rejects "frozen" and junk, so
    // an off-list MCP value can't reach the DB and the AI freshness block.
    static bool isValidStorageHint(const QString& hint);

    // The opened date a shot pulled on `today` should stamp, or "" to leave it.
    // A shot proves the current portion is open: stamp when nothing is
    // recorded, or when the recorded date predates the latest thaw (it belongs
    // to the previous portion). A shot from a frozen bag with no thaw recorded
    // is one serving taken out with the rest put back, so it never stamps. Nor
    // does a bag whose roast date is after `today` (a legacy entry): the stamp
    // would be out of order and refuse the dose written with it.
    static QString openedDateForShot(const QString& roastDate, const QString& frozenDate,
                                     const QString& defrostDate, const QString& openedDate,
                                     const QDate& today);

    // Checks the lifecycle fields a write carries: each storage date must be
    // yyyy-MM-dd, no date may be after `today` (a roast or thaw that hasn't happened yet is a typo
    // the AI would read as fact), and storageHint must be on the list. Returns a
    // message naming the first bad field, or "" when all are fine.
    static QString lifecycleFieldError(const QVariantMap& fields, const QDate& today);

    // Days from an ISO date to `today`; -1 when unparsable or in the future.
    static int daysSince(const QString& iso, const QDate& today);
    // A bag's lifecycle line as data, in display order: {kind, date, ageDays}
    // with kind roasted / frozen / thawed / opened. Each surface only words it.
    static QVariantList lifecycleParts(const QVariantMap& bag, const QDate& today);

    // The tea-only ones live in the blob.
    static const QStringList& teaOnlyKeys();
    static const QStringList& coffeeOnlyKeys();

    // A new bag of the same coffee: `bag` minus its id and what belonged to that
    // bag (its dates, notes, start weight and inventory state). The storage plan
    // carries over, and a bag that was frozen starts frozen on `today`.
    static QVariantMap restockTemplate(QVariantMap bag, const QDate& today);

    // The lifecycle dates in `changes` out of order against `stored` overlaid with
    // them (frozen before roast, thaw before freeze, opened before roast), as a
    // message; "" when in order. Only pairs that `changes` touches are checked,
    // so an unrelated edit never trips over an old record.
    static QString lifecycleOrderError(const QVariantMap& stored, const QVariantMap& changes);
    // A non-empty coffee-only field on a tea bag (`changes` overlaid on `stored`
    // decides the kind); clearing one is fine. "" when none.
    static QString kindFieldError(const QVariantMap& stored, const QVariantMap& changes);
    // Every check a bag write must pass: obsolete legacy dial keys (only a clear
    // passes), then the kind's fields, each changed lifecycle field, then the
    // order against `stored`.
    static QString writeError(const QVariantMap& stored, const QVariantMap& changes, const QDate& today);

    // What an edit changed: the keys of `current` that differ from `opened`. The
    // detail blob goes key by key as beanBaseDataPatch (a removed key as null)
    // unless `replaceBlob`, so an edit never overwrites a Visualizer pull it
    // didn't see. A blob that isn't a JSON object goes whole.
    static QVariantMap editChanges(const QVariantMap& opened, const QVariantMap& current,
                                   bool replaceBlob);
};

// An inventory row: a bag plus its shot count, which picks the card's
// delete (0 shots) or "Bag finished" action. Only the inventory listing
// computes the count, so it is kept off CoffeeBag: other loaders can't expose a stale 0.
struct InventoryBag {
    CoffeeBag bag;
    qint64 shotCount = 0;

    // The actions a card offers, as ids both surfaces render: restock, restore,
    // findInBeanBase, bagFinished, delete, edit, info, freeze, thaw.
    QStringList cardActions(bool finished) const;
    // The bag map plus what the inventory view derives: shotCount, actions and
    // lifecycleParts.
    QVariantMap toVariantMap(bool finished, const QDate& today) const;
};

// Bag storage in the shot history database (coffee_bags). request* methods
// run on a background thread and report through signals or completions; the
// *Static helpers are synchronous on a caller-provided connection.
class CoffeeBagStorage : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("CoffeeBagStorage is created in C++ and reached via MainController")

public:
    using InventoryCompletion = std::function<void(bool success, const QVariantList& bags,
                                                   const QString& reason)>;
    using BagCountCompletion = std::function<void(bool success, int count,
                                                  const QString& reason)>;
    using BagReadCompletion = std::function<void(qint64 bagId, bool success,
                                                 const QVariantMap& bag, const QString& reason)>;
    using BagCreateCompletion = std::function<void(qint64 bagId, bool success,
                                                   const QVariantMap& bag, const QString& reason)>;
    using BagUpdateCompletion = std::function<void(qint64 bagId, bool success,
                                                   const QString& refusal, const QString& reason)>;
    using BagDeleteCompletion = std::function<void(qint64 bagId, bool success,
                                                   const QString& reason)>;
    using BagSimpleCompletion = std::function<void(qint64 bagId, bool success,
                                                   const QString& reason)>;

    // The finish reply may trigger another bag selection. Wait until the host
    // has followed the migrated recipe before releasing it.
    using RecipeRoll = std::function<void(qint64, std::function<void()>)>;
    void setRecipeRollHandler(RecipeRoll handler) { m_recipeRoll = std::move(handler); }

    explicit CoffeeBagStorage(QObject* parent = nullptr);
    ~CoffeeBagStorage();

    // dbPath must be the shot history database (table lives there).
    void initialize(const QString& dbPath);
    QString databasePath() const { return m_dbPath; }

    // True when no background work is queued, running, or waiting to deliver
    // its result; see ShotHistoryStorage::isDbWorkIdle().
    bool isDbWorkIdle() const;

    // Async queries (QVariantList of toVariantMap()).
    void requestFinishedBagCountWithCompletion(QObject* context, BagCountCompletion completion);
    Q_INVOKABLE void requestBag(qint64 bagId);             // bagReady()
    void requestInventoryWithCompletion(QObject* context, InventoryCompletion completion,
                                         bool finished = false);
    void requestBagWithCompletion(qint64 bagId, QObject* context, BagReadCompletion completion);

    // Async writes — all emit bagsChanged() on success.
    void requestCreateBagWithCompletion(const QVariantMap& bag, QObject* context,
                                        BagCreateCompletion completion);
    Q_INVOKABLE void requestUpdateBag(qint64 bagId, const QVariantMap& fields); // bagUpdated()
    void requestUpdateBagWithCompletion(qint64 bagId, const QVariantMap& fields, QObject* context,
                                        BagUpdateCompletion completion,
                                        const QVariantMap& expectedEditable = {});
    // One write transaction, so a stale link result cannot overwrite an
    // intervening editor change.
    void requestUpdateBeanBaseDataIfCurrent(qint64 bagId, const QString& expectedBeanBaseId,
                                            const QString& expectedRawBlob,
                                            const QString& replacementRawBlob, QObject* context,
                                            BagUpdateCompletion completion);
    Q_INVOKABLE void requestMarkEmpty(qint64 bagId);                    // bagUpdated()
    // Applies a Visualizer pull: `decide` runs on the bag worker with the row as
    // it stands and returns what to write (VisualizerSync::bag*PullChanges); the
    // fields and the seen values commit together. A change emits bagsChanged,
    // bagPulledFromVisualizer and the inventory lifecycle signals — never
    // bagUpdated, whose listeners take it as the result of their own write, nor
    // bagVisualizerFieldsChanged, since pushing the values back would only echo.
    void requestApplyVisualizerPull(qint64 bagId, const QString& expectedId,
                                    std::function<VisualizerSync::BagPull(const QVariantMap&)> decide,
                                    std::function<void(VisualizerSync::BagPull::Result)> done = {});
    // Records remote values in coffee_bags.visualizer_seen, keyed by API name.
    static bool mergeVisualizerSeenStatic(QSqlDatabase& db, qint64 bagId, const QVariantMap& seen);
    // Stamp "the AI product-page search already ran" into the bag's markers
    // (add-beanbase-archive-link-fallback). Its own key, not linkDead: a dead
    // URL is exactly when the search must still run. Rewrites the STORED
    // markers, so unsaved form edits cannot persist through this.
    Q_INVOKABLE void requestMarkAiPageSearched(qint64 bagId);
    void requestMarkAiPageSearchedWithCompletion(qint64 bagId, QObject* context,
                                                 BagSimpleCompletion completion);
    Q_INVOKABLE void requestTouchLastUsed(qint64 bagId);                // no bagUpdated
    void requestTouchLastUsedWithCompletion(qint64 bagId, QObject* context,
                                            BagSimpleCompletion completion);
    // Deletes only when no shot links any of the bag's bean_values rows, and
    // deletes those rows with it; emits bagDeleted(bagId, success) — success
    // false when shots exist.
    Q_INVOKABLE void requestDeleteBag(qint64 bagId);
    void requestDeleteBagWithCompletion(qint64 bagId, QObject* context,
                                        BagDeleteCompletion completion);

    // The newest other in-inventory bag holding the same bean (sameBeanMatch),
    // or <= 0. Where a finished bag's recipes roll to.
    static qint64 successorBagStatic(QSqlDatabase& db, qint64 finishedBagId);

    // The one same-bean rule (recipe-bag-lifecycle "One same-bean rule"):
    // 2 = same kind and same Bean Base id, 1 = same kind and (when either
    // lacks a Bean Base id) the same roaster and coffee ignoring case, at
    // least one non-blank; 0 = not the same bean. Compared in C++ so
    // non-ASCII names fold the same way on every path.
    static int sameBeanMatch(const CoffeeBag& a, const CoffeeBag& b);
    // The bag holding the same bean as `probe`, Bean Base id matches first.
    // NewestFirst orders by id (roll-on-finish); OpenThenRecent prefers open
    // bags, then last_used (the recipe upgrade). VisualizerCollision matches
    // as Visualizer does (roaster, name, roast day) and prefers a bag with no
    // Visualizer bag, then as OpenThenRecent. With `roastDate`, only bags
    // whose roast date names the same day (RoastDate::dayKey). 0 when none, -1
    // when the query fails.
    enum class SameBeanOrder { NewestFirst, OpenThenRecent, VisualizerCollision };
    static qint64 findSameBeanBagStatic(QSqlDatabase& db, const CoffeeBag& probe, qint64 excludeId,
                                        bool openOnly, SameBeanOrder order,
                                        const std::optional<QString>& roastDate = std::nullopt);

    // bean-values "Finding a bag for a bean": `bean` (its shot-visible values
    // and kind) placed in `ownBagId` when any of its rows holds the same bean
    // and roast date, else in the same-bean bag of its kind with that roast date, else in
    // a new finished bag; returns the row of that bag holding exactly those
    // values and `beanNotes`, inserted when none does. 0 when `bean` names no
    // bean, -1 on failure. Inside the caller's transaction.
    static qint64 placeBeanStatic(QSqlDatabase& db, const CoffeeBag& bean, const QString& beanNotes,
                                  qint64 ownBagId = 0);
    // The row of `bagId` holding exactly `values` and `beanNotes` (roast dates
    // compared as the day they name), the current row first; inserted when none
    // does. -1 on failure.
    static qint64 valuesRowForStatic(QSqlDatabase& db, qint64 bagId, const CoffeeBag& values,
                                     const QString& beanNotes);
    // The bag's current bean_values row; 0 when the bag does not exist, -1 on failure.
    static qint64 currentValuesIdStatic(QSqlDatabase& db, qint64 bagId);
    // A roaster, coffee or Bean Base id is set.
    static bool hasBeanIdentity(const CoffeeBag& bean);

    Q_INVOKABLE QVariantList storageHintOptions() const { return CoffeeBag::storageHintOptions(); }
    // Ages are measured to `referenceIso` (a shot's date), today when empty.
    Q_INVOKABLE QVariantList lifecycleParts(const QVariantMap& bag, const QString& referenceIso = QString()) const
    {
        const QDate reference = QDate::fromString(referenceIso, QStringLiteral("yyyy-MM-dd"));
        return CoffeeBag::lifecycleParts(bag, reference.isValid() ? reference : QDate::currentDate());
    }
    Q_INVOKABLE QVariantMap restockTemplate(const QVariantMap& bag) const
    { return CoffeeBag::restockTemplate(bag, QDate::currentDate()); }
    Q_INVOKABLE QVariantMap editChanges(const QVariantMap& opened, const QVariantMap& current,
                                        bool replaceBlob) const
    { return CoffeeBag::editChanges(opened, current, replaceBlob); }

    // --- Synchronous static helpers (caller provides the connection) ---

    // In its schema-41 shape.
    static bool ensureTableStatic(QSqlDatabase& db);
    // The bag half of migration 56 (version-coffee-bags): bean_values and
    // bean_values_fts, each bag's current row from its own columns (markers
    // split out to beanbase_markers), the moved columns dropped, and the
    // bags_current view. Idempotent; inside the caller's transaction.
    static bool migrateBagValuesStatic(QSqlDatabase& db, QString* error = nullptr);

    // A shot's bean fields (BagJoin keys: beanBrand, beanType, ...) under their
    // bag keys (roasterName, coffeeName, ...); keys with no bag value are dropped.
    static QVariantMap bagFieldsFromShotFields(const QVariantMap& shotFields);

    // Empty fields probe the link. A second call after the network read
    // checks again under the write lock before inserting a missing bag. A bag
    // here of the same roast that has no Visualizer bag is not imported again:
    // `adopt` links it in the same transaction (Adopted). Without `adopt`, or
    // when that bag already has another Visualizer bag, the result is Conflict.
    // `linkOnly` inserts nothing: with no match here the result is Missing.
    enum class LinkResult { Missing, Linked, Imported, Adopted, Conflict, Failed };
    using AdoptTwin = std::function<bool(QSqlDatabase&, const CoffeeBag&)>;
    static LinkResult resolveVisualizerBagStatic(QSqlDatabase& db, const QString& id, const QVariantMap& fields,
                                                 qint64* linkedId = nullptr, const AdoptTwin& adopt = {},
                                                 bool linkOnly = false);
    void requestResolveVisualizerBag(const QString& id, const QVariantMap& fields,
                                     std::function<void(LinkResult, qint64)> done, AdoptTwin adopt = {},
                                     bool linkOnly = false);

    // Also inserts its current bean_values row, holding `beanNotes`.
    static qint64 insertBagStatic(QSqlDatabase& db, const CoffeeBag& bag, const QString& beanNotes = {});
    // False when no row changed.
    static bool touchLastUsedStatic(QSqlDatabase& db, qint64 bagId);
    // A user's new bag (bag-inventory-view "A bag of an existing roast is reused"):
    // for an inventory request with a roast date, the bag of the same kind, bean
    // and roast day is reopened instead, taking only a freeze (`*applied`), with
    // `*reused` set; otherwise a new bag. -1 on failure, `*refusal` set when the
    // write was refused. Reads before it writes: call inside a DbWriteTxn.
    static qint64 createOrReuseBagStatic(QSqlDatabase& db, const QVariantMap& bagMap,
                                         bool* reused, QString* refusal, QVariantMap* applied = nullptr);
    // An invalid bag means not found, unless `readError` is set: a failed query
    // is not a missing row. A failure is logged here.
    static CoffeeBag loadBagStatic(QSqlDatabase& db, qint64 bagId, QString* readError = nullptr);
    // A failed query returns no bags and sets `readError`, so a caller can
    // tell it from an empty shelf.
    static QVector<InventoryBag> loadInventoryStatic(QSqlDatabase& db, bool finished = false,
                                                     QString* readError = nullptr);
    // Update only the columns named in `fields` (camelCase CoffeeBag keys);
    // shot-visible values go through the edit rule (bean-values "Editing a bag
    // never changes a saved shot"). `refusal`, when given, receives why
    // CoffeeBag::writeError refused the write, "" for any other failure. The
    // Static form takes its own write transaction; InTransaction runs in the
    // caller's.
    static bool updateBagFieldsStatic(QSqlDatabase& db, qint64 bagId, const QVariantMap& fields,
                                      QString* refusal = nullptr);
    static bool updateBagFieldsInTransaction(QSqlDatabase& db, qint64 bagId, const QVariantMap& fields,
                                             QString* refusal = nullptr, bool fromVisualizer = false);
    // The bag edit that gives the bag's current values the `bagKeys` of
    // `fromValuesId`, a row the bag owns, by the edit rule. Copied row to row,
    // so the bag's markers stay. False when the row is not the bag's.
    static bool carryValuesInTransaction(QSqlDatabase& db, qint64 bagId, qint64 fromValuesId,
                                         const QStringList& bagKeys);

    // A bag may carry a canonical id only while its own roaster/coffee still
    // name the record that id points at: visualizer.coffee treats the id as
    // authoritative (Shot#refresh_coffee_bag_fields, its `elsif
    // canonical_coffee_bag` branch), so a borrowed record republishes the shots
    // under another roaster. The link gives way, not the user's name: the id
    // and the blob's link keys are dropped, descriptive fields kept. Returns
    // true when it dropped one. Applied at the storage write so every editor
    // (app, MCP bag_update, web /beans) inherits it.
    static bool dropConflictedCanonicalLink(const BeanBaseBlob::BagIdentity& identity,
                                            BeanBaseBlob::CanonicalLink* link);

    // Queue this bag's UPLOADED shots for the Visualizer bean repair
    // (shots.bean_repair_pending). Called wherever a borrowed canonical link is
    // dropped, because those are exactly the shots visualizer.coffee may have
    // renamed. Returns the number of shots queued, -1 on failure.
    static int markShotsForBeanRepairStatic(QSqlDatabase& db, qint64 bagId);

    // True when `fields` (camelCase CoffeeBag keys) holds a field Visualizer
    // stores on its coffee bag, not a local-only one such as dose or yield.
    // Gates bagVisualizerFieldsChanged, so a dose stamp never hits the network.
    static bool touchesVisualizerFields(const QVariantMap& fields);

    // Copy coffee_bags rows from srcDb into destDb (device transfer / backup
    // restore). Row ids change on insert — outIdMap records old->new bag ids,
    // outValuesIdMap old->new bean_values ids (a source with bean_values rows
    // only). Merge mode maps a source bag of the same kind, bean and roast date
    // as a dest bag to it; replace mode clears dest bags first. Runs inside
    // the caller's destDb transaction.
    static bool importBagsStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb, bool merge,
                                 QHash<qint64, qint64>& outIdMap,
                                 QHash<qint64, qint64>* outValuesIdMap = nullptr);

signals:
    void bagReady(qint64 bagId, const QVariantMap& bag);   // bag empty if not found
    // requestBag could not read the database. Not "not found": a listener that
    // acts on a missing bag (SettingsDye clears the selection) must not act on this.
    void bagReadFailed(qint64 bagId);
    // Committed domain event emitted for every successful create.
    void bagCreatedCommitted(qint64 bagId, const QVariantMap& bag);
    // `refusal`: why CoffeeBag::writeError refused the write ("" otherwise).
    void bagUpdated(qint64 bagId, bool success, const QString& refusal);
    // Domain completion for every update, including request-scoped clients
    // that intentionally suppress bagUpdated's one-shot result broadcast.
    void bagUpdateFinished(qint64 bagId, bool success);
    // The committed row, emitted before bagUpdateFinished/completion so host
    // caches need not queue a second read that may land after the response.
    void bagUpdateCommitted(qint64 bagId, const QVariantMap& bag);
    // A write failed in a way the user must know about. bagUpdated is the
    // programmatic result (the MCP tool's one-shot) and the UI does not consume
    // it; main.qml toasts this, as it does ShotHistoryStorage::errorOccurred.
    void errorOccurred(const QString& message);
    // The bag left inventory. Recipe migration may still be in flight.
    void bagFinished(qint64 bagId);
    // The bag returned to inventory (an update carrying inInventory=true), so
    // wake-on-restock treats it like a newly added bag.
    void bagRestocked(qint64 bagId);
    void bagDeleted(qint64 bagId, bool success);
    // Domain event for successful deletion, including request-scoped callers.
    void bagRemoved(qint64 bagId);
    // A successful update touched a field Visualizer stores (touchesVisualizerFields()).
    // MainController gates on visualizerActive + upload autoUpdate + CM-active before PATCHing.
    void bagVisualizerFieldsChanged(qint64 bagId);
    void bagPulledFromVisualizer(qint64 bagId);
    // Coarse "something changed" signal so views can re-request the inventory.
    void bagsChanged();

private:
    void requestDeleteBagImpl(qint64 bagId, QObject* context,
                              BagDeleteCompletion completion, bool emitLegacySignals);
    void requestMarkAiPageSearchedImpl(qint64 bagId, QObject* context,
                                       BagSimpleCompletion completion);
    void requestTouchLastUsedImpl(qint64 bagId, QObject* context,
                                  BagSimpleCompletion completion);
    void updateBag(qint64 bagId, const QVariantMap& fields,
                   QObject* context = nullptr, BagUpdateCompletion completion = {},
                   bool emitLegacySignals = true,
                   std::optional<QString> expectedBeanBaseData = std::nullopt,
                   std::optional<QString> expectedBeanBaseId = std::nullopt,
                   QVariantMap expectedEditable = {});
    void finishBagUpdate(qint64 bagId, const QVariantMap& fields, bool success,
                         const QString& refusal, const QVariantMap& committedBag = {},
                         bool emitLegacySignals = true, std::function<void()> done = {});
    void emitInventoryLifecycle(qint64 bagId, const QVariantMap& fields,
                                std::function<void()> done = {});
    RecipeRoll m_recipeRoll;
    // Run `work(db)` on a background thread, then `done(dbOpened)` on the main
    // thread. Read callers must skip their "Ready" emission when dbOpened is
    // false (open failure → empty result that must not be read as not-found).
    void runAsync(const QString& connPrefix,
                  std::function<void(QSqlDatabase&)> work,
                  std::function<void(bool dbOpened)> done);

    static CoffeeBag bagFromQueryRow(const class QSqlQuery& query);

    QString m_dbPath;
    std::shared_ptr<std::atomic<bool>> m_destroyed = std::make_shared<std::atomic<bool>>(false);
    // Serializes all background DB work onto one FIFO worker thread so successive
    // writes to the same row apply in submission order (see SerialDbWorker).
    std::unique_ptr<SerialDbWorker> m_dbWorker;
};
