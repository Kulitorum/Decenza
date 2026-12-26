#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QVector>
#include <QPointF>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <functional>
#include <memory>
#include <optional>

#include "../history/shotprojection.h"
#include "../history/shothistory_types.h"
#include "accountlink.h"
#include "shotuploaddestination.h"

#include <QtQmlIntegration/qqmlintegration.h>
class Profile;
class Settings;
class DE1Device;
class ShotHistoryStorage;
class TranslationManager;

// DYE (Describe Your Espresso) metadata for shot uploads
struct ShotMetadata {
    QString beanBrand;
    QString beanType;
    QString roastDate;      // ISO format: YYYY-MM-DD
    QString roastLevel;     // Light, Medium, Dark
    QString grinderBrand;
    QString grinderModel;
    QString grinderBurrs;
    QString grinderSetting;
    qint64 equipmentId = 0; // 0 = none (add-equipment-packages)
    qint64 rpm = 0;         // 0 = unset
    double beanWeight = 0;  // grams
    // No drinkWeight on purpose: the yield is a per-shot measurement saved from
    // saveShot()'s finalWeight and read from the row. A copy in this sticky setup
    // state would carry the previous shot's yield to Visualizer.
    double drinkTds = 0;
    double drinkEy = 0;
    int espressoEnjoyment = 0;  // 0-100
    QString espressoNotes;
    QString barista;
    // Compact-JSON linked-bean snapshot, "" = unlinked. Per shot, so history
    // survives the preset being edited or deleted.
    QString beanBaseJson;

    // No bag is bagId <= 0 (bagIdIsSet() in bagid.h). The dates keep the beans'
    // thermal history after the bag's defrostDate moves on to the next portion.
    qint64 bagId = -1;
    QString frozenDate;   // ISO yyyy-MM-dd, "" = not frozen
    QString defrostDate;  // ISO yyyy-MM-dd, "" = not defrosted
    // Local history only, not uploaded (bean-freshness-followup).
    QString storageHint;  // counter/airtight/vacuum-sealed/fridge, "" = unset
    QString openedDate;   // ISO yyyy-MM-dd, "" = not opened
    // A real shot opens the bag: the save stamps the bag's opened date first.
    bool stampOpenedDate = false;

    // The recipe active at shot start (<= 0 = none) and the steam and hot-water
    // specs in effect, so promote-from-shot round-trips the whole drink. Local
    // history only, not uploaded (add-recipes).
    qint64 recipeId = -1;
    QString steamJson;
    QString hotWaterJson;
    QString hotWaterResultJson;

    // Local history only: DYE has no such field (add-yield-ratio-anchor).
    QString yieldMode;             // "none" | "absolute" | "ratio"
    double yieldAnchorValue = 0;   // grams (absolute) or dose multiplier (ratio)

    // Latched at shot start (ProfileManager::takeFlowCalibrationLatch()). Local
    // history only. 0 = not recorded; 1.0 is a real multiplier, not unknown.
    double flowCalibration = 0;

    // The target a weight stop used. Local history only. 0 = no weight stop.
    double targetWeightAtStop = 0;
};

class VisualizerUploader : public QObject, public ShotUploadDestination {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("VisualizerUploader is created in C++ and reached via MainController")

    Q_PROPERTY(bool uploading READ isUploading NOTIFY uploadingChanged)
    Q_PROPERTY(QString lastUploadStatus READ lastUploadStatus NOTIFY lastUploadStatusChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectingChanged)

public:
    explicit VisualizerUploader(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent = nullptr);

    // A request is out, or a ShotUploads send is in progress (reading, sending or waiting to retry).
    bool isUploading() const { return m_uploading || m_jobShotId != 0; }
    // True when a queue snapshot was dropped because a pass was already
    // draining. The caller re-reads the queue on beanRepairFinished when set;
    // accepting any later snapshot clears it.
    bool beanRepairMissedWork() const { return m_beanRepairMissedWork; }
    QString lastUploadStatus() const { return m_lastUploadStatus; }

    void setDevice(DE1Device* device) { m_device = device; }
    void setStorage(ShotHistoryStorage* storage) { m_storage = storage; }

