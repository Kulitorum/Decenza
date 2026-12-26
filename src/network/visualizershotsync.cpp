#include "visualizershotsync.h"

#include "core/appsettings.h"
#include "core/dbutils.h"
#include "core/diagnosticlogging.h"
#include "core/logfields.h"
#include "core/settings.h"
#include "core/settings_upload.h"
#include "core/settings_visualizer.h"
#include "history/coffeebagstorage.h"
#include "history/shothistorystorage.h"
#include "beanbaseclient.h"
#include "visualizershotlist.h"
#include "visualizersync.h"
#include "visualizeruploader.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHttpMultiPart>
#include <QMimeDatabase>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QSqlQuery>


namespace {
// Replay the normal first-pass window once on upgrade, including corrections
// the old cursor acknowledged without reading their bag assignment.
const QString kCursorKey = QStringLiteral("visualizer/pullCursorWithBags");
const QString kCursorAccountKey = QStringLiteral("visualizer/pullCursorWithBagsAccount");
const QString kSeenBagsKey = QStringLiteral("visualizer/seenBags");
const QString kSeenBagsAccountKey = QStringLiteral("visualizer/seenBagsAccount");
}

VisualizerShotSync::VisualizerShotSync(VisualizerUploader* uploader, ShotHistoryStorage* shots,
                                       CoffeeBagStorage* bags, BeanBaseClient* beanbase,
                                       QNetworkAccessManager* networkManager, Settings* settings,
                                       QObject* parent)
    : QObject(parent)
    , m_uploader(uploader)
    , m_shots(shots)
    , m_bags(bags)
    , m_beanbase(beanbase)
    , m_networkManager(networkManager)
    , m_settings(settings)
{
    m_listClock.start();
    m_timer.setInterval(kPassIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &VisualizerShotSync::start);
    m_timer.start();
}

bool VisualizerShotSync::enabled() const
{
    return m_settings->visualizer()->visualizerActive() && m_settings->upload()->autoUpdate()
        && !m_settings->value("visualizer/username").toString().isEmpty()
        && !m_settings->value("visualizer/password").toString().isEmpty();
}

// The cursor is the newest updated_at a completed pass has seen, kept per
// account so signing in to another one starts that account afresh.
qint64 VisualizerShotSync::loadCursor() const
{
    AppSettings s;
    if (s.value(kCursorAccountKey).toString() == m_passAccount && s.contains(kCursorKey))
        return s.value(kCursorKey).toLongLong();
    const qint64 first = QDateTime::currentSecsSinceEpoch() - kFirstPassWindowSecs;
    if (s.value("visualizer/pullCursorAccount").toString() == m_passAccount && s.contains("visualizer/pullCursor"))
        return qMin(first, s.value("visualizer/pullCursor").toLongLong());
    return first;
}

void VisualizerShotSync::saveCursor(qint64 cursor) const
{
    // A pass that outlived its account (the user signed in to another one
    // meanwhile) must not hand its cursor to the new account.
    if (m_settings->value("visualizer/username").toString() != m_passAccount) {
        DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "account changed during the pass - its cursor is dropped";
        return;
    }
    AppSettings s;
    s.setValue(kCursorAccountKey, m_passAccount);
    s.setValue(kCursorKey, cursor);
}

std::optional<QSet<QString>> VisualizerShotSync::loadSeenBags() const
{
    AppSettings s;
    if (s.value(kSeenBagsAccountKey).toString() != m_passAccount)
        return std::nullopt;
    const QStringList ids = s.value(kSeenBagsKey).toStringList();
    return QSet<QString>(ids.cbegin(), ids.cend());
}

void VisualizerShotSync::saveSeenBags() const
{
    if (loadSeenBags() == m_activeBags)
        return;
    AppSettings s;
    s.setValue(kSeenBagsAccountKey, m_passAccount);
    s.setValue(kSeenBagsKey, QStringList(m_activeBags.cbegin(), m_activeBags.cend()));
}

void VisualizerShotSync::paced(std::function<void()> send)
{
    m_uploader->paceApiRequest(this, std::move(send));
}

void VisualizerShotSync::start()
{
    if (m_running || !enabled() || !m_shots || !m_shots->isReady())
        return;
    if (m_uploader->rateLimitWait() > 0) return;   // waiting out a 429: the next pass runs
    m_running = true;
    m_passAccount = m_settings->value("visualizer/username").toString();
    m_cursor = loadCursor();
    m_newestChange = m_cursor;
    m_listCount = -1;
    m_incompleteShots = false;
    m_deferred = false;
    m_changedIds.clear();
    m_listOwner.clear();
    m_recheckedCount = 0;
    m_shotQueue.clear();
    m_bagQueue.clear();
    m_shotsRead = 0;
    paced([this]() { fetchListPage(1); });
}

