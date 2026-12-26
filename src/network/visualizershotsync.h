#pragma once

#include "visualizersync.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QObject>
#include <QString>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <functional>
#include <optional>

class BeanBaseClient;
class CoffeeBagStorage;
class QNetworkAccessManager;
class Settings;
class ShotHistoryStorage;
class VisualizerUploader;

// Brings edits made on visualizer.coffee back to Decenza (visualizer-two-way-sync):
//  - shots: every shot changed there since the last pass (GET /api/shots with
//    updated_after) that is linked to a local shot is read, and the fields
//    VisualizerSync::shotPullChanges selects are written locally;
//  - coffee bags: the bag list gives every bag's archive state
//    (VisualizerSync::bagArchivePullChanges); each bag still in inventory is
//    read for fields changed there (VisualizerSync::bagFieldPullChanges) and a
//    photo either side lacks (downloaded into, or uploaded from, the cache).
// Edits flow the other way through VisualizerUploader. A pass runs at startup,
// every kPassIntervalMs and on account connect; a screen showing a shot or bags
// refreshes them at once. Only while Visualizer is on and automatic update is
// on — the setting that already means "keep Visualizer and Decenza in step".
// Requests go through VisualizerUploader::paceApiRequest and share its account.
class VisualizerShotSync : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("VisualizerShotSync is created in C++ and reached via MainController")

public:
    VisualizerShotSync(VisualizerUploader* uploader, ShotHistoryStorage* shots, CoffeeBagStorage* bags,
                       BeanBaseClient* beanbase, QNetworkAccessManager* networkManager, Settings* settings,
                       QObject* parent = nullptr);

    // Starts a pass unless one is running or sync is off.
    void start();

    // A screen is about to show these: read them from Visualizer now rather
    // than at the next pass. No-ops when sync is off or the item is not linked.
    Q_INVOKABLE void refreshShot(qint64 shotId);
    Q_INVOKABLE void refreshBag(qint64 bagId);
    // The bag half of a pass (archive state of every bag, then the bags in use).
    Q_INVOKABLE void refreshBags();

    // Screens refresh what they show on open, so the background pass can be
    // slow. An idle pass costs the shot list, the bag list and one read per
    // synced bag in inventory.
    static constexpr int kPassIntervalMs = 30 * 60 * 1000;
    static constexpr qint64 kFirstPassWindowSecs = 14 * 24 * 3600;
    // A screen asking again within this re-reads nothing: each bag pass costs a
    // request per bag in use.
    static constexpr qint64 kBagRefreshMinIntervalMs = 3 * 60 * 1000;

private:
#ifdef DECENZA_TESTING
    friend class tst_DbMigration;
