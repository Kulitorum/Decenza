#pragma once

#include "shothistory_types.h"
#include "brewsummary.h"
#include "shotprojection.h"
#include "shotuploadchange.h"
#include "shotscope.h"
#include "decentuploadstate.h"
#include "upgradefloor.h"
#include "models/priorshot.h"

#include <QObject>
#include <QSqlDatabase>
#include <QHash>
#include <QSet>
#include <QVariantList>
#include <QDateTime>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include <QtQmlIntegration/qqmlintegration.h>

namespace VisualizerSync { struct ShotLink; }
class QSqlQuery;
class QThread;
class SerialDbWorker;

class ShotDataModel;
class Profile;
struct ShotMetadata;

class ShotHistoryStorage : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("ShotHistoryStorage is created in C++ and reached via MainController")

    Q_PROPERTY(int totalShots READ totalShots NOTIFY totalShotsChanged)
    Q_PROPERTY(bool isReady READ isReady NOTIFY readyChanged)

public:
    explicit ShotHistoryStorage(QObject* parent = nullptr);
    ~ShotHistoryStorage();

    // Database lifecycle
    bool initialize(const QString& dbPath = QString());
    bool isReady() const { return m_ready; }
    // The version this database reached on open.
    int schemaVersion() const { return m_schemaVersion; }
    // Migration 52's one-time notice for users who relied on per-bag grind recall.
    Q_INVOKABLE bool bagGrindNoticePending() const { return m_bagGrindNoticePending; }
    Q_INVOKABLE void acknowledgeBagGrindNotice();
    int totalShots() const { return m_totalShots; }

    // The version a database lands on after the full migration chain. BUMP THIS
    // WITH EVERY NEW MIGRATION. runMigrations()' blocks keep their own literals —
    // each stamps the version IT introduces — and freshDbCreatesSchema() checks
    // that they reach this total.
    static constexpr int kCurrentSchemaVersion = 57;

    enum class UpgradeFloorProbe { NoDatabase, Supported, BelowFloor, Unknown };
    // Reads the schema version at `path` through its own connection and writes
    // nothing, so main() can call it before Settings or any migration exists.
    // A `shots` table with no version row is BelowFloor: createTables() would
    // otherwise have seeded it at 1.
    static UpgradeFloorProbe probeUpgradeFloor(const QString& path);
    static QString defaultDatabasePath();

    // Extracts on the main thread, writes on the DB thread. Returns 0 once queued, -1 when
    // preconditions fail (shotSaved(-1) is emitted too); the id arrives via shotSaved().
    qint64 saveShot(ShotDataModel* shotData,
                    const Profile* profile,
                    double duration,
                    double finalWeight,
                    double doseWeight,
                    const ShotMetadata& metadata,
                    const QString& debugLog,
                    double temperatureOverride,
                    double targetWeight,
                    const QString& stoppedBy = QString());  // #1161

    // Async; emits visualizerInfoUpdated()
    Q_INVOKABLE void requestUpdateVisualizerInfo(qint64 shotId,
                                                  const QString& visualizerId,
                                                  const QString& visualizerUrl,
                                                  qint64 sentSeq = -1, qint64 sentValuesId = -1);

    // Decent account upload state (add-decent-shot-upload). The writes emit
    // decentUploadStateUpdated, never shotMetadataUpdated, so recording an
    // upload can never read as a user edit (ShotUploads sends edits off
    // shotMetadataUpdated). None bumps updated_at, which the history export keys on.
    // `stillPending`: an edit landed while the upload was out, so it may not be in it.
    void requestRecordDecentUpload(qint64 shotId, const QString& serverShotId, const QString& serial,
                                   bool stillPending);
    // Only for a shot already uploaded: its latest edit still has to reach Decent.
    void requestMarkDecentReplacePending(qint64 shotId);
    // Emits decentUploadStateReady(shotId, {uploaded, serverShotId, serial,
    // replacePending, rejected, rejectedStatus}) for the shot pages.
    Q_INVOKABLE void requestDecentUploadState(qint64 shotId);
    void requestDecentUploadStateForRequest(const QString& requestId, qint64 shotId);
    static bool loadDecentUploadStateStatic(QSqlDatabase& db, qint64 shotId, DecentUploadState* out);

    // The outcome every upload destination records the same way (D15), in
    // <destination>_failed_at and <destination>_rejected_at/_status. Column names
    // are built from ShotUploadDestination::name(), so only "decent" and
    // "visualizer" are accepted: a third destination needs the allow-list in
    // requestRecordUploadOutcome and a migration.
    enum class UploadOutcome { Sent, Failed, Rejected, Edited };
    void requestRecordUploadOutcome(qint64 shotId, const QString& destination, UploadOutcome outcome,
                                    int httpStatus = 0);
    // Runs `task` on the serial DB worker, after every write already queued —
    // so a reader sees an edit the user just saved (the post-shot review page
    // saves, then uploads). The task opens its own connection with withTempDb.
    void runAfterQueuedWrites(std::function<void()> task) { runOnDbThread(std::move(task)); }

    // Async: clear visualizer_id/visualizer_url, but ONLY if the row still holds
    // `staleVisualizerId`, so a link replaced meanwhile (a re-upload) is never
    // wiped. Used when a Visualizer PATCH 404s permanently (#1431).
    void requestClearStaleVisualizerLink(qint64 shotId,
                                         const QString& staleVisualizerId);

    // Read the Visualizer bean-repair queue: the uploaded shots whose bag was
    // unlinked from a borrowed canonical record, flagged at that moment by
    // CoffeeBagStorage::markShotsForBeanRepairStatic. Emits
    // pendingBeanRepairsReady() with one BeanRepair per shot — the app's values
    // to push, and the canonical id to send back (empty = clear it, which is
    // what stops the server rewriting the names again).
    //
    // Strictly read-only. Never-uploaded rows stay flagged and are skipped, not
    // cleared: such a row may be mid-upload, and dropping its flag would lose it
    // from the queue moments before its id lands (see the note at the query).
    Q_INVOKABLE void requestPendingBeanRepairs();

    // Call once the server confirmed the repair (or reported it was never
    // needed). A flag that fails to clear repairs that shot again next boot.
    Q_INVOKABLE void clearBeanRepairPending(qint64 shotId);

    // Each shotsFilteredRequestReady goes to its own caller and cannot cancel
    // another client's.
    void requestShotsFilteredForRequest(const QString& requestId, const QVariantMap& filter,
                                        int offset, int limit);

    // Async; emits shotReady()
    Q_INVOKABLE void requestShot(qint64 shotId);

    // Async: how the shot went and how it differs from the shot pulled just before
    // it on the same profile, drink and equipment package. Emits
    // shotOutcomeReady(shotId, { previousShotId (0: none), previousDateTime (that
    // shot's time as a label), comparison }), where comparison is
    // ShotComparison::compare() with the previous shot as base, or of this shot
    // alone. An empty map when the shot cannot be read; nothing before ready, so
    // callers ask from onShotReady.
    Q_INVOKABLE void requestShotOutcome(qint64 shotId);
    void requestShotOutcomeForRequest(const QString& requestId, qint64 shotId);

    // Dial-in history for one profile family, scoped to one equipment package.
    // Summary data, no time-series. Thread-safe: the caller provides its own
    // connection. Shared by MCP and the in-app advisor.
    // `scope` has no default on purpose: an omittable filter gets omitted.
    // `ok`, when given, reports whether the query RAN, not whether it matched:
    // both give an empty list, and the advisor may tell the model "no shot
    // matches this equipment package" only for the second.
    static QVariantList loadRecentShotsByKbIdStatic(QSqlDatabase& db, const QString& kbId,
                                                    const AdviceScope& scope, int limit,
                                                    qint64 excludeShotId = -1,
                                                    bool* ok = nullptr);

    static QVariantMap loadRankedProfilesForBeanStatic(QSqlDatabase& db,
                                                       const QString& beanBrand,
                                                       const QString& beanType,
                                                       const QString& roastLevel,
                                                       const QString& teaType = QString());

    // Async (profile-usage-history), keyed by title (what shots.profile_name
    // stores). Emits profileUsageReady() with title -> {lastTimestamp
    // (epoch seconds), count}; a title with no shots is absent.
    Q_INVOKABLE void requestProfileUsage();

    static QVariantMap loadProfileUsageStatic(QSqlDatabase& db);

    static QVariantMap loadLatestShotForBeanProfileStatic(QSqlDatabase& db,
                                                          const QString& beanBrand,
                                                          const QString& beanType,
                                                          const QString& profileName);

    // Correlated requests for remote/shared UI: the reply goes only to the caller
    // that sent the requestId, never to another caller with the same request in flight.
    void requestShotForRequest(const QString& requestId, qint64 shotId);
    void requestRankedProfilesForBeanRequest(const QString& requestId,
                                             const QString& beanBrand,
                                             const QString& beanType,
                                             const QString& roastLevel,
                                             const QString& teaType = QString());
    void requestLatestShotForBeanProfileRequest(const QString& requestId,
                                                const QString& beanBrand,
                                                const QString& beanType,
                                                const QString& profileName);
    void requestLatestGrindForBeanRequest(const QString& requestId,
                                         const QString& beanBrand,
                                         const QString& beanType,
                                         const QString& roastLevel,
                                         qint64 equipmentId = 0);
    void requestRecipeGrindDefault(const QString& requestId, const QString& beanBaseId,
                                   const QString& beanBrand, const QString& beanType,
                                   qint64 equipmentId, const QString& profileName);
    void requestDistinctBeanBrandsForRequest(const QString& requestId);
    void requestDistinctBeanTypesForBrandForRequest(const QString& requestId,
                                                    const QString& beanBrand);
    // The same per-grinder inputs as the legacy grind-step getters, in one snapshot.
    void requestGrindContextForRequest(const QString& requestId,
                                       const QString& grinderModel);

    // Result keys: grinderSetting, rpm, profileName, matchLevel ("bean"|"similarRoast").
    // equipmentId > 0 scopes the hint to that package, then to packages sharing its
    // grinder+basket identity (ignoring puck prep); 0 = unscoped.
    static QVariantMap loadLatestGrindForBeanStatic(QSqlDatabase& db,
                                                    const QString& beanBrand,
                                                    const QString& beanType,
                                                    const QString& roastLevel,
                                                    qint64 equipmentId = 0);
    // Only shots on equipmentId's package or one whose grinder model matches
    // (grinderModelMatchSql); none without a package. Newest wins, ties by higher shot id:
    // this bean's shot on profileName (exact Bean Base id, or brand+type when either side
    // lacks an id and those names map to one canonical id); else any bean's on
    // profileName, `source` "grinderProfile"; else any, `source` "grinder".
    // Scans shots: call on a DB thread.
    static QVariantMap loadRecipeGrindDefaultStatic(QSqlDatabase& db, const QString& beanBaseId,
                                                     const QString& beanBrand, const QString& beanType,
                                                     qint64 equipmentId, const QString& profileName,
                                                     QString* error = nullptr);

    enum class PortalCalibration { Include, Skip };
    // Read-only: a stored shot's Shot Summary detector results, computed as
    // loadShotRecordStatic computes them, with none of its writes and only the
    // columns the analysis needs. nullopt when the shot does not exist.
    static std::optional<ShotAnalysis::DetectorResults> analyzeStoredShotStatic(QSqlDatabase& db,
                                                                                qint64 shotId);
    struct UploadSnapshot {
        quint32 dirty = 0;
        qint64 sequence = -1;
        qint64 valuesId = -1;
        QString remoteBag;
    };
    // Always recomputes the four quality badges from the loaded curves and, when any
    // differs from the stored column, UPDATEs it on the same connection so the DB
    // converges with current detector logic. outBadgesPersisted is set true when a
    // write happened — requestShot uses it to decide whether to emit shotBadgesUpdated.
    static ShotRecord loadShotRecordStatic(QSqlDatabase& db, qint64 shotId,
                                            bool* outBadgesPersisted = nullptr,
                                            const char* requestedBy = "unspecified",
                                            PortalCalibration portalCalibration = PortalCalibration::Include,
                                            UploadSnapshot* upload = nullptr);

    // Called unconditionally by decompressSampleData() on every load: conductance
    // and the resistance curves are pure functions of pressure/flow, not values to
    // trust from storage. A no-op below 3 samples (leaves `record` as it was).
    static void computeDerivedCurves(ShotRecord& record);

    // At save, and again on every load: a stored summary has no endedBy.
    static void computePhaseSummaries(ShotRecord& record);

    // Paired or rated PORTAL measurements for this bag/bean; no logs or sample blobs.
    // nullopt (logged) when a query fails, so a failure never reads as "no references".
    static std::optional<QVector<PortalTailAnalyzer::CalibrationPoint>> loadPortalCalibrationPointsStatic(QSqlDatabase& db, qint64 bagId,
        const QString& beanBrand, const QString& beanType);
    void requestPortalCalibration(const QString& requestId, qint64 bagId,
                                  const QString& beanBrand, const QString& beanType,
                                  PortalTailAnalyzer::MountingMode mountingMode);

    // `beanBrand`, when non-empty, restricts `settingsObserved` to shots of that
    // brand: cross-bean settings invite "you've used grind 9 before" when 9 was
    // on a different bean (openspec `optimize-dialing-context-payload` task 7).
    // The bean-scoped-then-cross-bean fallback belongs to the caller
    // (`buildGrinderContextBlock`); keep it out of here.
    //
    // `scope` bounds the observed axes only. stepSize / rpmStepSize stay
    // grinder-wide so the advisor's step equals the grind picker's (grindStepStatic).
    static GrinderContext queryGrinderContext(QSqlDatabase& db, const QString& grinderModel,
                                              const AdviceScope& scope,
                                              const QString& beverageType,
                                              const QString& beanBrand = QString());

    // See shotprojection.h, #975. An empty record yields a default-constructed
    // one (id == 0, isValid() == false).
    static ShotProjection convertShotRecord(const ShotRecord& record);
    // Both destinations serialize the recorded snapshot, without portal calculations.
    static ShotProjection loadUploadShotStatic(QSqlDatabase& db, qint64 shotId, UploadSnapshot* upload = nullptr);
    // "Oct 6, 10:35 AM"
    static QString shortDateTime(qint64 secsSinceEpoch);
    // The shot pulled just before `shotId` on the same profile, drink and equipment
    // package; 0 when there is none.
    static qint64 previousShotIdStatic(QSqlDatabase& db, qint64 shotId);

    // What a running shot, not saved yet, is compared on.
    struct PriorShotSetup {
        qint64 recipeId = -1;  // <= 0 = none
        QString profileKbId;
        QString profileName;
        QString beanBrand;
        QString beanType;
    };
    // Which earlier shot to compare with, among those saved before `savedBefore` (epoch
    // seconds) on this profile: from the same recipe, or from the same beans when the recipe
    // has none to offer. 0 when neither has. Best may analyze every one of them: worker
    // threads only.
    static qint64 priorShotIdStatic(QSqlDatabase& db, PriorShot which, const PriorShotSetup& setup,
                                    qint64 savedBefore);
    // Async; emits priorShotCurvesReady with the same token, or nothing when no shot matches.
    void requestPriorShotCurves(qint64 token, PriorShot which, const Profile& profile,
                                const ShotMetadata& metadata, qint64 savedBefore);
    // The payload requestShotOutcome delivers.
    static QVariantMap shotOutcomeStatic(QSqlDatabase& db, qint64 shotId);

    // Own connection (never m_db), so safe from any thread; ends with a WAL
    // checkpoint. -1 on failure.
    static qint64 saveShotStatic(const QString& dbPath, const ShotSaveData& data);

    // Delete shot(s)
    Q_INVOKABLE void deleteShots(const QVariantList& shotIds);
    void deleteShotsForRequest(const QString& requestId, const QVariantList& shotIds);

    // Async; emits shotDeleted()
    Q_INVOKABLE void requestDeleteShot(qint64 shotId);
    void requestDeleteShotForRequest(const QString& requestId, qint64 shotId);
    void requestDistinctBaristasForRequest(const QString& requestId);

    // Owns a write transaction on the caller's connection.
    // `refusal`, when given, receives why the write was refused (a bag id that
    // names no bag); "" for any other failure.
    static bool updateShotMetadataStatic(QSqlDatabase& db, qint64 shotId, const QVariantMap& metadata,
                                         QString* refusal = nullptr, ShotUploadChange* uploadChanged = nullptr,
                                         const ShotFeedbackGuard& guard = {});
    // Caller owns a DbWriteTxn spanning validation and this write (MCP shot action=update).
    static bool updateShotMetadataInTransaction(QSqlDatabase& db, qint64 shotId, const QVariantMap& metadata,
                                                QString* refusal = nullptr, ShotUploadChange* uploadChanged = nullptr);
    // Strict input guard for requestShotMetadataUpdate transports. The legacy
    // static writer remains permissive for its established native callers.
    static bool validateShotMetadataRequest(const QVariantMap& metadata,
                                            QString* reason = nullptr);
    // The structured taste values a shot accepts ("" clears).
    static const QStringList& tasteBalanceValues();
    static const QStringList& tasteBodyValues();

    // Async; emits shotMetadataUpdated()
    Q_INVOKABLE void requestUpdateShotMetadata(qint64 shotId, const QVariantMap& metadata);
    void requestUpdateShotWaterResult(qint64 shotId, const QString& uuid, const QVariantMap& result);
    static bool updateShotWaterResultStatic(QSqlDatabase& db, qint64 shotId, const QString& uuid,
                                            const QVariantMap& result);
    void requestUpdateShotMetadataForRequest(const QString& requestId, qint64 shotId,
                                             const QVariantMap& metadata, const ShotFeedbackGuard& guard = {});

    // Two-way Visualizer sync (visualizer-two-way-sync). An edit through
    // updateShotMetadataStatic sets a VisualizerSync::Field bit in
    // shots.visualizer_dirty for each field it changes and bumps
    // visualizer_dirty_seq; a successful send clears what it carried.