    // ShotUploadDestination: uploads the saved row, or PATCHes it when the shot
    // is already on Visualizer.
    QString name() const override { return QStringLiteral("visualizer"); }
    bool isActive() const override;
    bool holdsShot(QSqlDatabase& db, qint64 shotId) const override;
    QString heldCondition() const override { return QStringLiteral("COALESCE(visualizer_id, '') != ''"); }
    QString unsentEditCondition() const override { return QStringLiteral("visualizer_dirty != 0"); }
    void checkMissing(const QHash<qint64, qint64>& starts, Checked done) override;
    void attemptSavedShot(qint64 shotId, Send how) override;
    // Publishes the send's result: savedShotFinished, and a failure's status.
    void sendFinished(qint64 shotId, Attempt last) override;

    // Until set, tr_() returns the English fallback.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    // The {"shot": ...} object of that PATCH. Pure, so the field-subset rule is
    // unit-tested. `visualizerBagId` is the shot's bag's Visualizer bag, used
    // when `fields` carries CoffeeBag.
    static QJsonObject buildShotUpdateBody(const ShotProjection& shotData, quint32 fields,
                                           const QString& visualizerBagId = QString());

    // An authenticated JSON request to the Visualizer API path (shared with
    // VisualizerShotSync, which pulls through the same account).
    QNetworkRequest shotMetadataRequest(const QString& id) const;
    QNetworkRequest makeApiJsonRequest(const QString& path) const;
    // The user-facing message for a failed API reply: the server's own `error`
    // text when it sent one, which is how a disabled account (403) or the rate
    // limit (429) explains itself.
    QString apiErrorMessage(int status, const QByteArray& body, const QString& transportError) const;

    // One request per 4 s, derived from the server's published limits rather
    // than guessed at: Api::BaseController declares 50/minute per IP, 200/10
    // minutes per IP and 200/10 minutes per user, so the sustained budget is
    // 0.33 req/s and the burst budget 0.83. 4 s is 15/min and 150 per 10
    // minutes, which leaves the 10-minute budget room for ordinary shot uploads:
    // those share the same limit, so an unpaced background pass can 429 a
    // user's actual espresso uploads for the rest of the window. Every
    // background pass (bean repair, VisualizerShotSync) paces by it.
    static constexpr int kApiRequestIntervalMs = 4000;
    // Runs `send` at the next free slot of that interval, shared by every
    // background pass, so two passes together still keep to it, and not before a
    // 429's wait ends. Dropped if `context` is destroyed first.
    void paceApiRequest(QObject* context, std::function<void()> send);
    // How long a 429's wait has left, in ms (0: none). Background requests that are
    // not paced check it and wait for their next turn instead of sending.
    qint64 rateLimitWait() const;
    static constexpr const char* VISUALIZER_BASE_URL = "https://visualizer.coffee";
    // Upload missing shots is a background pass too.
    void paceBackground(QObject* context, std::function<void()> send) override { paceApiRequest(context, std::move(send)); }

    // Counts the pushes started for a shot or bag. A pull compares it from
    // before its read to just before applying: a push in between makes the
    // read possibly older than Visualizer, so the pull skips that item.
    quint64 lastShotPush() const { return m_lastShotPush; }
    quint64 shotPushGeneration(qint64 shotId) const { return m_shotPushGeneration.value(shotId); }
    quint64 bagPushGeneration(qint64 bagId) const { return m_bagPushGeneration.value(bagId); }

    // Checks the credentials against visualizer.coffee and saves them only if
    // they work; connecting switches Visualizer on. Answers with
    // accountConnectFinished.
    Q_INVOKABLE void connectAccount(const QString& username, const QString& password);
    Q_INVOKABLE void disconnectAccount();
    bool connecting() const { return m_connecting; }