void VisualizerShotSync::fetchListPage(int page)
{
    if (!current(m_passAccount)) return endPass();
    // Full lists have additional rolling limits per IP (10/min, 50/10 min).
    // Do not reserve the shared upload pacer while waiting for this budget.
    const auto now = m_listClock.elapsed();
    while (!m_fullRequests.isEmpty() && now - m_fullRequests.first() >= 600000)
        m_fullRequests.removeFirst();
    qint64 wait = m_uploader->rateLimitWait();
    if (m_fullRequests.size() >= 10)
        wait = qMax(wait, m_fullRequests.at(m_fullRequests.size() - 10) + 60000 - now);
    if (m_fullRequests.size() >= 50)
        wait = qMax(wait, m_fullRequests.first() + 600000 - now);
    if (wait > 0) {
        QTimer::singleShot(int(wait), this, [this, page] { paced([this, page] { fetchListPage(page); }); });
        return;
    }
    m_fullRequests.append(now);
    m_pageGeneration = m_uploader->lastShotPush();
    const QString path = QStringLiteral("/api/shots?full=1&updated_after=%1&sort=updated_at&items=100&page=%2")
                             .arg(m_cursor).arg(page);
    QNetworkReply* reply = m_networkManager->get(m_uploader->makeApiJsonRequest(path));
    connect(reply, &QNetworkReply::finished, this, [this, reply, page]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            finishShots(false, QStringLiteral("changed-shot list: %1")
                                   .arg(m_uploader->apiErrorMessage(status, body, reply->errorString())));
            return;
        }
        if (!current(m_passAccount)) return endPass();
        QJsonArray rows;
        const auto result = VisualizerShotList::parseEnvelope(body, rows);
        if (!result.completeFor(page, 100)
            || (page > 1 && m_listOwner != result.account)) {
            finishShots(false, QStringLiteral("changed-shot list unreadable"));
            return;
        }
        if (page == 1) m_listOwner = result.account;
        // Pages are offsets into a list that moves while it is read. A row
        // added (a shot changed meanwhile) only repeats one; a row deleted there
        // shifts one past unseen, behind a cursor that would then skip it — so a
        // shrinking list ends the pass without advancing the cursor.
        const qint64 count = result.count;
        if (page == 1)
            m_listCount = count;
        else if (count < m_listCount) {
            DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "changed-shot list shrank mid-pass - reread next pass";
            finishShots(false, QString());
            return;
        }
        m_pageShots.clear();
        for (const auto& item : rows) {
            const auto shot = item.toObject();
            const QString id = shot.value("id").toString();
            const auto updated = shot.value("updated_at").toInteger();
            if (shot.value("user_id").toString() != result.account) {
                finishShots(false, QStringLiteral("changed-shot list has inconsistent ownership"));
                return;
            }
            if (id.isEmpty() || updated <= 0 || !shot.contains("bean_type") || !shot.contains("bean_brand")) {
                m_incompleteShots = true;
                continue;
            }
            if (m_changedIds.contains(id)) continue;
            m_changedIds.insert(id);
            m_pageShots.insert(id, shot);
            m_newestChange = qMax(m_newestChange, updated);
            if (updated <= m_cursor) ++m_recheckedCount;
        }
        m_nextPage = page < result.totalPages ? page + 1 : 0;
        // Offset pages can overlap even if their counts agree.
        if (!m_nextPage && m_changedIds.size() < count) m_deferred = true;
        lookUpLinkedShots();
    });
}

void VisualizerShotSync::lookUpLinkedShots()
{
    if (m_pageShots.isEmpty()) return applyNextShot();
    const QString dbPath = m_shots->databasePath();
    const QStringList ids = m_pageShots.keys();
    QPointer<VisualizerShotSync> self(this);
    m_shots->runAfterQueuedWrites([self, dbPath, ids]() {
        QHash<QString, ShotToRead> linked;
        bool ok = false;
        withTempDb(dbPath, "viz_pull_ids", [&](QSqlDatabase& db) {
            ok = ShotHistoryStorage::shotIdsForVisualizerIdsStatic(db, ids, &linked);
        });
        QMetaObject::invokeMethod(qApp, [self, ids, linked, ok]() {
            if (!self) return;
            if (!ok) {
                self->finishShots(false, QStringLiteral("linked shots unreadable"));
                return;
            }
            // Changed shots that are not linked here belong to another app or
            // device; the recovery import is how those come in.
            for (const QString& id : ids)
                if (linked.contains(id))
                    self->m_shotQueue.append(linked.value(id));
            self->applyNextShot();
        }, Qt::QueuedConnection);
    });
}

// One page of metadata at a time. A later push invalidates only its shot.
void VisualizerShotSync::applyNextShot()
{
    if (!current(m_passAccount)) return endPass();
    while (!m_shotQueue.isEmpty()) {
        const auto link = m_shotQueue.takeFirst();
        const auto generation = m_uploader->shotPushGeneration(link.shotId);
        if (generation > m_pageGeneration) {
            m_deferred = true;
            continue;
        }
        applyShot(link, m_pageShots.take(link.visualizerId), m_passAccount, generation,
                  [this, generation, id = link.shotId](const QString& failure) {
            if (!failure.isEmpty()) return finishShots(false, failure);
            if (generation != m_uploader->shotPushGeneration(id)) m_deferred = true;
            else ++m_shotsRead;
            applyNextShot();
        });
        return;
    }
    m_pageShots.clear();
    if (m_nextPage)
        paced([this] { fetchListPage(m_nextPage); });
    else if (m_incompleteShots)
        finishShots(false, QStringLiteral("changed-shot list has incomplete shot data"));
    else
        finishShots(!m_deferred, {});
}

