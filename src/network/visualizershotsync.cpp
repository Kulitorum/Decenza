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

#include <limits>

namespace {
// Replay the normal first-pass window once on upgrade, including corrections
// the old cursor acknowledged without reading their bag assignment.
const QString kCursorKey = QStringLiteral("visualizer/pullCursorWithBags");
const QString kCursorAccountKey = QStringLiteral("visualizer/pullCursorWithBagsAccount");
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

void VisualizerShotSync::paced(std::function<void()> send)
{
    m_uploader->paceApiRequest(this, std::move(send));
}

bool VisualizerShotSync::isAccountWideFailure(int status)
{
    // No other item would fare better: offline, signed out, refused, rate
    // limited, or the server failing.
    return status == 0 || status == 401 || status == 403 || status == 429 || status >= 500;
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
    m_changedIds.clear();
    m_recheckedCount = 0;
    m_shotQueue.clear();
    m_bagQueue.clear();
    m_shotsRead = 0;
    paced([this]() { fetchListPage(1); });
}

void VisualizerShotSync::fetchListPage(int page)
{
    // updated_after is strict (shots_controller.rb: `updated_at > ?`) and the
    // server compares sub-second times against whole seconds, so a shot changed
    // later in the cursor's own second is still returned next pass.
    const QString path = QStringLiteral("/api/shots?updated_after=%1&sort=updated_at&items=100&page=%2")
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
        using namespace VisualizerShotList;
        const PageResult result = processPage(body, page, VisualizerUploader::kMaxListPages, 0, std::numeric_limits<qint64>::max());
        switch (result.reason) {
        case FailReason::None:
            break;
        case FailReason::ParseError:
            finishShots(false, QStringLiteral("changed-shot list unreadable: %1").arg(result.parseError));
            return;
        case FailReason::MissingPaging:
            finishShots(false, QStringLiteral("changed-shot list came back without paging (an error page?)"));
            return;
        case FailReason::PageCeiling:
            // Newest first, so the cursor cannot advance part-way: past the
            // ceiling a pass would read 50 pages and fail, forever. Start the
            // account over at the first-pass window instead.
            DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "over" << VisualizerUploader::kMaxListPages * 100
                << "shots changed on Visualizer since the last pass - pulling only the last"
                << kFirstPassWindowSecs / 86400 << "days";
            saveCursor(QDateTime::currentSecsSinceEpoch() - kFirstPassWindowSecs);
            endPass();
            return;
        }
        // Pages are offsets into a list that moves while it is read. A row
        // added (a shot changed meanwhile) only repeats one; a row deleted there
        // shifts one past unseen, behind a cursor that would then skip it — so a
        // shrinking list ends the pass without advancing the cursor.
        const qint64 count = result.count;
        if (page == 1)
            m_listCount = count;
        else if (count >= 0 && count < m_listCount) {
            DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "changed-shot list shrank mid-pass - reread next pass";
            finishShots(false, QString());
            return;
        }
        for (const Entry& e : result.inWindow) {
            m_changedIds << e.visualizerId;
            m_newestChange = qMax(m_newestChange, e.updatedAtEpoch);
            if (e.updatedAtEpoch <= m_cursor)
                ++m_recheckedCount;
        }
        if (result.verdict == Verdict::Done)
            lookUpLinkedShots();
        else
            paced([this, page]() { fetchListPage(page + 1); });
    });
}

void VisualizerShotSync::lookUpLinkedShots()
{
    m_changedIds.removeDuplicates();
    if (m_changedIds.isEmpty()) {
        finishShots(true, QString());
        return;
    }
    const QString dbPath = m_shots->databasePath();
    const QStringList ids = m_changedIds;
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
            self->readNextShot();
        }, Qt::QueuedConnection);
    });
}

void VisualizerShotSync::readNextShot()
{
    if (!current(m_passAccount)) {
        endPass();
        return;
    }
    if (m_shotQueue.isEmpty()) {
        finishShots(true, QString());
        return;
    }
    readShot(m_shotQueue.takeFirst(), [this](const QString& failure, bool accountWide) {
        if (!failure.isEmpty() && accountWide) {
            finishShots(false, failure);
            return;
        }
        if (!failure.isEmpty())
            DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "pull skipped a shot -" << failure;
        else
            ++m_shotsRead;
        readNextShot();
    });
}