    // --- Visualizer Coffee Management sync (bean-bag-inventory) ---
    // CM state is probed at upload time with a single-field PATCH on our own
    // just-uploaded shot (spike-verified: 200 = CM on, 400 = param dropped =
    // CM off; bag CRUD is premium-gated, not CM-gated). Cached per session;
    // connectAccount() resets it so a toggle on visualizer.coffee converges
    // on the next upload.
    enum class CmState { Unknown, Active, NoCoffeeManagement, PremiumNoCm };
    // Whether a bag edit is pushed in this state: only a definitive CM-off
    // stops it. Unknown pushes: only a bag Coffee Management created has a
    // visualizerBagId, so the PATCH answers for itself (200 lands, 403 caches
    // not-premium) instead of waiting for a shot upload to confirm CM.
    static bool bagEditPushAllowed(CmState state)
    {
        return state != CmState::NoCoffeeManagement && state != CmState::PremiumNoCm;
    }
    bool bagPullAllowed() const { return bagEditPushAllowed(m_cmState); }
    // Shot history DB path — needed to read the uploaded shot's bag row and
    // persist visualizerBagId/visualizerRoasterId back. Set by MainController.
    void setLocalDbPath(const QString& dbPath) { m_localDbPath = dbPath; }

    // Push a local bag edit to its already-synced Visualizer bag (PATCH
    // /api/coffee_bags/:id). No-op when CM is known off, or the bag has no
    // visualizerBagId (it is created on its next shot upload). A roaster name is
    // re-resolved so a rename re-points roaster_id. MainController gates on
    // visualizerActive + upload autoUpdate and calls this only for Visualizer-stored
    // field edits (CoffeeBagStorage::bagVisualizerFieldsChanged).
    Q_INVOKABLE void updateBagOnVisualizer(qint64 localBagId);
    // Re-push every sync-pending bag: from the upload read-back, and at the end
    // of each VisualizerShotSync pass so a parked edit reaches Visualizer on a
    // device that never uploads a shot.
    void retrySyncPendingBags();


    // Repair the shots visualizer.coffee renamed from a borrowed canonical
    // record. `repairs` is the queue from
    // ShotHistoryStorage::pendingBeanRepairsReady — the shots whose bag we
    // unlinked, recorded at that moment, NOT a library-wide comparison.
    //
    // Each shot is READ first and only written when the server actually
    // disagrees; `beanRepairSettled(shotId)` then clears its flag. One request
    // per kApiRequestIntervalMs; the first 429 or 401 abandons the pass and the
    // flags keep the remainder for next boot.
    void repairShotBeans(const QVector<BeanRepair>& repairs);

    // Local exporters opt in to the unverified PORTAL extension. Thread-safe;
    // reused by ShotHistoryExporter.
    static QByteArray buildHistoryShotJson(const ShotProjection& shotData, bool includePortal = false,
                                           const QJsonObject& machineState = {});