void VisualizerShotSync::readShot(const ShotToRead& shot, Completion done)
{
    const QString user = account();
    paced([this, shot, user, ownedDone = std::move(done)]() {
        if (!current(user)) {
            ownedDone(QStringLiteral("shot sync stopped"));
            return;
        }
        const quint64 generation = m_uploader->shotPushGeneration(shot.shotId);
        // essentials drops the chart data (shots_controller.rb, with_data).
        QNetworkReply* reply = m_networkManager->get(
            m_uploader->shotMetadataRequest(shot.visualizerId));
        connect(reply, &QNetworkReply::finished, this, [this, reply, shot, user, ownedDone, generation]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (status == 404) {
                DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "shot" << shot.shotId << "is gone from Visualizer";
                ownedDone(QString());
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                ownedDone(QStringLiteral("shot %1: %2").arg(DecenzaLog::field(shot.visualizerId),
                     m_uploader->apiErrorMessage(status, body, reply->errorString())));
                return;
            }
            QJsonParseError parseError{};
            const QJsonObject remote = QJsonDocument::fromJson(body, &parseError).object();
            if (parseError.error != QJsonParseError::NoError || remote.value("id").toString() != shot.visualizerId) {
                ownedDone(QStringLiteral("shot %1 unreadable").arg(DecenzaLog::field(shot.visualizerId)));
                return;
            }
            applyShot(shot, remote, user, generation, ownedDone);
        });
    });
}

QString VisualizerShotSync::account() const
{
    return m_settings->value("visualizer/username").toString();
}

bool VisualizerShotSync::current(const QString& user) const
{
    return enabled() && account() == user && (!m_running || m_passAccount == user);
}

void VisualizerShotSync::applyShot(ShotToRead shot, const QJsonObject& remote, const QString& user,
                                   quint64 generation, Completion done)
{
    if (!current(user) || m_uploader->shotPushGeneration(shot.shotId) != generation) {
        done(QString());
        return;
    }
    shot.remoteBrand = remote.value("bean_brand").toString();
    shot.remoteType = remote.value("bean_type").toString();
    const QString id = VisualizerSync::remoteId(remote.value("coffee_bag_id"));
    if (m_bags && m_uploader->bagPullAllowed() && !id.isEmpty() && !VisualizerSync::remoteId(shot.fromBag).isEmpty()) {
        shot.confirmed = id == shot.fromBag;
        if (!shot.confirmed) shot.toBag = id;
    }

    QPointer<VisualizerShotSync> self(this);
    auto apply = [self, shot, user, generation, values = VisualizerSync::remoteShotValues(remote),
                  ownedDone = std::move(done)](Resolution result) {
        if (!self) return;
        if (!self->current(user) || self->m_uploader->shotPushGeneration(shot.shotId) != generation) {
            ownedDone(QString());
            return;
        }
        ShotToRead link = shot;
        if (result != Resolution::Ready || !self->m_uploader->bagPullAllowed())
            link.toBag.clear();
        self->m_shots->requestApplyVisualizerPull(link, values,
            [self, shot, result, ownedDone](bool ok, bool moved, const QString& recipeMatch) {
            if (!self) return;
            // Keep one example independent of routine assignment summaries.
            if (ok && !recipeMatch.isEmpty() && !self->m_reportedRecipeMatch
                && (!self->m_recipeMatchLog.isValid() || self->m_recipeMatchLog.elapsed() >= 60000)) {
                const QString example = QStringLiteral("shot=%1 source=%2 requested=%3 %4")
                    .arg(shot.shotId).arg(DecenzaLog::field(shot.fromBag), DecenzaLog::field(shot.toBag), recipeMatch);
                if (example != self->m_lastRecipeMatch) {
                    self->m_lastRecipeMatch = example;
                    self->m_reportedRecipeMatch = self->m_running;
                    self->m_recipeMatchLog.start();
                    DIAG_INFO(VISUALIZER, "VisualizerShotSync") << "Recipe name matches a coffee label during sync of shot" << shot.shotId;
                    DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "recipe name match" << example;
                }
            }
            if (ok && !shot.toBag.isEmpty()) {
                const QString example = QStringLiteral("shot=%1 from=%2 to=%3 %4")
                    .arg(DecenzaLog::field(shot.visualizerId), DecenzaLog::field(shot.fromBag),
                         DecenzaLog::field(shot.toBag), moved ? QStringLiteral("moved") :
                         result == Resolution::Retry ? QStringLiteral("retry") :
                         result == Resolution::Conflict ? QStringLiteral("unresolved") : QStringLiteral("local-change"));
                if (self->m_running) {
                    if (moved) ++self->m_moved;
                    else ++self->m_skipped;
                }
                self->noteIdentity(example);
            }
            if (!ok || result == Resolution::Retry)
                ownedDone(QStringLiteral("shot or bag could not be synchronized"));
            else
                ownedDone(QString());
        });
    };
    if (shot.toBag.isEmpty())
        apply(Resolution::Ready);
    else
        ensureBag(shot.toBag, std::move(apply));
}