void VisualizerShotSync::readShot(const ShotToRead& shot, std::function<void(const QString&, bool)> done)
{
    const QString user = account();
    paced([this, shot, user, ownedDone = std::move(done)]() {
        if (!current(user)) {
            ownedDone(QStringLiteral("shot sync stopped"), true);
            return;
        }
        const quint64 generation = m_uploader->shotPushGeneration(shot.shotId);
        // essentials drops the chart data (shots_controller.rb, include_information).
        QNetworkReply* reply = m_networkManager->get(
            m_uploader->makeApiJsonRequest(QStringLiteral("/api/shots/%1?essentials=1").arg(shot.visualizerId)));
        connect(reply, &QNetworkReply::finished, this, [this, reply, shot, user, ownedDone, generation]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (status == 404) {
                DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "shot" << shot.shotId << "is gone from Visualizer";
                ownedDone(QString(), false);
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                ownedDone(QStringLiteral("shot %1: %2").arg(DecenzaLog::field(shot.visualizerId),
                     m_uploader->apiErrorMessage(status, body, reply->errorString())),
                     isAccountWideFailure(status));
                return;
            }
            QJsonParseError parseError{};
            const QJsonObject remote = QJsonDocument::fromJson(body, &parseError).object();
            if (parseError.error != QJsonParseError::NoError || remote.value("id").toString() != shot.visualizerId) {
                ownedDone(QStringLiteral("shot %1 unreadable").arg(DecenzaLog::field(shot.visualizerId)), false);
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
        done(QString(), false);
        return;
    }
    shot.remoteBrand = remote.value("bean_brand").toString();
    shot.remoteType = remote.value("bean_type").toString();
    const QString id = VisualizerSync::remoteId(remote.value("coffee_bag_id"));
    if (m_bags && m_uploader->bagPullAllowed() && !VisualizerSync::remoteId(shot.fromBag).isEmpty() && id != shot.fromBag)
        shot.toBag = id;

    QPointer<VisualizerShotSync> self(this);
    auto apply = [self, shot, user, generation, values = VisualizerSync::remoteShotValues(remote),
                  ownedDone = std::move(done)](Resolution result) {
        if (!self) return;
        if (!self->current(user) || self->m_uploader->shotPushGeneration(shot.shotId) != generation) {
            ownedDone(QString(), false);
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
                    DIAG_INFO(VISUALIZER, "VisualizerShotSync") << "recipe name match" << example;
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
                ownedDone(QStringLiteral("shot or bag could not be synchronized"), true);
            else
                ownedDone(QString(), false);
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
            QSqlQuery q(db);
            q.prepare("SELECT s.visualizer_id, s.bean_values_id, b.visualizer_bag_id FROM shots s "
                      "LEFT JOIN bean_values v ON v.id = s.bean_values_id "
                      "LEFT JOIN coffee_bags b ON b.id = v.bag_id WHERE s.id = ?");
            q.addBindValue(shotId);
            ok = q.exec();
            if (ok && q.next())
                shot = {q.value(0).toString(), shotId, q.value(1).toLongLong(), q.value(2).toString(), {}};
        });
        QMetaObject::invokeMethod(qApp, [self, shot, user, ok]() {
            if (!self || !self->current(user)) return;
            if (!ok) {
                DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "shot refresh lookup failed";
                return;
            }
            if (shot.visualizerId.isEmpty())
                return;
            self->readShot(shot, [self](const QString& failure, bool) {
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
    // A screen opened again and again re-reads the bags at most this often:
    // each pass costs a request per bag in use, against the rate budget that
    // shot uploads share.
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
        QString error;
        withTempDb(dbPath, "viz_pull_bags", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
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
        QMetaObject::invokeMethod(qApp, [self, bags, error]() {
            if (!self) return;
            if (!error.isEmpty()) {
                self->noteFailure(&self->m_bagFailure, QStringLiteral("synced bags unreadable: %1").arg(error));
                self->endPass();
                return;
            }
            self->m_bagQueue = bags;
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
                const auto archived = bag.value("archived_at");
                if (!id.isEmpty() && (archived.isNull() || QDateTime::fromString(archived.toString(), Qt::ISODate).isValid()))
                    m_remoteArchivedAt.insert(id, archived.toString());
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
        // Unchanged since last seen: nothing to write, so no write transaction.
        const bool unchanged = bag.seenArchivedAt && *bag.seenArchivedAt == archivedAt;
        if (!unchanged && m_uploader->bagPushGeneration(bag.bagId) == m_bagGenerationAtList.value(bag.bagId)) {
            m_bags->requestApplyVisualizerPull(bag.bagId, [archivedAt, id = bag.visualizerBagId](const QVariantMap& current) {
                if (current.value("visualizerBagId").toString() != id)
                    return VisualizerSync::BagPull{};
                return VisualizerSync::bagArchivePullChanges(archivedAt, current);
            });
        }
        // The other fields matter only for a bag still in use on both sides.
        if (bag.inInventory && archivedAt.isEmpty())
            inUse << bag;
    }
    m_importQueue.clear();
    for (auto it = m_remoteArchivedAt.cbegin(); it != m_remoteArchivedAt.cend(); ++it)
        if (it.value().isEmpty() && !linked.contains(it.key()) && !m_resolvedThisPass.contains(it.key()))
            m_importQueue << it.key();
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
                ownedDone({}, isAccountWideFailure(status));
                return;
            }
            const auto object = QJsonDocument::fromJson(reply->readAll()).object();
            ownedDone(object.value("id").toString() == id ? object : QJsonObject(), false);
        });
    });
}

void VisualizerShotSync::ensureBag(const QString& id, Resolved done)
{
    const QString user = account();
    if (m_running && m_resolvedThisPass.contains(id)) {
        done(m_resolvedThisPass.value(id));
        return;
    }
    const auto key = qMakePair(user, id);
    auto& waiting = m_resolving[key];
    waiting.append(std::move(done));
    if (waiting.size() > 1)
        return; // an open review and a scheduled pull can race

    QPointer<VisualizerShotSync> self(this);
    auto finish = [self, key](Resolution result) {
        if (!self) return;
        if (self->m_running && self->current(key.first) && result != Resolution::Retry)
            self->m_resolvedThisPass.insert(key.second, result);
        const auto callbacks = self->m_resolving.take(key);
        for (const auto& callback : callbacks)
            if (self) callback(result);
    };
    using Result = CoffeeBagStorage::LinkResult;
    auto resolved = [self, finish](Result result, qint64) {
        if (!self) return;
        if (result == Result::Imported && self->m_running)
            ++self->m_imported;
        if (result == Result::Linked || result == Result::Imported)
            finish(Resolution::Ready);
        else
            finish(result == Result::Failed ? Resolution::Retry : Resolution::Conflict);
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
                if (localId > 0 && !detail.isEmpty()) {
                    if (self->m_uploader->bagPushGeneration(localId) != generation) {
                        finish(Resolution::Retry);
                        return;
                    }
                    self->m_bags->requestApplyVisualizerPull(localId, [detail, id](const QVariantMap& current) {
                        if (current.value("visualizerBagId").toString() != id)
                            return VisualizerSync::BagPull{};
                        return VisualizerSync::bagFieldPullChanges(detail, current);
                    }, [self, finish](bool ok, bool renamed) {
                        if (self && ok && renamed && self->m_running)
                            ++self->m_renamed;
                        finish(ok ? Resolution::Ready : Resolution::Retry);
                    });
                    return;
                }
                const QString roaster = VisualizerSync::remoteId(detail.value("roaster_id"));
                if (roaster.isEmpty()) {
                    finish(retry ? Resolution::Retry : Resolution::Conflict);
                    return;
                }
                self->fetchIdentity(QStringLiteral("/api/roasters/"), roaster, user,
                    [self, id, detail, finish, resolved](const QJsonObject& brand, bool retryBrand) {
                        if (!self) return;
                        const QVariantMap fields = VisualizerSync::importedBag(detail, brand);
                        if (fields.isEmpty()) {
                            finish(retryBrand ? Resolution::Retry : Resolution::Conflict);
                            return;
                        }
                        self->m_bags->requestResolveVisualizerBag(id, fields, resolved);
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
        if (result == Resolution::Conflict) {
            ++m_skipped;
            if (m_example.isEmpty())
                m_example = QStringLiteral("unresolved bag=%1").arg(id);
        }
        readNextBag();
    });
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
        m_lastBagPass.start();
        endPass();
        return;
    }
    readBag(m_bagQueue.takeFirst(), false, [this](const QString& failure, bool accountWide) {
        if (!failure.isEmpty() && accountWide) {
            noteFailure(&m_bagFailure, failure);
            endPass();
            return;
        }
        if (!failure.isEmpty())
            DIAG_WARN(VISUALIZER, "VisualizerShotSync") << "pull skipped a bag -" << failure;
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
            self->readBag(bag, true, [self](const QString& failure, bool) {
                if (self && !failure.isEmpty())
                    self->noteFailure(&self->m_bagFailure, failure);
            });
        }, Qt::QueuedConnection);
    });
}

void VisualizerShotSync::readBag(const BagToRead& bag, bool withArchive,
                                 std::function<void(const QString&, bool)> done)
{
    const QString user = account();
    paced([this, bag, user, withArchive, ownedDone = std::move(done)]() {
        if (!current(user) || !m_uploader->bagPullAllowed()) {
            ownedDone(QStringLiteral("bag sync stopped"), true);
            return;
        }
        const quint64 generation = m_uploader->bagPushGeneration(bag.bagId);
        QNetworkReply* reply = m_networkManager->get(
            m_uploader->makeApiJsonRequest(QStringLiteral("/api/coffee_bags/") + bag.visualizerBagId));
        connect(reply, &QNetworkReply::finished, this, [this, reply, bag, user, withArchive, ownedDone, generation]() {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (status == 404) {
                DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag" << bag.bagId
                         << "is gone from Visualizer - the next shot upload re-creates it";
                ownedDone(QString(), false);
                return;
            }
            if (reply->error() != QNetworkReply::NoError) {
                ownedDone(QStringLiteral("bag %1: %2").arg(DecenzaLog::field(bag.visualizerBagId),
                     m_uploader->apiErrorMessage(status, body, reply->errorString())),
                     isAccountWideFailure(status));
                return;
            }
            QJsonParseError parseError{};
            const QJsonObject remote = QJsonDocument::fromJson(body, &parseError).object();
            if (parseError.error != QJsonParseError::NoError || remote.value("id").toString() != bag.visualizerBagId) {
                ownedDone(QStringLiteral("bag %1 unreadable").arg(DecenzaLog::field(bag.visualizerBagId)), false);
                return;
            }
            if (!current(user) || !m_uploader->bagPullAllowed() || m_uploader->bagPushGeneration(bag.bagId) != generation) {
                ownedDone(QString(), false);  // pushed from here since the read began
                return;
            }
            const bool archiveKnown = withArchive && remote.contains(QStringLiteral("archived_at"));
            const QString archivedAt = remote.value(QStringLiteral("archived_at")).toString();
            QPointer<VisualizerShotSync> self(this);
            m_bags->requestApplyVisualizerPull(bag.bagId, [remote, archiveKnown, archivedAt](const QVariantMap& current) {
                if (current.value("visualizerBagId").toString() != remote.value("id").toString())
                    return VisualizerSync::BagPull{};
                VisualizerSync::BagPull pull = VisualizerSync::bagFieldPullChanges(remote, current);
                if (archiveKnown)
                    pull.add(VisualizerSync::bagArchivePullChanges(archivedAt, current));
                return pull;
            }, [self, bag, user, remote, ownedDone](bool ok, bool renamed) {
                if (!self) return;
                if (!ok || !self->current(user)) {
                    ownedDone(QStringLiteral("bag sync interrupted"), true);
                    return;
                }
                if (renamed) {
                    if (self->m_running) ++self->m_renamed;
                    self->noteIdentity(QStringLiteral("renamed bag=%1").arg(DecenzaLog::field(bag.visualizerBagId)));
                }
                self->syncBagPhoto(bag, remote.value(QStringLiteral("image_url")).toString(),
                                   [ownedDone]() { ownedDone(QString(), false); });
            });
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
    paced([this, bag, localPath, mime, ownedDone = std::move(done)]() {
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
    if (m_imported || m_moved || m_skipped || m_renamed)
        DIAG_DEBUG(VISUALIZER, "VisualizerShotSync") << "bag sync: imported" << m_imported
            << "renamed" << m_renamed << "reassigned" << m_moved << "skipped" << m_skipped << m_example;
    m_renamed = m_imported = m_moved = m_skipped = 0;
    m_example.clear();
    m_reportedRecipeMatch = false;
    m_resolvedThisPass.clear();
    m_running = false;
    // A bag edit parked by an earlier failure goes out now, rather than waiting
    // for a shot upload that a desktop install may never make.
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