#ifdef DECENZA_TESTING
    static bool readVisualizerDirtyStatic(QSqlDatabase& db, qint64 shotId, quint32* dirty, qint64* seq);
#endif
    // Clears `fields` only if no edit has landed since `seq` was read: that
    // edit's bits are not in the send being acknowledged.
    static bool clearVisualizerDirtyStatic(QSqlDatabase& db, qint64 shotId, quint32 fields, qint64 seq);
    void requestClearVisualizerDirty(qint64 shotId, quint32 fields, qint64 seq);
    // Marks `fields` unsent as an edit does, seq included, so a send already
    // in flight does not clear them: the shot's next update sends them.
    static bool markVisualizerDirtyStatic(QSqlDatabase& db, qint64 shotId, quint32 fields);
    // The same, for every uploaded shot of the bag but `exceptShotId`. The
    // number marked, -1 on failure.
    static int markBagShotsVisualizerDirtyStatic(QSqlDatabase& db, qint64 bagId, quint32 fields,
                                                 qint64 exceptShotId);
    void requestMarkVisualizerDirty(qint64 shotId, quint32 fields);
    // Writes a pull's values (VisualizerSync::remoteShotValues) where they
    // differ from the row and the field is not dirty, decided inside the write
    // transaction so an edit saved meanwhile still wins. Marks nothing dirty.
    // `written` gets the metadata keys written and `previous` their old values;
    // a shot deleted here is a successful no-op. False on a database failure.
    static bool applyVisualizerPullStatic(QSqlDatabase& db, qint64 shotId, const QVariantMap& remote,
                                          QVariantMap* written, QVariantMap* previous,
                                          const VisualizerSync::ShotLink* link = nullptr, QString* recipeMatch = nullptr);
    // As above on the DB worker, then done(ok, moved, recipeMatch) on the main thread. A shot that
    // changed emits historyDataChanged and shotPulledFromVisualizer — never
    // shotMetadataUpdated, whose listeners take it as the result of their own write.
    void requestApplyVisualizerPull(const VisualizerSync::ShotLink& link, const QVariantMap& remote,
                                    std::function<void(bool ok, bool moved, const QString& recipeMatch)> done);
    void requestConfirmVisualizerBag(qint64 shotId, const QString& remoteShot, const QString& remoteBag);
    static bool visualizerShotLinkStatic(QSqlDatabase& db, qint64 shotId, VisualizerSync::ShotLink* link);
    // The local shot linked to each of `visualizerIds`, for those linked here.
    static bool shotIdsForVisualizerIdsStatic(QSqlDatabase& db, const QStringList& visualizerIds,
                                              QHash<QString, VisualizerSync::ShotLink>* out);

    void requestBrewSnapshot(quint64 request, bool includeFeedback = false);

    // Async; emits mostRecentShotIdReady()
    Q_INVOKABLE void requestMostRecentShotId();
    // Unlike the legacy broadcast above, every accepted request receives one
    // result including an explicit reason when the database cannot answer.
    void requestMostRecentShotIdForRequest(const QString& requestId);

    // Grinder brands from history, queried live with deliberately no cache; the
    // measurements are on queryDistinctList() in shothistorystorage_queries.cpp.
    //
    // Cheap but NOT free. Do not call it from inside a binding that depends on
    // the text the user is typing: hoist it to a property refreshed on load and on
    // historyDataChanged().
    Q_INVOKABLE QStringList getDistinctGrinderBrands();

    // The step a grind picker uses: this grinder's history, else every
    // grinder's pooled, else 1.0.
    static double grindStepStatic(QSqlDatabase& db, const QString& grinderModel);

    // Async; emits autoFavoritesRequestReady()
    Q_INVOKABLE void requestAutoFavorites(const QString& groupBy, int maxItems,
                                          const QString& requestId);

    // Async; emits autoFavoriteGroupDetailsRequestReady().
    // doseBucket/targetWeight are only consulted when groupBy == "bean_profile_grinder_weight".
    Q_INVOKABLE void requestAutoFavoriteGroupDetails(const QString& groupBy,
                                                      const QString& beanBrand,
                                                      const QString& beanType,
                                                      const QString& profileName,
                                                      qint64 equipmentId,
                                                      const QString& grinderSetting,
                                                      double doseBucket,
                                                      double targetWeight,
                                                      const QString& requestId);

    // Async; emits importDatabaseFinished()
    Q_INVOKABLE void requestImportDatabase(const QString& filePath, bool merge);
    bool isImportInProgress() const { return m_importInProgress.load(); }

    // Returns: shot ID on success, 0 if duplicate (skipped), -1 on error.
    // SYNCHRONOUS DB I/O on the caller's thread — call only from the main thread
    // (the .shot batch importer does; see ShotImporter). Off-thread callers use
    // importShotRecordAsync instead.
    qint64 importShotRecord(const ShotRecord& record, bool overwriteExisting = false);

    // Async variant: runs the insert on the serial DB worker, then delivers the
    // result code to `onDone` on the main thread (>0 imported, 0 duplicate/skipped,
    // -1 error). Used by the Visualizer recovery import. `onDone` may capture the
    // caller: the storage guards its own lifetime, and both are MainController-owned.
    void importShotRecordAsync(const ShotRecord& record, bool overwriteExisting,
                               std::function<void(qint64 resultCode)> onDone);

    // Call after bulk import.
    Q_INVOKABLE void refreshTotalShots();

    // Id of the most recent shot: seeded from MAX(id) at initialize() so it
    // is valid immediately after an app restart, then updated on every save
    // (not adjusted on delete — may briefly point at a deleted shot until
    // the next save or restart).
    Q_INVOKABLE qint64 lastSavedShotId() const { return m_lastSavedShotId; }

    QString databasePath() const { return m_dbPath; }

    // For factory reset, before file deletion.
    void close();

    // True when no background DB work is queued, running, or waiting to deliver
    // its result — BOTH the FIFO CRUD worker and runDetachedDbThread() threads.
    // A detached thread counts until its QThread object is destroyed on the
    // creating thread's event loop, so a caller must pump events while waiting.
    // In practice the caller is a test tearing this object down.
    bool isDbWorkIdle() const;

    // Just the serialized WRITE worker, for the shutdown drain's question "will a
    // queued write be lost if I destroy this now?". Detached threads (reads,
    // backup, import) are not in SerialDbWorker's outstanding count, so
    // ~SerialDbWorker cannot discard them; waiting on them would charge a
    // quit-during-backup the drain's whole timeout. The other three storages have
    // no detached threads, so their isDbWorkIdle() is already write-only.
    bool isDbWriteWorkIdle() const;

    // A VACUUM INTO snapshot (WAL included) through its own connection, so safe from any thread.
    static QString createBackupStatic(const QString& dbPath, const QString& destPath);

    // What an import did, beyond succeeded/failed.
    //
    // shotIdMap: an imported shot keeps its source id where that id is free and
    // is relocated otherwise, so references OUTSIDE shots.db (AI advisor
    // conversation turns) must be remapped. A stale id is not inert: it
    // eventually names an unrelated shot, and a write lands on the wrong one.
    //
    // Keyed by source id. A skipped duplicate maps to the id of the
    // destination row it matched; a row that failed to insert is ABSENT, and
    // absent means "clear the reference", never "leave it alone".
    struct ImportResult {
        QHash<qint64, qint64> shotIdMap;
        // Source equipment-package ids to their ids here, same rule as
        // shotIdMap. An AI conversation is KEYED on the package, so a restored
        // one must be re-keyed through this or no shot here ever opens it.
        QHash<qint64, qint64> equipmentIdMap;
        // Destination row count before the import. MERGE MODE ONLY — replace
        // mode never reads it, so 0 there means "not measured", not "empty".
        std::optional<int> destShotsBefore;
        int imported = 0;
        int skipped = 0;              // already present, matched by uuid
        int failed = 0;

        // Why the import refused for an integrity reason rather than an I/O one.
        // English, specific about which counts disagreed; callers pair it with a
        // translated lead-in. Empty on success and on plain I/O failure.
        QString integrityFailure;

        // True when the import STOPPED to protect the existing history, as
        // opposed to failing or finding nothing to do.
        bool refused() const { return !integrityFailure.isEmpty(); }

        // The source predates the upgrade floor; nothing was read from it or
        // written here. Callers report UpgradeFloor::sourceTooOldMessage().
        bool sourceTooOld = false;

        // The map to hand AIConversation::importConversationsStatic, or nullptr
        // meaning "clear every stored shotId". Callers must still check
        // refused() FIRST and skip the conversation import entirely.
        const QHash<qint64, qint64>* idMapOrNull() const {
            return shotIdMap.isEmpty() ? nullptr : &shotIdMap;
        }

        // Same policy for the package map; empty means no equipment crossed.
        // The importer then refuses any conversation naming a package rather
        // than demoting it to bucket 0. Conversations in bucket 0 (the
        // unpackaged pool) need no map.
        const QHash<qint64, qint64>* equipmentIdMapOrNull() const {
            return equipmentIdMap.isEmpty() ? nullptr : &equipmentIdMap;
        }
    };

    // Own connections, so safe from any thread. Caller must invoke
    // refreshTotalShots() on the main thread afterward.
    //
    // Pass `outResult` to receive the id maps; a caller that carries a shot id
    // across this call MUST remap it (see AIConversation::importConversationsStatic).
    static bool importDatabaseStatic(const QString& destDbPath, const QString& srcFilePath, bool merge,
                                     ImportResult* outResult = nullptr);

    // Own connection, so safe from any thread.
    static int getShotCountStatic(const QString& dbPath);

    // Which of `ids` name a shot that actually exists, so a stale id is not read
    // back as live on a conversation loaded from storage. Bounded: the caller
    // passes one conversation's DISTINCT ids (at most a couple of dozen) to a
    // primary-key IN. Not for open-ended membership scans.
    //
    // `nullopt` means COULD NOT ANSWER (not ready, query failed, read stopped
    // early), deliberately not an empty set: the caller DELETES a reference that
    // resolves to nothing, so one transient SQLITE_BUSY would strip every
    // advisor-to-shot link — the inference importDatabaseStatic's GUARD 1
    // refuses. On `nullopt` the caller must leave the data alone.
    [[nodiscard]] std::optional<QSet<qint64>> existingShotIds(const QSet<qint64>& ids) const;