    // Only the fields the server left blank, so a user-set value is never
    // clobbered. Public so the blob→API mapping and fill-blanks are unit-tested.
    static QJsonObject buildBagEnrichBody(const QJsonObject& remoteBag, const QVariantMap& bag);

signals:
    void uploadingChanged();
    void lastUploadStatusChanged();
    // dbShotId is the local shots.id, 0 when the upload had no local row.
    void uploadSucceededForShot(qint64 dbShotId, const QString& visualizerId, const QString& url,
                                qint64 sentSeq, qint64 sentValuesId);
    // A send ShotUploads made is over, after its last attempt: an empty error and
    // skip reason mean it was uploaded, updated, or had nothing to send.
    void savedShotFinished(qint64 shotId, const QString& error, const QString& skipReason);
    void accountConnectFinished(AccountLink::Error error);
    void connectingChanged();
    // Server validation refused a bag edit-push (HTTP 422, e.g. a rename colliding
    // with an existing roaster+name+roast_date). Not retried; local values stay.
    // bagName because a 422 can fire from the retry drain long after the edit
    // (add-bag-detail-editing).
    void bagPushRejected(qint64 localBagId, const QString& bagName, const QString& message);
    // One queued shot needs nothing further — repaired, already correct, or gone
    // from visualizer.coffee. The caller clears its bean_repair_pending flag.
    void beanRepairSettled(qint64 shotId);
    // The bean-repair pass ended. `repaired` counts shots corrected; `complete`
    // is false when anything was left queued, which only happens on a real
    // failure — the shots stay flagged and a later boot retries them.
    void beanRepairFinished(int repaired, bool complete);

private slots:
    void onUploadFinished(QNetworkReply* reply);
    void onUpdateFinished(QNetworkReply* reply, const QString& visualizerId);

private:
#ifdef DECENZA_TESTING
    friend class tst_DbMigration;
    std::function<void()> m_afterPayloadRead;
#endif
    // PATCH `fields` (VisualizerSync::Field bits) of an already-uploaded shot;
    // false if nothing was sent.
    bool updateShotOnVisualizer(const QString& visualizerId, const ShotProjection& shotData, quint32 fields,
                                const QString& visualizerBagId);
    // False if nothing was sent (unreadable or ineligible shot, no account).
    bool uploadShotFromHistory(const ShotProjection& shotData);
    // Ends this attempt of the job's send with `outcome` (ShotUploads may retry it).
    void endAttempt(qint64 shotId, Outcome outcome, int httpStatus = 0);
    void setUploading(bool uploading);
    // True when the job's failed attempt is left for sendFinished to announce (ShotUploads may retry it).
    bool jobAttemptMayRetry(Outcome outcome, const QString& visualizerId = QString()) const;
    // Clears the fields the running job sent from the shot's unsent edits, if
    // their seq was read.
    void clearJobDirty();
    // Records a failure as the running job's result; a PATCH failure only when it
    // is the job's own.
    void noteJobFailure(const QString& message, const QString& visualizerId = QString());

    QByteArray buildMultipartData(const QByteArray& jsonData, const QString& boundary);
    struct HistoryCheck;
    void checkHistoryPage(const std::shared_ptr<HistoryCheck>& check, int page);
    QString authHeader() const;
    QString account() const override;
    bool acceptShotReply(const QNetworkReply* reply) const;
    bool sameAccount(const QNetworkReply* reply) const;
    bool currentReply(const QNetworkReply* reply) const;

    QString tr_(const char* key, const char* fallback) const;

    static QJsonObject buildAppInfoJson();
    static QJsonObject buildProfileSettings(const Profile* profile);
    bool validateUpload(const ShotProjection& shot);
    void sendUpload(const QByteArray& jsonData);


    // Serial: one request in flight at a time.
    void sendNextBeanRepair();
    void sendBeanRepairPatch(const BeanRepair& repair);
    // The names-free half of the repair, for a shot whose local bean fields are
    // incomplete: clears the borrowed canonical link and asserts nothing else.
    void sendCanonicalClearOnly(const BeanRepair& repair);
    // Statuses that cannot differ per shot (429, 401) — retrying the queue
    // against them is guaranteed waste, so the pass stops. 403 is NOT one of
    // them on the PATCH (it is an ownership verdict there) but IS treated as
    // one on the GET, which authorizes nothing; see both call sites.
    static bool isBeanRepairFatalStatus(int status);
    void abandonBeanRepairPass(int status);
    void scheduleNextBeanRepair();
    // Every bean-repair request, GET and PATCH alike, is spaced through here, so a
    // repaired shot's two requests do not go back to back.
    void scheduleBeanRepairRequest(std::function<void()> send);
    // Pure, so the rule behind every write this pass makes is unit-tested
    // (tst_coffeebags).
public:
    enum class BeanRepairAction { AlreadyCorrect, NeedsPatch };
    static BeanRepairAction decideBeanRepair(const QString& remoteBrand, const QString& remoteType,
                                             const QString& localBrand, const QString& localType);

    // What a queued shot can actually have done to it, decided from the read
    // rather than from the local row alone — `remoteHasCoffeeBag` is only
    // knowable after the GET. Pure, so the rule that decides whether this pass
    // writes to a user's account at all is unit-testable without a network.
    enum class BeanRepairPlan {
        RestoreNames,         // complete local names: compare, and PATCH on a real difference
        ClearCanonicalOnly,   // no complete names, no server bag: drop the borrowed link
        NothingToDo,          // no complete names, but a server bag re-derives the link anyway
    };
    static BeanRepairPlan planBeanRepair(bool remoteHasCoffeeBag,
                                         const QString& localBrand, const QString& localType);