void VisualizerShotSync::refreshShot(qint64 shotId)
{
    // Waiting out a 429, the page shows what is stored here.
    if (shotId <= 0 || !enabled() || !m_shots || !m_shots->isReady() || m_uploader->rateLimitWait() > 0)
        return;
    const QString dbPath = m_shots->databasePath();
    const QString user = account();
    QPointer<VisualizerShotSync> self(this);
    m_shots->runAfterQueuedWrites([self, dbPath, shotId, user]() {
        ShotToRead shot;
        bool ok = false;
        withTempDb(dbPath, "viz_refresh_shot", [&](QSqlDatabase& db) {
            ok = ShotHistoryStorage::visualizerShotLinkStatic(db, shotId, &shot);
        });
        QMetaObject::invokeMethod(qApp, [self, shot, user, ok]() {
            if (!self || !self->current(user)) return;
            if (!ok) {
                DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "shot refresh lookup failed";
                return;
            }
            if (shot.visualizerId.isEmpty())
                return;
            self->readShot(shot, [self](const QString& failure) {
                if (self && !failure.isEmpty())
                    self->noteFailure(&self->m_shotFailure, failure);
            });
        }, Qt::QueuedConnection);
    });
}

void VisualizerShotSync::finishShots(bool complete, const QString& failure)
{
    if (complete) {
        // Advanced only over a complete pass: anything else is re-read whole
        // next time, which is safe because applying a pull twice writes nothing.
        if (m_newestChange > m_cursor)
            saveCursor(m_newestChange);
        // The cursor's own second comes back every pass (see fetchListPage), so
        // a pass that found only that has nothing to report.
        const qsizetype changed = m_changedIds.size() - m_recheckedCount;
        if (changed > 0)
            DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "pull:" << changed
                     << "shot(s) changed on Visualizer," << m_shotsRead << "linked here and read";
        noteRecovered(&m_shotFailure);
    } else if (!failure.isEmpty()) {
        // The bags would meet the same offline network or account refusal.
        noteFailure(&m_shotFailure, failure);
        endPass();
        return;
    }
    startBags();
}

void VisualizerShotSync::refreshBags()
{
    if (m_running || !enabled() || !m_shots || !m_shots->isReady())
        return;
    if (m_lastBagPass.isValid() && m_lastBagPass.elapsed() < kBagRefreshMinIntervalMs)
        return;
    m_running = true;
    m_passAccount = account();
    startBags();
}

void VisualizerShotSync::startBags()
{
    if (!m_bags || !m_uploader->bagPullAllowed()) {
        endPass();
        return;
    }
    const QString dbPath = m_shots->databasePath();
    QPointer<VisualizerShotSync> self(this);
    m_shots->runAfterQueuedWrites([self, dbPath]() {
        QList<BagToRead> bags;
        QSet<QString> unlinkedNames;
        QString error;
        withTempDb(dbPath, "viz_pull_bags", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            if (!q.exec("SELECT coffee_name FROM bags_current WHERE kind = 'coffee' AND IFNULL(visualizer_bag_id, '') = ''")) {
                error = q.lastError().text();
                return;
            }
            while (q.next())
                unlinkedNames.insert(VisualizerSync::visualizerNameKey(q.value(0).toString()));
            if (!q.exec("SELECT id, visualizer_bag_id, IFNULL(beanbase_id, ''), in_inventory, "
                        "json_type(visualizer_seen, '$.archived_at'), "
                        "IFNULL(json_extract(visualizer_seen, '$.archived_at'), '') FROM bags_current "
                        "WHERE IFNULL(visualizer_bag_id, '') != ''")) {
                error = q.lastError().text();
                return;
            }
            while (q.next())
                bags.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(),
                             q.value(3).toInt() != 0,
                             q.value(4).isNull() ? std::nullopt : std::optional<QString>(q.value(5).toString())});
        });
        QMetaObject::invokeMethod(qApp, [self, bags, unlinkedNames, error]() {
            if (!self) return;
            if (!error.isEmpty()) {
                self->noteFailure(&self->m_bagFailure, QStringLiteral("synced bags unreadable: %1").arg(error));
                self->endPass();
                return;
            }
            self->m_bagQueue = bags;
            self->m_unlinkedNames = unlinkedNames;
            self->m_maybeHere.clear();
            self->m_remoteArchivedAt.clear();
            self->m_bagGenerationAtList.clear();
            if (!self->m_uploader->bagPullAllowed())
                self->endPass();
            else
                self->fetchBagListPage(1);
        }, Qt::QueuedConnection);
    });
}

void VisualizerShotSync::fetchBagListPage(int page)
{
    // The list carries every bag's archived_at, so archive state costs a page
    // per hundred bags rather than a read per bag.
    paced([this, page]() {
        if (!current(m_passAccount) || !m_uploader->bagPullAllowed()) {
            endPass();
            return;
        }
        if (page == 1) {
            for (const BagToRead& bag : std::as_const(m_bagQueue))
                m_bagGenerationAtList.insert(bag.bagId, m_uploader->bagPushGeneration(bag.bagId));
        }
        QNetworkReply* reply = m_networkManager->get(
            m_uploader->makeApiJsonRequest(QStringLiteral("/api/coffee_bags?items=100&page=%1").arg(page)));
        connect(reply, &QNetworkReply::finished, this, [this, reply, page]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (reply->error() != QNetworkReply::NoError) {
                noteFailure(&m_bagFailure, QStringLiteral("bag list: %1")
                            .arg(m_uploader->apiErrorMessage(status, body, reply->errorString())));
                endPass();
                return;
            }
            const QJsonObject root = QJsonDocument::fromJson(body).object();
            if (!root.value("paging").isObject()) {
                noteFailure(&m_bagFailure, QStringLiteral("bag list unreadable (no paging - an error page?)"));
                endPass();
                return;
            }
            for (const QJsonValue& v : root.value("data").toArray()) {
                const QJsonObject bag = v.toObject();
                // A list entry without archived_at says nothing about the archive.
                const QString id = VisualizerSync::remoteId(bag.value("id"));
                const auto archived = VisualizerSync::archivedAt(bag);
                if (!id.isEmpty() && archived)
                    m_remoteArchivedAt.insert(id, *archived);
                if (m_unlinkedNames.contains(VisualizerSync::visualizerNameKey(bag.value("name").toString())))
                    m_maybeHere.insert(id);
            }
            const int pages = root.value("paging").toObject().value("pages").toInt(page);
            if (page < pages && page < VisualizerUploader::kMaxListPages)
                fetchBagListPage(page + 1);
            else
                applyBagArchiveState();
        });
    });
}