signals:
    void portalCalibrationReady(const QString& requestId, const QVariantMap& calibration,
                                const QString& reason);
    void readyChanged();
    void totalShotsChanged();
    void shotSaved(qint64 shotId);
    void shotSavedWithUuid(qint64 shotId, const QString& uuid);
    void shotDeleted(qint64 shotId);
    void shotsDeleted(const QVariantList& shotIds);
    void shotsDeleteRequestFinished(const QString& requestId, bool success,
                                    const QVariantList& shotIds, const QString& reason);
    // Terminal outcome of ONE requestDeleteShot(), naming its shot, emitted
    // exactly once on both outcomes. `shotDeleted` fires only on success and
    // `errorOccurred` is storage-wide with no shot id, so neither can tell a caller
    // how its own delete ended. Emitted in addition to both, which the UI uses.
    void shotDeleteFinished(qint64 shotId, bool success, const QString& reason);
    void shotDeleteRequestFinished(const QString& requestId, qint64 shotId,
                                   bool success, const QString& reason);
    void errorOccurred(const QString& message);
    void shotsFilteredRequestReady(const QString& requestId, int offset,
                                   const QVariantList& results, int totalCount,
                                   const QString& reason);
    void shotReady(qint64 shotId, const ShotProjection& shot);
    void shotOutcomeReady(qint64 shotId, const QVariantMap& outcome);
    void priorShotCurvesReady(qint64 token, const PriorShotCurves& curves);
    void shotOutcomeRequestReady(const QString& requestId, qint64 shotId,
                                 const QVariantMap& outcome, const QString& reason);
    void decentUploadStateRequestReady(const QString& requestId, qint64 shotId,
                                       const QVariantMap& state, const QString& reason);
    void distinctBaristasRequestReady(const QString& requestId,
                                      const QStringList& values, const QString& reason);
    void profileUsageReady(const QVariantMap& usage);
    void shotRequestReady(const QString& requestId, qint64 shotId,
                          const QVariantMap& shot, const QString& reason);
    void mostRecentShotIdRequestReady(const QString& requestId, qint64 shotId,
                                      const QString& reason);
    void rankedProfilesRequestReady(const QString& requestId,
                                    const QVariantMap& result, const QString& reason);
    void latestShotForBeanProfileRequestReady(const QString& requestId,
                                              const QVariantMap& shot, const QString& reason);
    void latestGrindForBeanRequestReady(const QString& requestId,
                                        const QVariantMap& grind, const QString& reason);
    void recipeGrindDefaultReady(const QString& requestId, const QVariantMap& grind,
                                 const QString& reason);
    void distinctBeanBrandsRequestReady(const QString& requestId,
                                        const QStringList& values, const QString& reason);
    void distinctBeanTypesForBrandRequestReady(const QString& requestId,
                                               const QStringList& values, const QString& reason);
    void grindContextRequestReady(const QString& requestId,
                                  const QVariantMap& context, const QString& reason);
    void importDatabaseFinished(bool success);
    // Emitted on the owning thread after an imported database commits.
    void importedDatabaseChanged();
    void shotMetadataUpdated(qint64 shotId, bool success, ShotUploadChange change = ShotUploadChange::Both,
                             const QString& requestId = {});
    void shotWaterResultUpdated(qint64 shotId, const QVariantMap& result);
    // `refused`: the bean the update named fails the bag rules, and `reason` says
    // why (CoffeeBag::writeError); sending it again cannot succeed.
    void shotMetadataUpdateRequestFinished(const QString& requestId, qint64 shotId,
                                           bool success, const QString& reason, bool refused = false);
    // A Visualizer pull changed these metadata keys (from `previous` to `written`).
    void shotPulledFromVisualizer(qint64 shotId, const QVariantMap& previous, const QVariantMap& written);

    // A write landed that can change what the getDistinct*() getters and the
    // grind-step derivation return: a shot saved, deleted, metadata-edited, or a
    // database imported. Nothing is cached; this only tells a QML binding that
    // reads live that its answer may have moved. Fires on writes only.
    void historyDataChanged();
    void brewSnapshotReady(quint64 request, bool success, const BrewSnapshot& snapshot);
    void visualizerLinkChanged(qint64 shotId, const QString& url);
    void autoFavoritesRequestReady(const QString& requestId, const QVariantList& results, const QString& reason);
    void autoFavoriteGroupDetailsRequestReady(const QString& requestId, const QVariantMap& details, const QString& reason);
    void visualizerInfoUpdated(qint64 shotId, bool success);
    void decentUploadStateUpdated(qint64 shotId, bool success);
    void uploadOutcomeUpdated(qint64 shotId, bool success);
    void decentUploadStateReady(qint64 shotId, const QVariantMap& state);
    // Result of requestPendingBeanRepairs. `ok` false means the read did not
    // run (the DB would not open, or the query failed) and must NOT be read as
    // an empty queue.
    void pendingBeanRepairsReady(bool ok, const QVector<BeanRepair>& repairs);
    void mostRecentShotIdReady(qint64 shotId);
    void shotBadgesUpdated(qint64 shotId, bool channelingDetected, bool grindIssueDetected, bool skipFirstFrameDetected, bool pourTruncatedDetected);