    // Whether the shot the server returned has a coffee_bag. Three states, not a
    // bool: "we could not read the field" must not collapse into "no bag",
    // because that is the answer that licenses a write.
    enum class RemoteBagState { Absent, Present, Unreadable };
    static RemoteBagState remoteCoffeeBagState(const QJsonObject& remote);

    // What the upload read-back does with the Visualizer bag the parser filed the
    // shot under (`serverBagId`, non-empty), given the shot's bag and the bean the
    // shot recorded. Pure, so the rule that a bag keeps its link is unit-tested.
    enum class ReadBack {
        Enrich,                // the bag's own Visualizer bag
        LinkBagToServerBag,    // the bag's first link, and the server bag matches it
        RelinkShotToOwnBag,    // the shot goes to the bag's own Visualizer bag; the bag keeps its link
        FindOrCreateMatching,  // the bag's first link, and the server bag holds older values
    };
    static ReadBack decideReadBack(const QVariantMap& bag, const QString& serverBagId, const QVariantMap& uploaded);

    // The coffee_bags fields a bag's link writes. `seen` replaces its record of
    // what Visualizer holds; null leaves that record alone.
    static QVariantMap bagSyncFields(const QString& visualizerBagId, const QString& visualizerRoasterId,
                                     const QVariantMap* seen);
    // A first link establishes identity. The first pull may fill other
    // blanks without replacing the user's existing details.
    static QVariantMap firstLinkFields(const QVariantMap& bag, const QString& visualizerBagId,
                                       const QString& visualizerRoasterId);
    // What a found bag is recorded as holding when a bag adopts it: only the
    // values both sides agree on, and its archive state. So the push sends what
    // is set here and differs, and moves the archive state to match the bag
    // here, but never clears a value only Visualizer holds; a pull fills that in
    // here while the bag is in use on both sides. The name matched the way
    // Visualizer matches, so it is seen as the bag's own: pushing a case or
    // spacing difference would rename that bag and rewrite every shot linked
    // to it (coffee_bag.rb:27).
    static QVariantMap adoptedBagSeen(const QJsonObject& remote, const QVariantMap& bag);
    // Links `bag` to `remote`, the Visualizer bag found matching it, inside a
    // transaction the caller owns (CoffeeBagStorage::AdoptTwin). The bag is left
    // push-pending for retrySyncPendingBags to send.
    static bool adoptBagInTransaction(QSqlDatabase& db, const QVariantMap& bag, const QJsonObject& remote,
                                      const QString& roasterId);
    static void logBagAdopted(qint64 bagId, const QString& visualizerBagId);
    // The coffee_bag object that creates a bag's Visualizer bag: its roast day
    // as Visualizer reads it, and archived when the bag is finished.
    static QJsonObject buildBagCreateBody(const QVariantMap& bag, const QString& roasterId, const QDateTime& now);
    // Writes a bag's sync fields. When they give it a new Visualizer bag, every
    // other uploaded shot of the bag is marked to send its link, so a shot sent
    // unlinked while the bag had none follows it on its next update.
    static bool persistBagFieldsStatic(QSqlDatabase& db, qint64 localBagId, const QVariantMap& fields,
                                       qint64 linkedShotId);
    // persistBagFieldsStatic's write, inside a transaction the caller owns.
    static bool writeBagFieldsInTransaction(QSqlDatabase& db, qint64 localBagId, const QVariantMap& fields,
                                            qint64 linkedShotId);
    // Whether a reconciliation PATCH may still link the shot to `bagId`'s
    // Visualizer bag: the user may have moved the shot to another bag since, and
    // that update carries the shot's link. Moved too when the shot is gone.
    enum class ShotLinkCheck { Send, Moved, Unreadable };
    static ShotLinkCheck checkShotLinkStatic(QSqlDatabase& db, qint64 dbShotId, qint64 bagId);