void VisualizerShotSync::applyBagArchiveState()
{
    if (!current(m_passAccount) || !m_uploader->bagPullAllowed()) {
        endPass();
        return;
    }
    QList<BagToRead> inUse;
    QSet<QString> linked;
    for (const BagToRead& bag : std::as_const(m_bagQueue)) {
        linked.insert(bag.visualizerBagId);
        const auto remote = m_remoteArchivedAt.constFind(bag.visualizerBagId);
        if (remote == m_remoteArchivedAt.constEnd()) {
            DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag" << bag.bagId
                     << "not in Visualizer's list - the next shot upload re-creates it";
            continue;
        }
        const QString archivedAt = *remote;
        const bool unchanged = bag.seenArchivedAt && *bag.seenArchivedAt == archivedAt;
        if (!unchanged && m_uploader->bagPushGeneration(bag.bagId) == m_bagGenerationAtList.value(bag.bagId)) {
            m_bags->requestApplyVisualizerPull(bag.bagId, bag.visualizerBagId, [archivedAt](const QVariantMap& current) {
                return VisualizerSync::bagArchivePullChanges(archivedAt, current);
            });
        }
        // The other fields matter only for a bag still in use on both sides.
        if (bag.inInventory && archivedAt.isEmpty())
            inUse << bag;
    }
    m_seenBags = loadSeenBags();
    m_activeBags.clear();
    m_importQueue.clear();
    for (auto it = m_remoteArchivedAt.cbegin(); it != m_remoteArchivedAt.cend(); ++it) {
        if (!it.value().isEmpty())
            continue;
        m_activeBags.insert(it.key());
        if (linked.contains(it.key()) || m_resolvedThisPass.contains(it.key()))
            continue;
        if (!isOldBag(it.key()) || m_maybeHere.contains(it.key()))
            m_importQueue << it.key();
        else
            ++m_leftThere;
    }
    m_bagQueue = inUse;
    readNextBag();
}

// Every identity fetch is account-scoped and paced. The public shot response
// alone cannot authorize importing another account's coffee.
void VisualizerShotSync::fetchIdentity(const QString& path, const QString& id, const QString& user,
                                       std::function<void(const QJsonObject&, bool)> done)
{
    paced([this, path, id, user, ownedDone = std::move(done)] {
        if (!current(user) || !m_uploader->bagPullAllowed()) {
            ownedDone({}, false);
            return;
        }
        auto* reply = m_networkManager->get(m_uploader->makeApiJsonRequest(path + id));
        connect(reply, &QNetworkReply::finished, this, [this, reply, user, id, ownedDone] {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (!current(user) || !m_uploader->bagPullAllowed()) {
                ownedDone({}, false);
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                ownedDone({}, status == 0 || status == 401 || status == 403 || status == 408
                                  || status == 429 || status >= 500);
                return;
            }
            const auto document = QJsonDocument::fromJson(reply->readAll());
            if (!document.isObject()) {
                ownedDone({}, true);
                return;
            }
            const auto object = document.object();
            ownedDone(object.value("id").toString() == id ? object : QJsonObject(), false);
        });
    });
}

// Visualizer renames roasters in place. A cached ID alone cannot prove a
// display name, but one account read serves every bag of that roaster in a pass.
void VisualizerShotSync::fetchRoaster(const QString& id, const QString& user,
                                      std::function<void(const QJsonObject&, bool)> done)
{
    if (m_running && current(user) && m_roasters.contains(id))
        return done(m_roasters.value(id), false);
    fetchIdentity(QStringLiteral("/api/roasters/"), id, user, [this, id, user, done](const QJsonObject& obj, bool retry) {
        if (m_running && current(user) && !obj.isEmpty()) m_roasters.insert(id, obj);
        done(obj, retry);
    });
}