private:
    // Post shot-CRUD background work onto a single FIFO worker thread, so two
    // writes to the same shot row apply in submission order (fresh threads let
    // the OS scheduler reorder them — see SerialDbWorker). `task` opens its own
    // withTempDb connection and marshals results back to the main thread itself.
    void runOnDbThread(std::function<void()> task);
    void requestMostRecentShotIdImpl(const QString& requestId);
    void deleteShotsImpl(const QString& requestId, const QVariantList& shotIds);
    void requestShotOutcomeImpl(const QString& requestId, qint64 shotId);
    void requestDecentUploadStateImpl(const QString& requestId, qint64 shotId);
    void requestDeleteShotImpl(const QString& requestId, qint64 shotId);
    // `ifLost` is the consequence of a failed write, logged with it; `report`
    // runs back on the storage's own thread with the result.
    void runUploadStateWrite(qint64 shotId, const QString& what, const char* ifLost,
                             std::function<bool(QSqlQuery&)> bindAndExec, std::function<void(bool)> report);
    void runDecentStateWrite(qint64 shotId, const char* what, const char* ifLost,
                             std::function<bool(QSqlQuery&)> bindAndExec);

    // Run `body` on a one-shot background thread for a read query that does NOT
    // need runOnDbThread()'s FIFO ordering, and for backup and import. The thread
    // deletes itself and is counted by isDbWorkIdle(). ALWAYS spawn through this,
    // never a bare QThread::create.
    void runDetachedDbThread(std::function<void()> body);

    // Log only. It separates the two causes of "grind step for X = 0, derived from 0",
    // which both report TooThin: the shots are not LINKED to a package with that
    // model, or they are linked and no setting parses as numeric (#1726).
    //
    // A full scan of `shots` with a join, so it runs on the shared DB worker:
    // off the main thread, behind work that matters, and JOINED in the
    // destructor so the census cannot outlive this object. Not called in test
    // builds — see the call site.
    void logGrinderCensus();

    bool createTables();
    bool runMigrations();
    QByteArray compressSampleData(ShotDataModel* shotData, const QString& phaseSummariesJson = QString(),
                                  double targetWeightAtStop = 0.0);
    // outCorrectedBlob (when non-null): set to a recompressed blob when the
    // recomputed derived curves differ from what was stored, left empty
    // (cleared) otherwise. Callers on a DB connection use this to self-heal
    // shot_samples.data_blob — see loadShotRecordStatic.
    static void decompressSampleData(const QByteArray& blob, ShotRecord* record,
                                      QByteArray* outCorrectedBlob = nullptr);
    // Only the curves of `shotId`, without the rest of its row.
    static void loadShotSamplesStatic(QSqlDatabase& db, qint64 shotId, ShotRecord* record);
    void updateTotalShots();
    QString buildFilterQuery(const ShotFilter& filter, QVariantList& bindValues);
    ShotFilter parseFilterMap(const QVariantMap& filterMap);
    QString formatFtsQuery(const QString& userInput);

    // SQL fragment matching shots to a grinder MODEL, case- and whitespace-folded.
    // Public + static because its callers are file-static free functions in
    // shothistorystorage_queries.cpp, which cannot reach a private member.
    // `placeholder` is the bind style at the call site (":model" or "?").