    // Pages of a list read in one pass (100 items each).
    static constexpr int kMaxListPages = 50;
private:
    QVector<BeanRepair> m_beanRepairQueue;
    int m_beanRepairDone = 0;      // names restored and verified
    int m_beanRepairCleared = 0;   // borrowed canonical link dropped
    int m_beanRepairDeclined = 0;  // nothing written, by design
    // Something went wrong and the affected shots stay queued: an unreadable
    // response, a malformed entry, a failed PATCH. The only reason a pass ends
    // with work left, so `beanRepairFinished`'s `complete` flag is its negation.
    bool m_beanRepairFailed = false;
    // A queue snapshot arrived mid-pass and was dropped. The shots stay flagged,
    // but only a re-drain sees them before the next launch. Not "re-drain whenever
    // a pass ends": that loops forever if a flag clear fails.
    bool m_beanRepairMissedWork = false;
    bool m_beanRepairRunning = false;

    // --- Coffee Management sync (bean-bag-inventory) ---
    static bool confirmsShotBag(const QJsonObject& saved, const QString& shotId, const QString& expected);
    void syncCoffeeBagAfterUpload(const ShotProjection& sent, const QString& visualizerShotId, qint64 valuesId);
    void reconcileShotBag(qint64 dbShotId, const QString& visualizerShotId, const QVariantMap& bag,
                          const QVariantMap& uploaded, const QJsonObject& shot);
    // The read-back filed the shot under the server bag, but the bag has its own
    // Visualizer bag: link the shot to that one. A refused link (that bag is
    // gone) drops the bag's link and links it afresh.
    void relinkShotToOwnBag(qint64 dbShotId, const QString& visualizerShotId, const QVariantMap& bag,
                            const QString& serverBagId, const QString& serverRoasterId,
                            const QVariantMap& uploaded);
    // Each PATCH that links the shot goes through this: `send` runs only while
    // the shot is still `localBagId`'s, read after the queued writes.
    void whenShotStillOnBag(qint64 dbShotId, qint64 localBagId, std::function<void()> send);
    // `done` is not called when the link is not sent (see whenShotStillOnBag).
    void linkShotToVisualizerBag(qint64 dbShotId, qint64 localBagId, const QString& visualizerShotId,
                                 const QString& visualizerBagId,
                                 std::function<void(bool linked, bool refused)> done);
    void keepShotLinkUnsent(qint64 dbShotId);
    // A bag's first link: the Visualizer bag matching its current roaster, name
    // and roast date, found or created, with the shot linked there. The bag the
    // upload landed in is left alone.
    void linkBagToMatchingVisualizerBag(qint64 dbShotId, const QString& visualizerShotId, const QVariantMap& bag);
    using BagFound = std::function<void(const QString& id, const QJsonObject& remote, bool failed)>;
    void findVisualizerBag(const QVariantMap& bag, const QString& roasterId, int page,
                           QStringList candidates, BagFound done);
    void checkBagCandidates(const QVariantMap& bag, const QString& roasterId, QStringList candidates, BagFound done);
    // Links the bag to a found Visualizer bag and pushes its values that differ there.
    void adoptVisualizerBag(qint64 dbShotId, const QString& visualizerShotId, const QVariantMap& bag,
                            const QString& foundId, const QString& roasterId, const QJsonObject& remote);
    void createVisualizerBag(qint64 dbShotId, const QString& visualizerShotId, const QVariantMap& bag,
                             const QString& roasterId);
    // GET the server bag and PATCH only the descriptive fields it left blank
    // (origin/region/producer/etc. + lifecycle + canonical link). Never touches
    // server-managed name/roast_date/roast_level, and never clobbers a value the
    // user set on visualizer.coffee. 404 → bag deleted mid-flight, clear local id.
    void enrichRemoteBag(const QString& serverBagId, const QVariantMap& bag);
    void verifyFirstLink(qint64 shotId, const QString& remoteShot, const QVariantMap& bag,
                         const QString& id, const QString& roasterId);
    void fillBagBlanks(const QString& serverBagId, const QVariantMap& bag, const QJsonObject& remote);
    // Best-effort verified-roaster badge: link the server-created roaster to its
    // canonical when blank (the badge is cosmetic, so failures are ignored).
    void fillRoasterLink(const QString& roasterId, const QString& canonicalRoasterId, const QJsonObject& roaster);
    void enrichRemoteRoaster(const QString& roasterId, const QString& canonicalRoasterId);
    // PATCH the shot's canonical_coffee_bag_id (not CM-gated). Canonical-only
    // mode: attaches a known coffee to a shot with no personal bag.
    void linkShotCanonical(qint64 dbShotId, qint64 localBagId, const QString& visualizerShotId,
                           const QString& canonicalId);
    // nullopt means a failed lookup. Empty success leaves the roaster alone
    // when Coffee Management has not been confirmed.
    using RoasterResult = std::optional<QString>;
    void resolveRoasterId(const QString& roasterName, const QString& canonicalRoasterId,
                          std::function<void(RoasterResult)> onResolved, int page = 1);
    // PATCH /api/coffee_bags/:visualizerBagId with the descriptive fields, plus
    // roaster_id when `roasterId` differs from the bag's stored one (rename).
    // Persists the new visualizerRoasterId on a roaster change. 403 → not premium
    // (NoCoffeeManagement); 404 → remote bag deleted, id left stale and re-created
    // on the next shot upload.
    void patchRemoteBag(const QVariantMap& bag, const QString& roasterId);
    // `seen` replaces the bag's record of what Visualizer holds (a newly linked bag).
    // `linkedShotId` is the upload that set the link, already linked by its caller.
    void persistBagSyncIds(qint64 localBagId, const QString& visualizerBagId,
                           const QString& visualizerRoasterId, qint64 linkedShotId,
                           const QVariantMap* seen = nullptr);
    // One background write of coffee_bags fields (bagSyncFields' shape), by
    // persistBagFieldsStatic.
    void persistBagFields(qint64 localBagId, const QVariantMap& fields, qint64 linkedShotId);
    // Coalesce edits until the previous acknowledgement is committed.
    QSet<qint64> m_pushingBags;
    QSet<qint64> m_resendBags;
    void finishBagPush(qint64 id, const QString& expectedId, const QVariantMap& accepted = {},
                       const QString& roaster = {});
    void releaseBagPush(qint64 id);