void VisualizerShotSync::applyBagDetail(qint64 localId, const QJsonObject& detail, bool withArchive,
                                        quint64 generation, Resolved done)
{
    using Result = VisualizerSync::BagPull::Result;
    const QString user = account();
    const QString id = detail.value("id").toString();
    const QString roaster = VisualizerSync::remoteId(detail.value("roaster_id"));
    if (roaster.isEmpty() || detail.value("name").toString().trimmed().isEmpty())
        return done(Resolution::Conflict);
    QPointer<VisualizerShotSync> self(this);
    fetchRoaster(roaster, user, [self, user, localId, id, detail, withArchive, generation, roaster, done]
                 (const QJsonObject& obj, bool retry) {
        if (!self) return;
        const auto brand = obj.value("name").toString().trimmed();
        if (retry || !self->current(user) || self->m_uploader->bagPushGeneration(localId) != generation)
            return done(Resolution::Retry);
        if (brand.isEmpty()) return done(Resolution::Conflict);
        auto decide = [detail, roaster, brand, withArchive](const QVariantMap& current) {
            return VisualizerSync::linkedBagPull(detail, current, roaster, brand, withArchive);
        };
        self->m_bags->requestApplyVisualizerPull(localId, id, decide,
            [self, user, localId, id, generation, done](Result result) {
                if (!self) return;
                if (!self->current(user) || !self->m_uploader->bagPullAllowed()
                    || self->m_uploader->bagPushGeneration(localId) != generation || result == Result::Failed)
                    return done(Resolution::Retry);
                if (result == Result::Renamed) {
                    if (self->m_running) ++self->m_renamed;
                    self->noteIdentity(QStringLiteral("renamed bag=%1").arg(DecenzaLog::field(id)));
                }
                done(result == Result::Conflict ? Resolution::Conflict :
                     result == Result::Renamed ? Resolution::Renamed : Resolution::Ready);
            });
    });
}

void VisualizerShotSync::ensureBag(const QString& id, Resolved done, bool forShot)
{
    const QString user = account();
    if (m_running && m_resolvedThisPass.contains(id)) {
        done(m_resolvedThisPass.value(id));
        return;
    }
    const auto key = qMakePair(user, id);
    auto& waiting = m_resolving[key];
    waiting.forShot |= forShot;
    waiting.callbacks.append(std::move(done));
    if (waiting.callbacks.size() > 1)
        return; // an open review and a scheduled pull can race

    QPointer<VisualizerShotSync> self(this);
    auto finish = [self, key](Resolution result, bool cache = true) {
        if (!self) return;
        if (cache && self->m_running && self->current(key.first) && result != Resolution::Retry)
            self->m_resolvedThisPass.insert(key.second, result);
        const auto callbacks = self->m_resolving.take(key).callbacks;
        for (const auto& callback : callbacks)
            if (self) callback(result);
    };
    using Result = CoffeeBagStorage::LinkResult;
    auto resolved = [self, finish](Result result, qint64) {
        if (!self) return;
        if (result == Result::Imported && self->m_running)
            ++self->m_imported;
        if (result == Result::Adopted && self->m_running)
            ++self->m_linked;
        if (result == Result::Linked || result == Result::Imported || result == Result::Adopted)
            finish(Resolution::Ready);
        else // Missing: left there by discovery, so not an answer for a shot that asks later
            finish(result == Result::Failed ? Resolution::Retry : Resolution::Conflict, result != Result::Missing);
    };
    m_bags->requestResolveVisualizerBag(id, {}, [self, user, id, finish, resolved](Result result, qint64 localId) {
        if (!self) return;
        if (result != Result::Missing && result != Result::Linked) {
            resolved(result, localId);
            return;
        }
        const quint64 generation = self->m_uploader->bagPushGeneration(localId);
        self->fetchIdentity(QStringLiteral("/api/coffee_bags/"), id, user,
            [self, user, id, localId, generation, finish, resolved](const QJsonObject& detail, bool retry) {
                if (!self) return;
                // A rename and a reassignment can arrive together. Commit the
                // account's latest bag fields before freezing the new snapshot.
                auto remember = [self, user, id, generation, image = detail.value("image_url").toString()](qint64 bagId) {
                    if (self && self->m_running && self->current(user))
                        self->m_readDetails.insert(bagId, {id, generation, image});
                };
                if (localId > 0 && !detail.isEmpty()) {
                    self->applyBagDetail(localId, detail, false, generation, [finish, remember, localId](Resolution r) {
                        if (r == Resolution::Ready || r == Resolution::Renamed) {
                            remember(localId);
                            finish(Resolution::Ready);
                        } else {
                            finish(r);
                        }
                    });
                    return;
                }
                // A bag may have been archived since discovery. An explicit
                // shot assignment still needs its historical snapshot.
                if (const auto archived = VisualizerSync::archivedAt(detail);
                    archived && !archived->isEmpty() && !self->m_resolving.value({user, id}).forShot) {
                    finish(Resolution::Conflict, false);
                    return;
                }
                const QString roaster = VisualizerSync::remoteId(detail.value("roaster_id"));
                if (roaster.isEmpty()) {
                    finish(retry ? Resolution::Retry : Resolution::Conflict);
                    return;
                }
                self->fetchRoaster(roaster, user,
                    [self, user, id, roaster, detail, finish, resolved, remember](const QJsonObject& brand, bool retryBrand) {
                        if (!self) return;
                        const QVariantMap fields = VisualizerSync::importedBag(detail, brand);
                        if (fields.isEmpty()) {
                            finish(retryBrand ? Resolution::Retry : Resolution::Conflict);
                            return;
                        }
                        // The adopted bag is left push-pending for the next retry of
                        // pending bags: a value set here wins, and a bag finished here
                        // is archived there.
                        auto adopt = [detail, roaster](QSqlDatabase& db, const CoffeeBag& twin) {
                            return VisualizerUploader::adoptBagInTransaction(db, twin.toVariantMap(), detail, roaster);
                        };
                        self->m_bags->requestResolveVisualizerBag(id, fields,
                            [id, remember, resolved](Result r, qint64 bagId) {
                                if (r == Result::Imported)
                                    remember(bagId);
                                else if (r == Result::Adopted)
                                    VisualizerUploader::logBagAdopted(bagId, id);
                                resolved(r, bagId);
                            }, adopt, self->isOldBag(id) && !self->m_resolving.value({user, id}).forShot);
                    });
            });
    });
}