public:
    static QString grinderModelMatchSql(const QString& placeholder);
private:
    QHash<QPair<qint64, QString>, int> m_pendingRejections;

    static bool refreshPortalEligibilityInTransaction(QSqlDatabase& db, qint64 shotId);

    // Non-empty values only. THE single place these getters touch the database.
    QStringList queryDistinctList(const QString& sql, const QVariantList& binds = {});
    void sortGrinderSettings(QStringList& settings);
    // Connection-parameterised core of importShotRecord, for the main-thread m_db
    // (importShotRecord) or a withTempDb connection (importShotRecordAsync).
    //
    // beginAttempts goes to DbWriteTxn::begin; importShotRecord passes 1 because
    // on the GUI thread each extra attempt can block the UI for the full
    // busy_timeout (see the COST note on DbWriteTxn).
    static qint64 importShotRecordStatic(QSqlDatabase& db, const ShotRecord& record,
                                         bool overwriteExisting, int beginAttempts = 2);
    // [[nodiscard]]: a failed delete that falls through to the INSERT either
    // duplicates the shot being replaced or fails on the uuid constraint and
    // blames the wrong thing.
    [[nodiscard]] static bool deleteShotStatic(QSqlDatabase& db, qint64 shotId);

    // A JSON object with t/v arrays.
    static QJsonObject pointsToJsonObject(const QVector<QPointF>& points);

    QSqlDatabase m_db;
    QString m_dbPath;
    bool m_ready = false;
    int m_totalShots = 0;
    int m_schemaVersion = 1;
    bool m_bagGrindNoticePending = false;
    qint64 m_lastSavedShotId = 0;
    std::atomic<bool> m_importInProgress{false};   // Prevent concurrent import/restore operations (thread-safe)


    // Shared flag for destructor safety in background thread lambdas.
    // Atomic because the flag is written on the main thread (destructor) and
    // read on background threads (before QMetaObject::invokeMethod).
    std::shared_ptr<std::atomic<bool>> m_destroyed = std::make_shared<std::atomic<bool>>(false);

    // Number of runDetachedDbThread() QThread objects not yet destroyed.
    // shared_ptr for the same reason as m_destroyed — a thread may outlive `this`
    // and still has to decrement. Read by isDbWorkIdle().
    std::shared_ptr<std::atomic<int>> m_detachedDbThreads = std::make_shared<std::atomic<int>>(0);

    std::unique_ptr<SerialDbWorker> m_dbWorker;

    static const QString DB_CONNECTION_NAME;

#ifdef DECENZA_TESTING
public:
    // Lets the read-gating test put the storage in the one state initialize()
    // can't reach on its own: m_ready=true with an m_dbPath whose parent dir is
    // absent, so the worker's withTempDb open fails while the !m_ready guard is
    // bypassed — exercising requestShot's open-failure gate directly.
    friend class tst_CoffeeBags;
    // Exercises the sample-blob round-trip directly (compressSampleData /
    // decompressSampleData) without standing up a database.
    friend class tst_SampleBlobSeries;
#endif
};