    // Single mutation point for m_cmState, so every CM-probe transition is logged
    // old->new. No-op when the state is unchanged.
    void setCmState(CmState state);

    Settings* m_settings;
    QNetworkAccessManager* m_networkManager;
    DE1Device* m_device = nullptr;
    TranslationManager* m_translationManager = nullptr;
    bool m_uploading = false;
    bool m_connecting = false;
    QString m_lastUploadStatus;
    CmState m_cmState = CmState::Unknown;
    QString m_localDbPath;
    ShotHistoryStorage* m_storage = nullptr;
    // The shot ShotUploads is sending, from its first attempt until sendFinished; 0 when idle.
    qint64 m_jobShotId = 0;
    Send m_jobHow = Send::UploadOrUpdate;
    QString m_jobError;
    QString m_jobSkipReason;
    // The visualizer id that job is PATCHing.
    QString m_jobVisualizerId;
    void noteShotPush(qint64 id) { m_shotPushGeneration[id] = ++m_lastShotPush; }
    quint64 m_lastShotPush = 0;
    QHash<qint64, quint64> m_shotPushGeneration;
    QHash<qint64, quint64> m_bagPushGeneration;
    QElapsedTimer m_apiPaceClock;
    qint64 m_nextApiSlotMs = 0;
    // The fields that job sends, and the shot's visualizer_dirty_seq when it was
    // read (-1 if unread): a success clears those fields only if no edit landed since.
    quint32 m_jobFields = 0;
    qint64 m_jobDirtySeq = -1;
    qint64 m_jobValuesId = 0;
    // The send already re-uploaded after a PATCH 404 (at most once).
    bool m_jobRelinked = false;
    // Snapshot sent by POST or PATCH, retained for read-back and link repair.
    ShotProjection m_jobShot;
    QString m_jobSentBagLink;

};