void VisualizerShotSync::importNextBag()
{
    const QString id = m_importQueue.takeFirst();
    ensureBag(id, [this, id](Resolution result) {
        if (result == Resolution::Retry) {
            noteFailure(&m_bagFailure, QStringLiteral("bag import failed, will retry"));
            endPass();
            return;
        }
        if (result == Resolution::Conflict && isOldBag(id)) {
            ++m_leftThere;
        } else if (result == Resolution::Conflict) {
            m_activeBags.remove(id); // tried again next pass
            ++m_skipped;
            if (m_example.isEmpty())
                m_example = QStringLiteral("unresolved bag=%1").arg(id);
        }
        readNextBag();
    }, false);
}

void VisualizerShotSync::readNextBag()
{
    if (!current(m_passAccount) || !m_uploader->bagPullAllowed()) {
        endPass();
        return;
    }
    if (m_bagQueue.isEmpty() && !m_importQueue.isEmpty()) {
        importNextBag();
        return;
    }
    if (m_bagQueue.isEmpty()) {
        noteRecovered(&m_bagFailure);
        saveSeenBags();
        if (!m_seenBags && m_leftThere)
            DIAG_INFO(VISUALIZER, "VisualizerShotSync") << "first bag sync of this account:" << m_leftThere
                << "older bag(s) left on Visualizer - one is added here when a shot uses it";
        m_lastBagPass.start();
        endPass();
        return;
    }
    readBag(m_bagQueue.takeFirst(), false, [this](const QString& failure) {
        if (!failure.isEmpty()) {
            noteFailure(&m_bagFailure, failure);
            endPass();
            return;
        }
        readNextBag();
    });
}

void VisualizerShotSync::refreshBag(qint64 bagId)
{
    if (bagId <= 0 || !enabled() || !m_uploader->bagPullAllowed() || !m_shots || !m_shots->isReady() || !m_bags || m_uploader->rateLimitWait() > 0)
        return;
    const QString dbPath = m_shots->databasePath();
    const QString user = account();
    QPointer<VisualizerShotSync> self(this);
    m_shots->runAfterQueuedWrites([self, dbPath, bagId, user]() {
        BagToRead bag{bagId, QString(), QString(), true};
        QString error;
        withTempDb(dbPath, "viz_refresh_bag", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("SELECT IFNULL(visualizer_bag_id, ''), IFNULL(beanbase_id, ''), in_inventory "
                                     "FROM bags_current WHERE id = :id"));
            q.bindValue(QStringLiteral(":id"), bagId);
            if (!q.exec())
                error = q.lastError().text();
            else if (q.next())
                bag = {bagId, q.value(0).toString(), q.value(1).toString(), q.value(2).toInt() != 0};
        });
        QMetaObject::invokeMethod(qApp, [self, bag, error, user]() {
            if (!self || !self->current(user)) return;
            if (!error.isEmpty()) {
                DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "refresh of bag" << bag.bagId << "failed:" << error;
                return;
            }
            if (bag.visualizerBagId.isEmpty())
                return;
            self->readBag(bag, true, [self](const QString& failure) {
                if (self && !failure.isEmpty())
                    self->noteFailure(&self->m_bagFailure, failure);
            });
        }, Qt::QueuedConnection);
    });
}

void VisualizerShotSync::readBag(const BagToRead& bag, bool withArchive,
                                 Completion done)
{
    const QString user = account();
    const quint64 generation = m_uploader->bagPushGeneration(bag.bagId);
    const auto cached = m_readDetails.constFind(bag.bagId);
    if (!withArchive && cached != m_readDetails.cend() && cached->remoteId == bag.visualizerBagId
        && cached->generation == generation && current(m_passAccount)) {
        // Inventory was loaded after the assignment, including the fresh photo key.
        syncBagPhoto(bag, cached->imageUrl, [this, done] {
            QTimer::singleShot(0, this, [done] { done({}); });
        });
        return;
    }
    QPointer<VisualizerShotSync> self(this);
    fetchIdentity(QStringLiteral("/api/coffee_bags/"), bag.visualizerBagId, user,
        [self, bag, withArchive, generation, done](const QJsonObject& detail, bool retry) {
            if (!self) return;
            if (detail.isEmpty()) {
                done(retry ? QStringLiteral("bag detail unavailable") : QString());
                return;
            }
            self->applyBagDetail(bag.bagId, detail, withArchive, generation,
                [self, bag, detail, done](Resolution result) {
                    if (!self) return;
                    // A rename can detach the canonical photo key in the queued snapshot.
                    if (result == Resolution::Ready)
                        self->syncBagPhoto(bag, detail.value("image_url").toString(), [done] { done({}); });
                    else if (result == Resolution::Retry)
                        done(QStringLiteral("bag sync interrupted"));
                    else
                        done({});
                });
        });
}