#endif
    using ShotToRead = VisualizerSync::ShotLink;
    using Completion = std::function<void(const QString&)>;
    enum class Resolution { Ready, Renamed, Conflict, Retry };
    using Resolved = std::function<void(Resolution)>;
    QString account() const;
    bool current(const QString& user) const;
    void ensureBag(const QString& id, Resolved done, bool forShot = true);
    void fetchIdentity(const QString& path, const QString& id, const QString& user,
                       std::function<void(const QJsonObject&, bool)> done);
    void fetchRoaster(const QString& id, const QString& user, std::function<void(const QJsonObject&, bool)> done);
    void applyBagDetail(qint64 localId, const QJsonObject& detail, bool withArchive, quint64 generation, Resolved done);
    void importNextBag();
    void applyShot(ShotToRead shot, const QJsonObject& remote, const QString& user,
                   quint64 generation, Completion done);
    struct BagLookup {
        QList<Resolved> callbacks;
        bool forShot = false;
    };
    QHash<QPair<QString, QString>, BagLookup> m_resolving;
    QHash<QString, Resolution> m_resolvedThisPass;
    struct ReadDetail {
        QString remoteId;
        quint64 generation;
        QString imageUrl;
    };
    QHash<qint64, ReadDetail> m_readDetails;
    QHash<QString, QJsonObject> m_roasters;
    QStringList m_importQueue;
    std::optional<QSet<QString>> m_seenBags; // loadSeenBags() at this pass
    QSet<QString> m_activeBags;              // what this pass will record
    QSet<QString> m_unlinkedNames;           // bags here with no Visualizer bag, by visualizerNameKey
    QSet<QString> m_maybeHere;               // Visualizer bags named like one of those
    void noteIdentity(const QString& example);
    int m_renamed = 0;
    int m_moved = 0;
    int m_skipped = 0;
    int m_imported = 0;
    int m_linked = 0;
    int m_leftThere = 0;
    QElapsedTimer m_lastAssignmentLog;
    QString m_example;
    QString m_lastRecipeMatch;
    bool m_reportedRecipeMatch = false;
    QElapsedTimer m_recipeMatchLog;
    struct BagToRead {
        qint64 bagId;
        QString visualizerBagId;
        QString beanBaseId;
        bool inInventory;
        // archived_at as last seen on Visualizer, when it has been seen at all.
        std::optional<QString> seenArchivedAt = std::nullopt;
    };

    struct Failure {
        QString message;
        int repeats = 0;
    };

    bool enabled() const;
    qint64 loadCursor() const;
    void saveCursor(qint64 cursor) const;
    // The bags active on Visualizer at the last completed pass; nullopt before
    // the account's first. The API gives a bag no creation date, so a bag is
    // new only by its absence here.
    std::optional<QSet<QString>> loadSeenBags() const;
    void saveSeenBags() const;
    // On Visualizer before this pass: linked to a matching bag here, never imported.
    bool isOldBag(const QString& id) const { return !m_seenBags || m_seenBags->contains(id); }
    void paced(std::function<void()> send);

    void fetchListPage(int page);
    void lookUpLinkedShots();
    void applyNextShot();
    // GETs one shot and applies it, then done(failure): an empty
    // failure means read and saved, gone there, or skipped for a push since.
    void readShot(const ShotToRead& shot, Completion done);
    void finishShots(bool complete, const QString& failure);
    void startBags();
    void fetchBagListPage(int page);
    void applyBagArchiveState();
    void readNextBag();
    // GETs one bag and applies it (archive state too when `withArchive`).
    void readBag(const BagToRead& bag, bool withArchive, Completion done);
    void syncBagPhoto(const BagToRead& bag, const QString& remoteImageUrl, std::function<void()> done);
    void endPass();
    void noteFailure(Failure* failure, const QString& message);
    void noteRecovered(Failure* failure);

    VisualizerUploader* m_uploader;
    ShotHistoryStorage* m_shots;
    CoffeeBagStorage* m_bags;
    BeanBaseClient* m_beanbase;
    QNetworkAccessManager* m_networkManager;
    Settings* m_settings;
    QTimer m_timer;

    bool m_running = false;
    QString m_passAccount;  // the account a pass started on
    qint64 m_cursor = 0;
    qint64 m_newestChange = 0;
    qint64 m_listCount = -1;  // paging.count on the first list page
    bool m_incompleteShots = false;
    bool m_deferred = false;
    QSet<QString> m_changedIds;
    QHash<QString, QJsonObject> m_pageShots;
    QString m_listOwner;
    int m_nextPage = 0;
    quint64 m_pageGeneration = 0;
    QElapsedTimer m_listClock;
    QList<qint64> m_fullRequests;
    qsizetype m_recheckedCount = 0;   // of m_changedIds, those in the cursor's own second
    QList<ShotToRead> m_shotQueue;
    QList<BagToRead> m_bagQueue;
    QHash<QString, QString> m_remoteArchivedAt;  // Visualizer bag id -> archived_at ("" = active)
    QHash<qint64, quint64> m_bagGenerationAtList;  // bag push generation when the bag list was read
    QElapsedTimer m_lastBagPass;
    int m_shotsRead = 0;
    bool m_photoUploadRefused = false;
    Failure m_shotFailure;
    Failure m_bagFailure;
    Failure m_photoFailure;
};