// A photo fills whichever side lacks one; neither side's photo is replaced.
void VisualizerShotSync::syncBagPhoto(const BagToRead& bag, const QString& remoteImageUrl, std::function<void()> done)
{
    const QString key = BeanBaseClient::imageKeyFor(bag.bagId, bag.beanBaseId);
    const QString localPath = (m_beanbase && !key.isEmpty()) ? m_beanbase->bagImagePath(key) : QString();
    if (!m_beanbase || key.isEmpty() || (remoteImageUrl.isEmpty() == localPath.isEmpty())) {
        done();
        return;
    }
    if (!remoteImageUrl.isEmpty()) {
        // A signed link that expires in 5 minutes (openapi.yaml), so fetched now.
        m_beanbase->cacheBagImageFromUrl(key, remoteImageUrl);
        done();
        return;
    }
    if (m_photoUploadRefused) {
        done();
        return;
    }
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(localPath, QMimeDatabase::MatchContent);
    // Visualizer takes raster images only.
    if (!mime.name().startsWith(QLatin1String("image/")) || mime.name() == QLatin1String("image/svg+xml")) {
        done();
        return;
    }
    paced([this, bag, localPath, mime, user = account(), generation = m_uploader->bagPushGeneration(bag.bagId),
           ownedDone = std::move(done)]() {
        if (!current(user) || !m_uploader->bagPullAllowed() || generation != m_uploader->bagPushGeneration(bag.bagId))
            return ownedDone();
        auto* file = new QFile(localPath);
        if (!file->open(QIODevice::ReadOnly)) {
            DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag" << bag.bagId << "photo unreadable:" << file->errorString();
            delete file;
            ownedDone();
            return;
        }
        auto* multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentTypeHeader, mime.name());
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"coffee_bag[image]\"; filename=\"bag.%1\"")
                           .arg(mime.preferredSuffix()));
        part.setBodyDevice(file);
        file->setParent(multiPart);
        multiPart->append(part);
        QNetworkRequest request = m_uploader->makeApiJsonRequest(QStringLiteral("/api/coffee_bags/") + bag.visualizerBagId);
        // Unset, so Qt writes the multipart type and boundary
        // (QNetworkAccessManagerPrivate::prepareMultipart, qnetworkaccessmanager.cpp:1786).
        request.setHeader(QNetworkRequest::ContentTypeHeader, QVariant());
        QNetworkReply* reply = m_networkManager->sendCustomRequest(request, "PATCH", multiPart);
        multiPart->setParent(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, bag, ownedDone]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 200) {
                DIAG_INFO(VISUALIZER, "VisualizerShotSync") << "bag" << bag.bagId << "photo uploaded to Visualizer";
                noteRecovered(&m_photoFailure);
            } else {
                // 403: bag writes need Premium. Not retried this session.
                if (status == 403)
                    m_photoUploadRefused = true;
                noteFailure(&m_photoFailure, QStringLiteral("photo upload for bag %1 refused: %2").arg(bag.bagId).arg(
                            m_uploader->apiErrorMessage(status, reply->readAll(), reply->errorString())));
            }
            ownedDone();
        });
    });
}

void VisualizerShotSync::noteIdentity(const QString& example)
{
    if (m_running) {
        if (m_example.isEmpty()) m_example = example;
    } else if (!m_lastAssignmentLog.isValid() || m_lastAssignmentLog.elapsed() >= 60000) {
        m_lastAssignmentLog.start();
        DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag sync" << example;
    }
}

void VisualizerShotSync::endPass()
{
    if (m_imported || m_linked || m_moved || m_skipped || m_renamed)
        DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag sync: imported" << m_imported << "linked" << m_linked
            << "renamed" << m_renamed << "reassigned" << m_moved << "skipped" << m_skipped << m_example;
    m_renamed = m_imported = m_linked = m_moved = m_skipped = m_leftThere = 0;
    m_example.clear();
    m_reportedRecipeMatch = false;
    m_resolvedThisPass.clear();
    m_readDetails.clear();
    m_roasters.clear();
    m_pageShots.clear();
    m_changedIds.clear();
    m_running = false;
    // Bags left push-pending, by a failed push or a link, are queued now rather
    // than waiting for a shot upload that a desktop install may never make.
    m_uploader->retrySyncPendingBags();
}

// A failure is reported once; repeats are counted, and the count goes out with
// the recovery line, so the log tells the whole episode at INFO and above.
void VisualizerShotSync::noteFailure(Failure* failure, const QString& message)
{
    if (message == failure->message) {
        ++failure->repeats;
        return;
    }
    noteRecovered(failure);
    failure->message = message;
    failure->repeats = 0;
    DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "Visualizer sync failed -" << message
               << "- retried at the next pass, every" << kPassIntervalMs / 60000 << "minutes";
}

void VisualizerShotSync::noteRecovered(Failure* failure)
{
    if (failure->message.isEmpty())
        return;
    DIAG_INFO(VISUALIZER, "VisualizerShotSync") << "Visualizer sync recovered from:" << failure->message
              << QStringLiteral("(%1 repeat(s))").arg(failure->repeats);
    failure->message.clear();
    failure->repeats = 0;
}
