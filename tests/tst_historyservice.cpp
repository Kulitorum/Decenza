#include <QtTest>

#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QQmlEngine>
#include <QByteArray>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QUuid>
#include <QDateTime>
#include <QDir>
#include <QRegularExpression>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/appsettings.h"
#include "core/settings_network.h"
#include "history/shothistorystorage.h"
#include "history/shotmerit.h"
#include "history/shothistory_types.h"
#include "history/shotfileexport.h"
#include "core/dbutils.h"
#include "../src/remote/historyservice.h"
#include "../src/remote/historyservice_qml.h"
#include "../src/remote/historyservicesource.h"
#include "mcp/mcptools.h"
#include "messagecapture.h"
#include "mocks/mcpcall.h"
#include "rep_settingspreferencesservice_source.h"
#include "rep_shotreviewactions_source.h"
#include "shotrowfixtures.h"

namespace {
QByteArray minimalShotSamples()
{
    return qCompress(QByteArrayLiteral(
        R"({"pressure":{"t":[0.0],"v":[9.5]},"flow":{"t":[0.0],"v":[0.0]}})"));
}
}

class FakeShotReview final : public ShotReviewActionStateSimpleSource
{
public:
    using ShotReviewActionStateSimpleSource::setDecentActive;
    using ShotReviewActionStateSimpleSource::setVisualizerActive;
    QList<QVariantMap> uploads;
    void execute(QString requestId, QString operation, QVariantMap arguments) override
    {
        uploads.append(arguments);
        emit actionCompleted(requestId, operation, true, {}, {});
    }
};

class FakePreferences final : public SettingsPreferencesStateSimpleSource
{
public:
    FakePreferences() { setPreferences({{"upload.minDuration", 6.0}}); }
    void refresh() override {}
    void refreshShotMapLocation() override {}
    void openShotMapLocationSettings() override {}
    void setPreference(QString, QString, QString, QVariant, quint64) override {}
};

// The AI's shot tool over the app's own history service and a real database.
struct ShotTool
{
    explicit ShotTool(const QString& path)
    {
        QVERIFY(storage.initialize(path));
        McpServices services;
        services.history = &source;
        services.shotReview = &review;
        services.preferences = &preferences;
        registerShotTools(&registry, services);
    }
    QJsonObject call(const QString& action, QJsonObject args = {})
    {
        args["action"] = action;
        return callMcpTool(registry, "shot", args);
    }
    QString error(const QString& action, const QJsonObject& args = {}) { return call(action, args)["error"].toString(); }

    ShotHistoryStorage storage;
    NativeHistoryServiceSource source{&storage, nullptr, {}};
    FakeShotReview review;
    FakePreferences preferences;
    McpToolRegistry registry;
};

class TestHistorySource final : public HistoryStateSimpleSource
{
    Q_OBJECT
public:
    using HistoryStateSimpleSource::setHistoryRevision;
    using HistoryStateSimpleSource::setLastSavedShotId;
    using HistoryStateSimpleSource::setPreferences;
    using HistoryStateSimpleSource::setPreferencesRevision;
    using HistoryStateSimpleSource::setReady;
    using HistoryStateSimpleSource::setTotalShots;

    QString pendingRequestId;
    QString pendingOperation;
    qint64 pendingShotId = 0;
    int pageCalls = 0;
    int shotCalls = 0;
    bool holdShot = false;

    void refresh() override {}
    void requestAutoFavorites(QString id, QString, int) override
    { emit operationCompleted(id, QStringLiteral("autoFavorites"), true, {{QStringLiteral("favorites"), QVariantList{}}}, {}); }
    void requestAutoFavoriteGroupDetails(QString id, QVariantMap) override
    { emit operationCompleted(id, QStringLiteral("autoFavoriteDetails"), true, {{QStringLiteral("details"), QVariantMap{}}}, {}); }

    void requestMostRecentShotId(QString requestId) override
    {
        emit operationCompleted(requestId, QStringLiteral("mostRecentShotId"), true,
                                {{QStringLiteral("shotId"), qint64(42)}}, {});
    }

    void requestPage(QString requestId, QVariantMap, int offset, int) override
    {
        ++pageCalls;
        pendingRequestId = requestId;
        pendingOperation = QStringLiteral("page");
        emit pageReady(requestId, offset,
                       QVariantList{QVariant(QVariantMap{{QStringLiteral("id"), 42}})}, 1, {});
    }

    void requestShot(QString requestId, qint64 shotId) override
    {
        ++shotCalls;
        pendingRequestId = requestId;
        pendingOperation = QStringLiteral("shot");
        pendingShotId = shotId;
        if (holdShot)
            return;
        emit operationCompleted(requestId, pendingOperation, true,
                                {{QStringLiteral("shotId"), shotId},
                                 {QStringLiteral("shot"), QVariantMap{{QStringLiteral("id"), shotId}}}}, {});
    }

    void finishHeldShot()
    {
        emit operationCompleted(pendingRequestId, pendingOperation, true,
                                {{QStringLiteral("shotId"), pendingShotId},
                                 {QStringLiteral("shot"), QVariantMap{{QStringLiteral("id"), pendingShotId}}}}, {});
    }

    void requestOutcome(QString requestId, qint64 shotId) override
    {
        pendingRequestId = requestId;
        pendingOperation = QStringLiteral("outcome");
        pendingShotId = shotId;
        emit operationCompleted(requestId, pendingOperation, true,
                                {{QStringLiteral("shotId"), shotId},
                                 {QStringLiteral("previousShotId"), qint64(17)},
                                 {QStringLiteral("previousDateTime"), QStringLiteral("yesterday")},
                                 {QStringLiteral("comparison"), QVariantMap{{QStringLiteral("delta"), 1.0}}}}, {});
    }

    void requestUploadState(QString requestId, qint64 shotId) override
    {
        pendingRequestId = requestId;
        pendingOperation = QStringLiteral("uploadState");
        pendingShotId = shotId;
        emit operationCompleted(requestId, pendingOperation, true,
                                {{QStringLiteral("shotId"), shotId},
                                 {QStringLiteral("uploaded"), false},
                                 {QStringLiteral("serverShotId"), QStringLiteral("")},
                                 {QStringLiteral("serial"), QStringLiteral("DE1")},
                                 {QStringLiteral("replacePending"), false},
                                 {QStringLiteral("rejected"), false},
                                 {QStringLiteral("rejectedStatus"), 0}}, {});
    }

    void requestBaristas(QString requestId) override
    {
        emit operationCompleted(requestId, QStringLiteral("baristas"), true,
                                {{QStringLiteral("baristas"), QStringList{QStringLiteral("A")}}}, {});
    }

    void updateMetadata(QString requestId, qint64 shotId, QVariantMap) override
    {
        emit operationCompleted(requestId, QStringLiteral("metadata"), true,
                                {{QStringLiteral("shotId"), shotId}}, {});
    }

    void deleteShot(QString requestId, qint64 shotId) override
    {
        emit operationCompleted(requestId, QStringLiteral("deleteShot"), true,
                                {{QStringLiteral("shotId"), shotId}}, {});
    }

    void deleteShots(QString requestId, QVariantList shotIds) override
    {
        emit operationCompleted(requestId, QStringLiteral("deleteShots"), true,
                                {{QStringLiteral("shotIds"), shotIds}}, {});
    }

    void loadShotWithMetadata(QString requestId, qint64 shotId) override
    {
        emit operationCompleted(requestId, QStringLiteral("loadShotWithMetadata"), true,
                                {{QStringLiteral("shotId"), shotId}}, {});
    }

    void setPreference(QString requestId, QString, QVariant, quint64) override
    {
        emit operationCompleted(requestId, QStringLiteral("preference"), true, {}, {});
    }
};

class HistoryServiceTest final : public QObject
{
    Q_OBJECT
    QTemporaryDir m_tempDir;
private slots:
    void init() { QTest::failOnWarning(); }

    void guardedFeedback()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("feedback.db");
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(path));
        QVERIFY(withTempDb(path, "feedback_fixture", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots(id,uuid,timestamp,profile_name,duration_seconds,beverage_type,espresso_notes) "
                           "VALUES(1,'abc',123,'Brew',25,'espresso','preserved')"));
        }));
        QSignalSpy replies(&storage, &ShotHistoryStorage::brewSnapshotReady);
        QSignalSpy done(&storage, &ShotHistoryStorage::shotMetadataUpdateRequestFinished);
        storage.requestBrewSnapshot(1, true);
        QTRY_COMPARE(replies.size(), 1);
        const auto guard = replies.takeFirst().at(2).value<BrewSnapshot>().latest.feedback;
        QCOMPARE(guard.uuid, "abc");
        QVERIFY(!guard.fingerprint.isEmpty());
        storage.requestUpdateShotMetadataForRequest("edit", 1, {{"enjoyment", 87}}, guard);
        storage.requestUpdateShotMetadataForRequest("older", 1, {{"espressoNotes", "late"}}, guard);
        QTRY_COMPARE(done.size(), 2);
        QVERIFY(done.first().at(2).toBool());
        QCOMPARE(done.last().at(3).toString(), "stale");
        storage.requestBrewSnapshot(2, true);
        QTRY_COMPARE(replies.size(), 1);
        const auto updated = replies.takeFirst().at(2).value<BrewSnapshot>().latest.feedback;
        QVERIFY(withTempDb(path, "feedback_check", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT enjoyment,espresso_notes,visualizer_dirty FROM shots WHERE id=1"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 87);
            QCOMPARE(q.value(1).toString(), "preserved");
            QVERIFY(q.value(2).toInt() != 0);
            QVERIFY(q.exec("DELETE FROM shots WHERE id=1"));
        }));
        storage.requestUpdateShotMetadataForRequest("gone", 1, {{"enjoyment", 90}}, updated);
        QTRY_COMPARE(done.size(), 3);
        QCOMPARE(done.last().at(3).toString(), "stale");
    }

    void recentBrewsFilterBeforeLimiting()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("brews.db");
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(path));
        QSignalSpy replies(&storage, &ShotHistoryStorage::brewSnapshotReady);
        storage.requestBrewSnapshot(1);
        QTRY_COMPARE(replies.size(), 1);
        QVERIFY(replies.first().at(1).toBool());
        QVERIFY(replies.takeFirst().at(2).value<BrewSnapshot>().brews.isEmpty());
        QVERIFY(withTempDb(path, "brew_fixture", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY2(q.exec("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<25) "
                            "INSERT INTO shots(id,uuid,timestamp,profile_name,duration_seconds,beverage_type) "
                            "SELECT i,i,123,'Brew',25,CASE i WHEN 25 THEN '{Cleaning}' WHEN 24 THEN 'descale' "
                            "WHEN 23 THEN 'calibrate' WHEN 22 THEN NULL ELSE 'espresso' END FROM seq"),
                     qPrintable(q.lastError().text()));
        }));
        storage.requestBrewSnapshot(2);
        QTRY_COMPARE(replies.size(), 1);
        QCOMPARE(replies.first().at(0).toULongLong(), 2ULL);
        const auto result = replies.first().at(2).value<BrewSnapshot>();
        QCOMPARE(result.latest.id, 25);
        QCOMPARE(result.brews.size(), 20);
        QCOMPARE(result.brews.first().id, 22);
        QCOMPARE(result.brews.first().yieldG, 0.0);
        QCOMPARE(result.brews.last().id, 3);

        QSignalSpy changed(&storage, &ShotHistoryStorage::visualizerLinkChanged);
        QSignalSpy written(&storage, &ShotHistoryStorage::visualizerInfoUpdated);
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString url = "https://visualizer.coffee/shots/" + id;
        storage.requestUpdateVisualizerInfo(22, id, url);
        storage.requestUpdateVisualizerInfo(22, id, url);
        QTRY_COMPARE(written.size(), 2);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.first().at(1).toString(), url);
        storage.requestClearStaleVisualizerLink(22, id);
        QTRY_COMPARE(changed.size(), 2);
        QVERIFY(changed.last().at(1).toString().isEmpty());
    }

    void wrappersDeliverOnlyTheirCorrelatedResults()
    {
        TestHistorySource source;
        source.setReady(true);
        source.setTotalShots(19);
        source.setLastSavedShotId(77);
        source.setHistoryRevision(4);
        source.setPreferences({{QStringLiteral("sortField"), QStringLiteral("timestamp")}});
        source.setPreferencesRevision(2);
        QRemoteObjectHost host;
        QRemoteObjectNode node;
        QQmlEngine engine;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<HistoryStateSourceAPI>(&source));
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        HistoryService* service = HistoryServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QCOMPARE(service->totalShots(), qint64(19));
        QCOMPARE(service->lastSavedShotId(), qint64(77));
        QCOMPARE(service->historyRevision(), quint64(4));

        QSignalSpy waterChanged(service, &HistoryService::shotWaterResultUpdated);
        const QVariantMap water{{"status", "dispensed"}, {"amountSource", "scale"}, {"weightG", 103.2}};
        emit source.shotWaterResultUpdated(73, water);
        QTRY_COMPARE(waterChanged.count(), 1);
        QCOMPARE(waterChanged.first().at(0).toLongLong(), qint64(73));
        QCOMPARE(waterChanged.first().at(1).toMap(), water);

        QSignalSpy completed(service, &HistoryService::operationCompleted);
        QSignalSpy outcomeReady(service, &HistoryService::shotOutcomeReady);
        const QString requestId = service->requestShotOutcome(73);
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(completed.first().at(0).toString(), requestId);
        QCOMPARE(completed.first().at(1).toString(), QStringLiteral("outcome"));
        QVERIFY(completed.first().at(2).toBool());
        const QVariantMap outcome = completed.first().at(3).toMap();
        QCOMPARE(outcome.value(QStringLiteral("shotId")).toLongLong(), qint64(73));
        QCOMPARE(outcome.value(QStringLiteral("previousShotId")).toLongLong(), qint64(17));
        QCOMPARE(outcomeReady.count(), 1);
        QCOMPARE(outcomeReady.first().at(0).toLongLong(), qint64(73));
        QCOMPARE(outcomeReady.first().at(1).toMap().value(QStringLiteral("previousShotId")).toLongLong(),
                 qint64(17));

        QSignalSpy uploadReady(service, &HistoryService::decentUploadStateReady);
        const QString uploadRequest = service->requestDecentUploadState(73);
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(completed.last().at(0).toString(), uploadRequest);
        QCOMPARE(completed.last().at(3).toMap().value(QStringLiteral("serial")).toString(),
                 QStringLiteral("DE1"));
        QCOMPARE(uploadReady.count(), 1);
        // The legacy signal intentionally retains its original payload shape (no shotId key).
        QVERIFY(!uploadReady.first().at(1).toMap().contains(QStringLiteral("shotId")));

        QSignalSpy metadataReady(service, &HistoryService::shotMetadataUpdated);
        const QString metadataId = service->requestUpdateShotMetadata(73, {});
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(completed.last().at(0).toString(), metadataId);
        QCOMPARE(completed.last().at(1).toString(), QStringLiteral("metadata"));
        QCOMPARE(metadataReady.count(), 1);
        QCOMPARE(metadataReady.first().at(0).toLongLong(), qint64(73));
        QVERIFY(metadataReady.first().at(1).toBool());

        QSignalSpy deleted(service, &HistoryService::shotDeleted);
        const QString deleteId = service->requestDeleteShot(73);
        QTRY_COMPARE(completed.count(), 4);
        QCOMPARE(completed.last().at(0).toString(), deleteId);
        QVERIFY(completed.last().at(2).toBool());
        QCOMPARE(deleted.count(), 1);
        QCOMPARE(deleted.first().at(0).toLongLong(), qint64(73));

        const QString baristasId = service->requestBaristas();
        QTRY_COMPARE(completed.count(), 5);
        QCOMPARE(completed.last().at(0).toString(), baristasId);
        QCOMPARE(completed.last().at(3).toMap().value(QStringLiteral("baristas")).toStringList(),
                 QStringList{QStringLiteral("A")});

        RemoteService::setPublishedNode(nullptr);
    }

    void latestShotRequestReturnsCorrelatedOperationResult()
    {
        TestHistorySource source;
        source.setReady(true);
        QRemoteObjectHost host;
        QRemoteObjectNode node;
        QQmlEngine engine;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<HistoryStateSourceAPI>(&source));
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        HistoryService* service = HistoryServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        QSignalSpy completed(service, &HistoryService::operationCompleted);
        const QString requestId = service->requestMostRecentShotId();
        QVERIFY(!requestId.isEmpty());
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(completed.first().at(0).toString(), requestId);
        QCOMPARE(completed.first().at(1).toString(), QStringLiteral("mostRecentShotId"));
        QVERIFY(completed.first().at(2).toBool());
        QCOMPARE(completed.first().at(3).toMap().value(QStringLiteral("shotId")).toLongLong(),
                 qint64(42));
    }

    void pageAndShotRequestsAreScopedAndExposeNativeAliases()
    {
        TestHistorySource source;
        source.setReady(true);
        QRemoteObjectHost host;
        QRemoteObjectNode node;
        QQmlEngine engine;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<HistoryStateSourceAPI>(&source));
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        HistoryService* service = HistoryService::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        QSignalSpy pageSpy(service, &HistoryService::pageReady);
        const QString pageId = service->requestPage({}, 25, 50);
        QTRY_COMPARE(pageSpy.count(), 1);
        QCOMPARE(pageSpy.first().at(0).toString(), pageId);
        QCOMPARE(pageSpy.first().at(1).toInt(), 25);
        QCOMPARE(pageSpy.first().at(2).toList().first().toMap().value(QStringLiteral("id")).toInt(), 42);

        QSignalSpy shotReady(service, &HistoryService::shotReady);
        QSignalSpy completeSpy(service, &HistoryService::operationCompleted);
        const QString shotRequest = service->requestShot(91);
        QTRY_COMPARE(shotReady.count(), 1);
        QCOMPARE(shotReady.first().at(0).toLongLong(), qint64(91));
        QCOMPARE(shotReady.first().at(1).toMap().value(QStringLiteral("id")).toLongLong(), qint64(91));
        QCOMPARE(completeSpy.last().at(0).toString(), shotRequest);
        QCOMPARE(completeSpy.last().at(1).toString(), QStringLiteral("shot"));

        RemoteService::setPublishedNode(nullptr);
    }

    void disconnectFailsPendingAndDoesNotReplay()
    {
        TestHistorySource source;
        source.setReady(true);
        QRemoteObjectHost host;
        QRemoteObjectNode node;
        QQmlEngine engine;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<HistoryStateSourceAPI>(&source));
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        HistoryService* service = HistoryService::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        QSignalSpy completed(service, &HistoryService::operationCompleted);
        QSignalSpy shotReady(service, &HistoryService::shotReady);
        source.holdShot = true;
        const int callsBefore = source.shotCalls;
        const QString pendingId = service->requestShot(21);
        QTRY_COMPARE(source.shotCalls, callsBefore + 1);
        QCOMPARE(source.pendingRequestId, pendingId);

        service->setNode(nullptr);
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(completed.first().at(0).toString(), pendingId);
        QVERIFY(!completed.first().at(2).toBool());
        QCOMPARE(completed.first().at(4).toString(), QStringLiteral("disconnected"));
        QCOMPARE(shotReady.count(), 0);

        source.finishHeldShot();
        QCoreApplication::processEvents();
        QCOMPARE(completed.count(), 1);
        QCOMPARE(source.shotCalls, callsBefore + 1);

        RemoteService::setPublishedNode(nullptr);
    }

    void nativePreferencesValidateCompareAndPersist()
    {
        QVERIFY(m_tempDir.isValid());
        {
            AppSettings clean;
            clean.remove(QStringLiteral("shotHistory"));
            clean.sync();
        }

        SettingsNetwork settings;
        NativeHistoryServiceSource source(nullptr, &settings, {});
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        QVERIFY(source.preferencesRevision() > 0);
        const quint64 originalRevision = source.preferencesRevision();

        const QString validSortRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.setPreference(validSortRequest, QStringLiteral("sort"),
            QVariantMap{{QStringLiteral("field"), QStringLiteral("bean_brand")},
                        {QStringLiteral("direction"), QStringLiteral("ASC")}},
            originalRevision);
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.last().at(0).toString(), validSortRequest);
        QVERIFY(completed.last().at(2).toBool());
        QCOMPARE(settings.shotHistorySortField(), QStringLiteral("bean_brand"));
        QCOMPARE(settings.shotHistorySortDirection(), QStringLiteral("ASC"));
        QVERIFY(source.preferencesRevision() > originalRevision);
        const quint64 sortRevision = source.preferencesRevision();

        const QString staleRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.setPreference(staleRequest, QStringLiteral("sort"),
            QVariantMap{{QStringLiteral("field"), QStringLiteral("timestamp")},
                        {QStringLiteral("direction"), QStringLiteral("DESC")}},
            originalRevision);
        QCOMPARE(completed.size(), 2);
        QCOMPARE(completed.last().at(0).toString(), staleRequest);
        QVERIFY(!completed.last().at(2).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("stalePreferences"));
        QCOMPARE(settings.shotHistorySortField(), QStringLiteral("bean_brand"));
        QCOMPARE(settings.shotHistorySortDirection(), QStringLiteral("ASC"));
        QCOMPARE(source.preferencesRevision(), sortRevision);

        const QString invalidSortRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.setPreference(invalidSortRequest, QStringLiteral("sort"),
            QVariantMap{{QStringLiteral("field"), QStringLiteral("profile_json")},
                        {QStringLiteral("direction"), QStringLiteral("ASC")}},
            sortRevision);
        QCOMPARE(completed.size(), 3);
        QVERIFY(!completed.last().at(2).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("invalidPreference"));
        QCOMPARE(source.preferencesRevision(), sortRevision);

        const QString savedSearchRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QStringList savedSearches{QStringLiteral("Ethiopia Light"), QStringLiteral("washed")};
        source.setPreference(savedSearchRequest, QStringLiteral("savedSearches"),
                             QVariant::fromValue(savedSearches), sortRevision);
        QCOMPARE(completed.size(), 4);
        QVERIFY(completed.last().at(2).toBool());
        QCOMPARE(settings.savedSearches(), savedSearches);
        QVERIFY(source.preferencesRevision() > sortRevision);
        QCOMPARE(source.preferences().value(QStringLiteral("savedSearches")).toStringList(),
                 savedSearches);
        const quint64 savedSearchRevision = source.preferencesRevision();

        const QString invalidSearchRequest = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.setPreference(invalidSearchRequest, QStringLiteral("savedSearches"),
            QVariantList{QStringLiteral("washed"), QStringLiteral("washed")}, savedSearchRevision);
        QCOMPARE(completed.size(), 5);
        QVERIFY(!completed.last().at(2).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("invalidPreference"));
        QCOMPARE(settings.savedSearches(), savedSearches);

        AppSettings persisted;
        persisted.sync();
        SettingsNetwork reopenedSettings;
        QCOMPARE(reopenedSettings.shotHistorySortField(), QStringLiteral("bean_brand"));
        QCOMPARE(reopenedSettings.shotHistorySortDirection(), QStringLiteral("ASC"));
        QCOMPARE(reopenedSettings.savedSearches(), savedSearches);
    }

    void autoFavoritesCorrelateQueries()
    {
        ShotHistoryStorage storage;
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-favorites.db"));
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);
        ShotSaveData shot;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.timestamp = QDateTime::currentSecsSinceEpoch();
        shot.profileName = QStringLiteral("Favorite fixture");
        shot.profileJson = QStringLiteral("{}");
        shot.duration = 24;
        shot.doseWeight = 18;
        shot.finalWeight = 36;
        shot.compressedSamples = minimalShotSamples();
        shot.sampleCount = 1;
        QVERIFY(ShotHistoryStorage::saveShotStatic(dbPath, shot) > 0);

        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy done(&source, &HistoryStateSimpleSource::operationCompleted);
        const QString listId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString detailId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.requestAutoFavorites(listId, QStringLiteral("profile"), 10);
        source.requestAutoFavoriteGroupDetails(detailId,
            {{QStringLiteral("groupBy"), QStringLiteral("profile")},
             {QStringLiteral("profileName"), shot.profileName}});
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 2, 15000);
        QSet<QString> seen;
        for (const auto& reply : done) {
            const QString id = reply.at(0).toString();
            seen.insert(id);
            QVERIFY2(reply.at(2).toBool(), qPrintable(reply.at(4).toString()));
            if (id == listId) {
                const auto rows = reply.at(3).toMap().value(QStringLiteral("favorites")).toList();
                QCOMPARE(rows.size(), 1);
                QCOMPARE(rows.first().toMap().value(QStringLiteral("profileName")).toString(), shot.profileName);
            } else {
                QCOMPARE(id, detailId);
                const auto details = reply.at(3).toMap().value(QStringLiteral("details")).toMap();
                QCOMPARE(details.value(QStringLiteral("avgDose")).toDouble(), 18.0);
                QCOMPARE(details.value(QStringLiteral("shotCount")).toInt(), 1);
                QCOMPARE(details.value(QStringLiteral("avgEnjoyment")).toInt(), 0);
            }
        }
        QCOMPARE(seen, (QSet<QString>{listId, detailId}));
        source.requestAutoFavorites(QUuid::createUuid().toString(QUuid::WithoutBraces), QStringLiteral("unknown"), 10);
        QCOMPARE(done.size(), 3);
        QVERIFY(!done.last().at(2).toBool());
    }

    void favoriteMeritAvoidsUnnecessaryAnalysis()
    {
        QList<ShotMerit> rows;
        for (int i = 1000; i > 0; --i) {
            ShotMerit shot;
            shot.id = shot.ts = i;
            shot.dialedIn = true;
            rows.append(shot);
        }
        int analyzed = 0;
        auto best = [&] {
            return ShotMerit::bestOf(rows, [](const ShotMerit&) { return true; }, [&](qint64 id) {
                ++analyzed;
                ShotAnalysis::DetectorResults d;
                if (id == 999) d.flowTrend = QStringLiteral("rising");
                return std::optional<ShotAnalysis::DetectorResults>(d);
            });
        };
        rows[0].enjoyment = 49;
        rows[1].enjoyment = 74;
        rows[2].enjoyment = 50;
        QCOMPARE(best(), &rows[2]);
        QCOMPARE(analyzed, 2);
        QVERIFY(!ShotMerit::bestOf(rows, [](const ShotMerit&) { return true; },
            [](qint64) -> std::optional<ShotAnalysis::DetectorResults> { return std::nullopt; }));
        rows[3].enjoyment = rows[4].enjoyment = 75;
        QCOMPARE(best(), &rows[3]);
        QCOMPARE(analyzed, 2);
    }

    void autoFavoritesLoadBestOrLatest()
    {
        ShotHistoryStorage storage;
        const QString path = m_tempDir.filePath("history-best.db");
        QVERIFY(storage.initialize(path));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);
        ShotSaveData shot;
        shot.profileName = "Profile";
        shot.beanBrand = "Roaster";
        shot.beanType = "Coffee";
        shot.profileJson = "{}";
        shot.duration = 24;
        shot.targetWeight = 36;
        shot.finalWeight = 36;
        shot.compressedSamples = minimalShotSamples();
        shot.sampleCount = 1;
        const auto save = [&](int time, double dose, int score) {
            shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
            shot.timestamp = time;
            shot.doseWeight = dose;
            shot.espressoEnjoyment = score;
            return ShotHistoryStorage::saveShotStatic(path, shot);
        };
        const qint64 winner = save(10, 18.2, 90);
        QVERIFY(winner > 0);
        shot.beanBrand = "roaster ";
        QVERIFY(save(20, 18.1, 80) > 0);
        QSignalSpy ready(&storage, &ShotHistoryStorage::autoFavoritesRequestReady);
        const auto cards = [&](const QString& mode) {
            storage.requestAutoFavorites(mode, 10, "list");
            if (!ready.wait(15000)) return QVariantList{};
            return ready.takeFirst().at(1).toList();
        };
        for (const auto& mode : {"bean", "profile", "bean_profile", "bean_profile_grinder",
                                 "bean_profile_grinder_weight"}) {
            const auto list = cards(mode);
            QCOMPARE(list.size(), 1);
            const auto card = list.first().toMap();
            QCOMPARE(card["shotId"].toLongLong(), winner);
            QVERIFY(card["isBest"].toBool());
            QCOMPARE(card["doseWeightG"].toDouble(), 18.2);
            QCOMPARE(card["lastUsedTimestamp"].toLongLong(), 20);
            QCOMPARE(card["avgEnjoyment"].toInt(), 85);
            QCOMPARE(card["shotCount"].toInt(), 2);
        }
        shot.profileJson.clear();
        QVERIFY(save(30, 19, 40) > 0);
        const qint64 fallback = save(30, 19, 20);
        QVERIFY(fallback > 0);
        const auto split = cards("bean_profile_grinder_weight");
        QCOMPARE(split.size(), 2);
        QCOMPARE(split.first().toMap()["shotId"].toLongLong(), fallback);
        QVERIFY(!split.first().toMap()["isBest"].toBool());
        QCOMPARE(split.last().toMap()["shotId"].toLongLong(), winner);

        shot.grinderSetting = "different";
        shot.finalWeight = 25;
        shot.drinkTds = 9.0;
        const qint64 tds = save(40, 18, 0);
        QVERIFY(tds > 0);
        const auto byGrind = cards("bean_profile_grinder");
        QCOMPARE(byGrind.size(), 2);
        QCOMPARE(byGrind.first().toMap()["shotId"].toLongLong(), tds);
        QVERIFY(byGrind.first().toMap()["isBest"].toBool());

        // The same shot can win on taste despite a badge. A newly rated
        // shot must replace it on refresh, without changing group statistics.
        ShotRowFixtures::withRawDb(path, "favorite_refresh", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes (id, name, profile_title, drink_type, archived) "
                           "VALUES (5, 'Morning', 'Profile', 'espresso', 0), "
                           "(6, 'Evening', 'Profile', 'espresso', 0)"));
            QVERIFY(q.exec("UPDATE shots SET recipe_id=5, channeling_detected=1 WHERE timestamp=10"));
            QVERIFY(q.exec("UPDATE shots SET recipe_id=6, profile_json='broken' WHERE timestamp=20"));
        });
        const auto mixed = cards("profile");
        QCOMPARE(mixed.size(), 1);
        const auto card = mixed.first().toMap();
        QCOMPARE(card["shotId"].toLongLong(), winner);
        QCOMPARE(card["recipeId"].toLongLong(), 0);
        QVERIFY(card["shotHasRecipe"].toBool());

        ShotRowFixtures::withRawDb(path, "favorite_rerate", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE shots SET enjoyment=95, equipment_id=42 WHERE timestamp=20"));
        });
        const auto refreshed = cards("bean_profile");
        QCOMPARE(refreshed.size(), 2);
        const auto updated = refreshed.last().toMap();
        QCOMPARE(updated["equipmentId"].toLongLong(), 42);
        QCOMPARE(updated["recipeId"].toLongLong(), 6);
        QCOMPARE(updated["doseWeightG"].toDouble(), 18.1);
        QVERIFY(updated["isBest"].toBool());
        const auto profile = cards("profile");
        QCOMPARE(profile.size(), 1);
        QCOMPARE(profile.first().toMap()["shotId"], updated["shotId"]);
    }

    void favoriteShowUsesExactWeightBucketAndEmptyKeys()
    {
        ShotHistoryStorage storage;
        const QString path = m_tempDir.filePath("favorite-buckets.db");
        QVERIFY(storage.initialize(path));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);
        ShotSaveData shot;
        shot.profileName = "Imported";
        shot.profileJson = R"({"target_weight":"36"})";
        shot.duration = 24;
        shot.finalWeight = 34;
        shot.compressedSamples = minimalShotSamples();
        shot.sampleCount = 1;
        auto save = [&] {
            shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
            ++shot.timestamp;
            return ShotHistoryStorage::saveShotStatic(path, shot);
        };
        shot.doseWeight = 18;
        const auto first = save();
        QVERIFY(first > 0);
        shot.doseWeight = 18.25;
        QVERIFY(save() > 0);
        shot.doseWeight = 18;
        shot.targetWeight = 36;
        QVERIFY(save() > 0);
        shot.targetWeight = 0;
        shot.grinderSetting = "10";
        QVERIFY(save() > 0);
        shot.grinderSetting.clear();
        shot.beanBrand = "Other";
        QVERIFY(save() > 0);
        const QString mode = "bean_profile_grinder_weight";
        QSignalSpy ready(&storage, &ShotHistoryStorage::autoFavoritesRequestReady);
        storage.requestAutoFavorites(mode, 10, "weights");
        QVERIFY(ready.wait(15000));
        const auto cards = ready.first().at(1).toList();
        QCOMPARE(cards.size(), 5);
        const auto card = cards.last().toMap();
        QCOMPARE(card["shotId"].toLongLong(), first);
        QCOMPARE(card["displayYieldG"].toDouble(), 36.0);
        QCOMPARE(card["targetWeightG"].toDouble(), 0.0);
        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy page(&source, &HistoryStateSimpleSource::pageReady);
        source.requestPage(QUuid::createUuid().toString(QUuid::WithoutBraces),
            {{"favoriteGroup", mode}, {"profileName", "Imported"}, {"equipmentId", 0},
             {"doseBucket", 18.0}, {"targetWeight", 0.0}}, 0, 50);
        QTRY_COMPARE_WITH_TIMEOUT(page.size(), 1, 15000);
        QCOMPARE(page.first().at(4).toString(), QString());
        QCOMPARE(page.first().at(3).toInt(), 1);

        // The candidates are still readable, but the detector query now fails.
        ShotRowFixtures::withRawDb(path, "favorite_analysis_error", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("ALTER TABLE shot_phases RENAME TO unavailable_phases"));
        });
        ready.clear();
        storage.requestAutoFavorites(mode, 10, "missing-phases");
        QVERIFY(ready.wait(15000));
        QVERIFY(ready.first().at(1).toList().isEmpty());
        QCOMPARE(ready.first().at(2).toString(), QStringLiteral("queryFailed"));
    }

    void favoriteDetailsExcludeUnlabeledShots()
    {
        ShotHistoryStorage storage;
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-favorite-eligibility.db"));
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);

        ShotSaveData shot;
        shot.profileJson = QStringLiteral("{}");
        shot.duration = 24;
        shot.doseWeight = 18;
        shot.finalWeight = 36;
        shot.compressedSamples = minimalShotSamples();
        shot.sampleCount = 1;
        shot.timestamp = QDateTime::currentSecsSinceEpoch() - 2;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.profileName = QStringLiteral("Named profile");
        shot.espressoEnjoyment = 80;
        shot.espressoNotes = QStringLiteral("Profile note");
        QVERIFY(ShotHistoryStorage::saveShotStatic(dbPath, shot) > 0);

        shot.timestamp++;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.profileName = QStringLiteral("");
        shot.beanBrand = QStringLiteral("Named roaster");
        shot.espressoEnjoyment = 60;
        shot.espressoNotes = QStringLiteral("Bean note");
        QVERIFY(ShotHistoryStorage::saveShotStatic(dbPath, shot) > 0);

        shot.timestamp++;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.beanBrand = QStringLiteral("");
        shot.espressoEnjoyment = 10;
        shot.espressoNotes = QStringLiteral("Unlabeled note");
        QVERIFY(ShotHistoryStorage::saveShotStatic(dbPath, shot) > 0);

        QSignalSpy favorites(&storage, &ShotHistoryStorage::autoFavoritesRequestReady);
        QSignalSpy details(&storage, &ShotHistoryStorage::autoFavoriteGroupDetailsRequestReady);
        for (const auto& group : {QStringLiteral("bean"), QStringLiteral("profile")}) {
            storage.requestAutoFavorites(group, 10, QStringLiteral("favorites"));
            const QString empty = QStringLiteral("");
            storage.requestAutoFavoriteGroupDetails(group, empty, empty, empty, 0, empty, 0.0, 0.0,
                                                    QStringLiteral("details"));
            QTRY_COMPARE_WITH_TIMEOUT(favorites.size(), 1, 15000);
            QTRY_COMPARE_WITH_TIMEOUT(details.size(), 1, 15000);
            const auto rows = favorites.takeFirst().at(1).toList();
            const QVariantMap result = details.takeFirst().at(1).toMap();
            QVariantMap matchingCard;
            for (const auto& row : rows) {
                const auto card = row.toMap();
                const QString key = group == QLatin1String("bean")
                    ? card.value(QStringLiteral("beanBrand")).toString()
                    : card.value(QStringLiteral("profileName")).toString();
                if (key.isEmpty()) matchingCard = card;
            }
            QVERIFY(!matchingCard.isEmpty());
            QCOMPARE(result.value(QStringLiteral("shotCount")).toInt(),
                     matchingCard.value(QStringLiteral("shotCount")).toInt());
            QCOMPARE(result.value(QStringLiteral("avgEnjoyment")).toInt(),
                     matchingCard.value(QStringLiteral("avgEnjoyment")).toInt());
            QCOMPARE(result.value(QStringLiteral("notes")).toList().size(), 1);
        }

        // A spelling variant of a bean joins its card, the card shows the
        // latest stored spelling, and its details count the same shots.
        shot.timestamp++;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.beanBrand = QStringLiteral("named ROASTER ");
        shot.espressoNotes.clear();
        QVERIFY(ShotHistoryStorage::saveShotStatic(dbPath, shot) > 0);
        storage.requestAutoFavorites(QStringLiteral("bean"), 10, QStringLiteral("favorites"));
        QTRY_COMPARE_WITH_TIMEOUT(favorites.size(), 1, 15000);
        QVariantMap variantCard;
        for (const auto& row : favorites.takeFirst().at(1).toList()) {
            if (!row.toMap().value(QStringLiteral("beanBrand")).toString().isEmpty())
                variantCard = row.toMap();
        }
        QCOMPARE(variantCard.value(QStringLiteral("beanBrand")).toString(), QStringLiteral("named ROASTER "));
        QCOMPARE(variantCard.value(QStringLiteral("shotCount")).toInt(), 2);
        storage.requestAutoFavoriteGroupDetails(QStringLiteral("bean"),
            variantCard.value(QStringLiteral("beanBrand")).toString(),
            variantCard.value(QStringLiteral("beanType")).toString(), QString(), 0, QString(),
            0.0, 0.0, QStringLiteral("details"));
        QTRY_COMPARE_WITH_TIMEOUT(details.size(), 1, 15000);
        QCOMPARE(details.takeFirst().at(1).toMap().value(QStringLiteral("shotCount")).toInt(), 2);
    }

    void autoFavoritesPreferencesValidateAndRejectStaleWrites()
    {
        SettingsNetwork settings;
        settings.setAutoFavoritesGroupBy(QStringLiteral("bean_profile"));
        NativeHistoryServiceSource source(nullptr, &settings, {});
        QSignalSpy done(&source, &HistoryStateSimpleSource::operationCompleted);
        const auto write = [&](const QString& key, const QVariant& value, quint64 revision) {
            source.setPreference(QUuid::createUuid().toString(QUuid::WithoutBraces), key, value, revision);
        };
        const quint64 original = source.preferencesRevision();
        write(QStringLiteral("autoFavoritesGroupBy"), QStringLiteral("profile"), original);
        QVERIFY(done.last().at(2).toBool());
        QCOMPARE(settings.autoFavoritesGroupBy(), QStringLiteral("profile"));
        write(QStringLiteral("autoFavoritesGroupBy"), QStringLiteral("bean"), original);
        QVERIFY(!done.last().at(2).toBool());
        QCOMPARE(done.last().at(4).toString(), QStringLiteral("stalePreferences"));
        QCOMPARE(settings.autoFavoritesGroupBy(), QStringLiteral("profile"));
        write(QStringLiteral("autoFavoritesMaxItems"), 500, source.preferencesRevision());
        QVERIFY(!done.last().at(2).toBool());
        write(QStringLiteral("autoFavoritesMaxItems"), QStringLiteral("10"), source.preferencesRevision());
        QVERIFY(!done.last().at(2).toBool());
        write(QStringLiteral("autoFavoriteGraphHeight"), QStringLiteral("300"), source.preferencesRevision());
        QVERIFY(!done.last().at(2).toBool());
        write(QStringLiteral("autoFavoritesHideUnrated"), QStringLiteral("true"), source.preferencesRevision());
        QVERIFY(!done.last().at(2).toBool());
        write(QStringLiteral("autoFavoriteGraphHeight"), 300.0, source.preferencesRevision());
        QVERIFY(done.last().at(2).toBool());
        QCOMPARE(settings.autoFavoriteGraphHeight(), 300.0);
        settings.setAutoFavoritesHideUnrated(true);
        QVERIFY(source.preferences().value(QStringLiteral("autoFavoritesHideUnrated")).toBool());
    }

    void nativeMetadataRequestUsesCanonicalStorageUpdate()
    {
        QVERIFY(m_tempDir.isValid());
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-metadata.db"));
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);

        ShotSaveData shotData;
        shotData.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shotData.timestamp = QDateTime::currentSecsSinceEpoch();
        shotData.profileName = QStringLiteral("History service fixture");
        shotData.profileJson = QStringLiteral("{}");
        shotData.duration = 24.0;
        shotData.doseWeight = 18.0;
        shotData.finalWeight = 36.0;
        shotData.compressedSamples = minimalShotSamples();
        shotData.sampleCount = 1;
        const qint64 shotId = ShotHistoryStorage::saveShotStatic(dbPath, shotData);
        QVERIFY(shotId > 0);

        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        const QString updateId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString notes = QString(4096, QChar(0x00e9)) + QStringLiteral(" citrus finish");
        source.updateMetadata(updateId, shotId,
            {{QStringLiteral("espressoNotes"), notes},
             {QStringLiteral("tasteBalance"), QStringLiteral("SOUR")}});
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 15000);
        QCOMPARE(completed.last().at(0).toString(), updateId);
        QCOMPARE(completed.last().at(1).toString(), QStringLiteral("metadata"));
        QVERIFY(completed.last().at(2).toBool());
        QVERIFY(completed.last().at(4).toString().isEmpty());

        const QString readId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.requestShot(readId, shotId);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 15000);
        QCOMPARE(completed.last().at(0).toString(), readId);
        QCOMPARE(completed.last().at(1).toString(), QStringLiteral("shot"));
        QVERIFY(completed.last().at(2).toBool());
        const QVariantMap storedShot = completed.last().at(3).toMap().value(QStringLiteral("shot")).toMap();
        QCOMPARE(storedShot.value(QStringLiteral("espressoNotes")).toString(),
                 notes);
        QCOMPARE(storedShot.value(QStringLiteral("tasteBalance")).toString(), QStringLiteral("sour"));

        // Export the persisted record, including the edited Unicode notes, rather
        // than a local review draft or whichever profile is currently active.
        ShotRecord recorded;
        QVERIFY(withTempDb(dbPath, "history_export", [&](QSqlDatabase& db) {
            recorded = ShotHistoryStorage::loadShotRecordStatic(db, shotId);
        }));
        QString exportError;
        const auto exportedShot = QJsonDocument::fromJson(
            ShotFileExport::data(recorded, ShotFileExport::Format::Shot, &exportError)).object();
        QVERIFY(exportError.isEmpty());
        const auto exportedSettings = exportedShot.value(QStringLiteral("app")).toObject()
            .value(QStringLiteral("data")).toObject().value(QStringLiteral("settings")).toObject();
        QCOMPARE(exportedSettings.value(QStringLiteral("espresso_notes")).toString(), notes);
        QCOMPARE(exportedSettings.value(QStringLiteral("profile_title")).toString(), shotData.profileName);
        QCOMPARE(QJsonDocument::fromJson(ShotFileExport::data(recorded, ShotFileExport::Format::Profile, &exportError)),
                 QJsonDocument::fromJson(shotData.profileJson.toUtf8()));
        QVERIFY(exportError.isEmpty());
        recorded.debugLog = QStringLiteral("Temperature 93°C\nStop at weight\n");
        QCOMPARE(ShotFileExport::data(recorded, ShotFileExport::Format::DebugLog, &exportError),
                 recorded.debugLog.toUtf8());
        QVERIFY(exportError.isEmpty());
        recorded.profileJson = QStringLiteral("invalid JSON");
        QVERIFY(ShotFileExport::data(recorded, ShotFileExport::Format::Profile, &exportError).isEmpty());
        QVERIFY(!exportError.isEmpty());
        QVERIFY(ShotFileExport::data(ShotRecord{}, ShotFileExport::Format::Shot, &exportError).isEmpty());
        QVERIFY(!exportError.isEmpty());

        const QString oversizedId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.updateMetadata(oversizedId, shotId,
            {{QStringLiteral("espressoNotes"), QString(256 * 1024 + 1, QLatin1Char('x'))}});
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 3, 15000);
        QCOMPARE(completed.last().at(0).toString(), oversizedId);
        QVERIFY(!completed.last().at(2).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("invalidFields"));

        // A refused bean says why, as a refusal: no retry can save it, so no
        // "please try again" toast either.
        QSignalSpy storageErrors(&storage, &ShotHistoryStorage::errorOccurred);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("bean correction refused"));
        const QString refusedId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.updateMetadata(refusedId, shotId,
            {{QStringLiteral("beanBrand"), QStringLiteral("Onyx")}, {QStringLiteral("roastDate"), QStringLiteral("2999-01-01")}});
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 4, 15000);
        QVERIFY(!completed.last().at(2).toBool());
        QVERIFY(completed.last().at(3).toMap().value(QStringLiteral("refused")).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("Roast date 2999-01-01 is in the future"));
        QCOMPARE(storageErrors.size(), 0);
    }

    void requestScopedDeletePublishesDomainEventWithoutLegacyCompletion()
    {
        ShotHistoryStorage storage;
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-scoped-delete.db"));
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);
        ShotSaveData shot;
        shot.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shot.timestamp = QDateTime::currentSecsSinceEpoch();
        shot.profileName = QStringLiteral("Delete domain event fixture");
        shot.profileJson = QStringLiteral("{}");
        shot.compressedSamples = minimalShotSamples();
        shot.sampleCount = 1;
        const qint64 id = ShotHistoryStorage::saveShotStatic(dbPath, shot);
        QVERIFY(id > 0);
        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        QSignalSpy domainDeleted(&storage, &ShotHistoryStorage::shotDeleted);
        QSignalSpy legacyCompleted(&storage, &ShotHistoryStorage::shotDeleteFinished);
        const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.deleteShot(requestId, id);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 15000);
        QVERIFY(completed.last().at(2).toBool());
        QCOMPARE(domainDeleted.size(), 1);
        QCOMPARE(domainDeleted.first().at(0).toLongLong(), id);
        QCOMPARE(legacyCompleted.size(), 0);

        source.deleteShot(QUuid::createUuid().toString(QUuid::WithoutBraces), id);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 15000);
        QVERIFY(!completed.last().at(2).toBool());
        QCOMPARE(domainDeleted.size(), 1);
        QCOMPARE(legacyCompleted.size(), 0);
    }

    void nativeLatestShotIdsUseRequestScopedStorageResults()
    {
        QVERIFY(m_tempDir.isValid());
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-latest-id.db"));
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);

        ShotSaveData shotData;
        shotData.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shotData.timestamp = QDateTime::currentSecsSinceEpoch();
        shotData.profileName = QStringLiteral("History service fixture");
        shotData.profileJson = QStringLiteral("{}");
        shotData.duration = 24.0;
        shotData.doseWeight = 18.0;
        shotData.finalWeight = 36.0;
        shotData.compressedSamples = minimalShotSamples();
        shotData.sampleCount = 1;
        const qint64 expectedShotId = ShotHistoryStorage::saveShotStatic(dbPath, shotData);
        QVERIFY(expectedShotId > 0);

        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        QVERIFY(completed.isValid());
        const QString firstId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString secondId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.requestMostRecentShotId(firstId);
        source.requestMostRecentShotId(secondId);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 15000);

        QSet<QString> completedIds;
        for (const auto& result : completed) {
            QCOMPARE(result.at(1).toString(), QStringLiteral("mostRecentShotId"));
            QVERIFY(result.at(2).toBool());
            QCOMPARE(result.at(3).toMap().value(QStringLiteral("shotId")).toLongLong(),
                     expectedShotId);
            completedIds.insert(result.at(0).toString());
        }
        QCOMPARE(completedIds.size(), 2);
        QVERIFY(completedIds.contains(firstId));
        QVERIFY(completedIds.contains(secondId));
    }

    void nativeFilteredPageReportsDatabaseOpenFailure()
    {
        QVERIFY(m_tempDir.isValid());
        const QString directory = m_tempDir.filePath(QStringLiteral("history-page"));
        QVERIFY(QDir().mkpath(directory));
        const QString dbPath = directory + QStringLiteral("/history.db");
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);

        NativeHistoryServiceSource source(&storage, nullptr, {});
        QSignalSpy pageReady(&source, &HistoryStateSimpleSource::pageReady);
        QVERIFY(pageReady.isValid());

        // Keep storage's ready state intact while making a new worker connection
        // unable to open its path. This exercises the post-initialization failure
        // that used to look exactly like a legitimate empty history page.
        const QString movedDirectory = m_tempDir.filePath(QStringLiteral("history-page-moved"));
        QVERIFY(QDir().rename(directory, movedDirectory));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("withTempDb: DB open failed"));

        const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.requestPage(requestId, {}, 0, 50);
        QTRY_COMPARE_WITH_TIMEOUT(pageReady.size(), 1, 15000);
        QCOMPARE(pageReady.first().at(0).toString(), requestId);
        QVERIFY(pageReady.first().at(2).toList().isEmpty());
        QCOMPARE(pageReady.first().at(3).toInt(), 0);
        QCOMPARE(pageReady.first().at(4).toString(), QStringLiteral("Could not open shot database"));

        // A failed group read must never look like a successful latest fallback.
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("withTempDb: DB open failed"));
        const auto favoritesId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.requestAutoFavorites(favoritesId, QStringLiteral("bean_profile"), 10);
        QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 15000);
        QCOMPARE(completed.first().at(0).toString(), favoritesId);
        QVERIFY(!completed.first().at(2).toBool());
        QVERIFY(completed.first().at(3).toMap()["favorites"].toList().isEmpty());
        QCOMPARE(completed.first().at(4).toString(), QStringLiteral("databaseUnavailable"));
    }

    void nativeLoadShotCallbackCompletesOnlyItsMatchingRequest()
    {
        QVERIFY(m_tempDir.isValid());
        const QString dbPath = m_tempDir.filePath(QStringLiteral("history-load-shot.db"));
        ShotHistoryStorage storage;
        QVERIFY(storage.initialize(dbPath));
        QTRY_VERIFY_WITH_TIMEOUT(storage.isReady(), 15000);

        ShotSaveData shotData;
        shotData.uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        shotData.timestamp = QDateTime::currentSecsSinceEpoch();
        shotData.espressoEnjoyment = 20; // Explicit History selection bypasses favorite ranking.
        shotData.profileName = QStringLiteral("History load callback fixture");
        shotData.profileJson = QStringLiteral("{}");
        shotData.duration = 24.0;
        shotData.doseWeight = 18.0;
        shotData.finalWeight = 36.0;
        shotData.compressedSamples = minimalShotSamples();
        shotData.sampleCount = 1;
        const qint64 shotId = ShotHistoryStorage::saveShotStatic(dbPath, shotData);
        QVERIFY(shotId > 0);

        QVector<QPair<QString, qint64>> dispatched;
        NativeHistoryServiceSource source(&storage, nullptr,
            [&dispatched](const QString& requestId, qint64 requestedShotId) {
                dispatched.append({requestId, requestedShotId});
            });
        QSignalSpy completed(&source, &HistoryStateSimpleSource::operationCompleted);
        QVERIFY(completed.isValid());

        const QString firstId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.loadShotWithMetadata(firstId, shotId);
        QCOMPARE(dispatched.size(), 1);
        QCOMPARE(dispatched.first().first, firstId);
        QCOMPARE(dispatched.first().second, shotId);
        source.completeShotLoad(QStringLiteral("unrelated-request"), shotId, true);
        source.completeShotLoad(firstId, shotId + 1, true);
        QCOMPARE(completed.size(), 0);

        source.completeShotLoad(firstId, shotId, true);
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.first().at(0).toString(), firstId);
        QCOMPARE(completed.first().at(1).toString(), QStringLiteral("loadShotWithMetadata"));
        QVERIFY(completed.first().at(2).toBool());
        QCOMPARE(completed.first().at(3).toMap().value(QStringLiteral("shotId")).toLongLong(), shotId);

        const QString secondId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.loadShotWithMetadata(secondId, shotId);
        QCOMPARE(dispatched.size(), 2);
        source.completeShotLoad(firstId, shotId, true);
        QCOMPARE(completed.size(), 1);
        source.completeShotLoad(secondId, shotId, true);
        QCOMPARE(completed.size(), 2);
        QCOMPARE(completed.last().at(0).toString(), secondId);

        const QString missing = QUuid::createUuid().toString(QUuid::WithoutBraces);
        source.loadShotWithMetadata(missing, shotId + 1);
        source.completeShotLoad(missing, shotId + 1, false);
        source.completeShotLoad(missing, shotId + 1, true);
        QCOMPARE(completed.size(), 3);
        QVERIFY(!completed.last().at(2).toBool());
        QVERIFY(!completed.last().at(4).toString().isEmpty());
        QCOMPARE(completed.last().at(0).toString(), missing);
    }

    void shotToolListsAsTheHistoryScreenDoes()
    {
        ShotTool f(m_tempDir.filePath("shot-tool-list.db"));
        ShotRowFixtures::withRawDb(f.storage.databasePath(), "shot_tool_list", [&](QSqlDatabase& db) {
            ShotRowFixtures::insertShot(db, {.timestamp = 1000, .profileName = "Old", .enjoyment = 80, .stoppedBy = "weight"});
            ShotRowFixtures::insertShot(db, {.timestamp = 2000, .profileName = "New", .targetWeight = 40});
            ShotRowFixtures::insertShot(db, {.timestamp = 3000, .profileName = "New"});
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO recipes (id, name, profile_title, drink_type, archived) VALUES (5, 'Dad Monday', 'New', 'latte', 0)"));
            QVERIFY(q.exec("UPDATE shots SET recipe_id = 5 WHERE timestamp = 3000"));
            // Its recipe has been deleted.
            QVERIFY(q.exec("UPDATE shots SET recipe_id = 99 WHERE timestamp = 2000"));
        });
        const QJsonObject all = f.call("list", {{"limit", 2}});
        QCOMPARE(all["total"].toInt(), 3);
        QCOMPARE(all["nextOffset"].toInt(), 2);
        const QJsonArray rows = all["shots"].toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0]["recipeName"].toString(), QString("Dad Monday"));
        QVERIFY(rows[0]["enjoyment0to100"].isNull() && !rows[0].toObject().contains("targetWeightG"));
        QVERIFY(!rows[1].toObject().contains("recipeId") && !rows[1].toObject().contains("recipeName"));
        QCOMPARE(rows[1]["targetWeightG"].toDouble(), 40.0);

        const QJsonObject rated = f.call("list", {{"minEnjoyment", 1}, {"before", mcpLocalTime(QDateTime::fromSecsSinceEpoch(1500))}});
        QCOMPARE(rated["total"].toInt(), 1);
        QVERIFY(rated["nextOffset"].isNull());
        QCOMPARE(rated["shots"][0]["stoppedBy"].toString(), QString("weight"));
        QVERIFY(f.error("list", {{"after", "last week"}}).contains("ISO"));
        QVERIFY(f.error("list", {{"barista", "Sam"}}).contains("barista does not filter"));
        QVERIFY(f.error("update", {{"shotId", 1}, {"profileName", "New"}}).contains("profileName only filters"));
        QTRY_VERIFY(f.storage.isDbWorkIdle());
    }

    void shotToolEditsAndDeletes()
    {
        ShotTool f(m_tempDir.filePath("shot-tool-edit.db"));
        qint64 shotId = 0, bagId = 0;
        ShotRowFixtures::withRawDb(f.storage.databasePath(), "shot_tool_edit", [&](QSqlDatabase& db) {
            shotId = ShotRowFixtures::insertShot(db, {.timestamp = 1000, .profileName = "P"});
            CoffeeBag bag;
            bag.roasterName = bag.coffeeName = "Hometown";
            bag.frozenDate = "2026-09-03";
            bagId = CoffeeBagStorage::insertBagStatic(db, bag);
        });
        const auto update = [&](QJsonObject values) {
            values["shotId"] = shotId;
            return f.error("update", values);
        };
        const auto shot = [&] { return f.call("get", {{"shotId", shotId}}); };

        // A bag pick links the bag's bean; the bean itself is not typed here, and 0 clears.
        QCOMPARE(update({{"bagId", bagId}, {"enjoyment0to100", 70}, {"tasteBalance", "Balanced"}}), QString());
        QCOMPARE(shot()["beanBrand"].toString(), QString("Hometown"));
        QCOMPARE(shot()["frozenDate"].toString(), QString("2026-09-03"));
        QCOMPARE(shot()["tasteBalance"].toString(), QString("balanced"));
        QVERIFY(update({{"beanBrand", "x"}, {"enjoyment0to100", 40}}).contains("beanBrand"));
        QCOMPARE(shot()["enjoyment0to100"].toInt(), 70);
        QCOMPARE(update({{"bagId", 0}}), QString());
        QCOMPARE(shot()["beanBrand"].toString(), QString());

        // What update takes, its reply and get show under the same names.
        const QJsonObject values{{"doseG", 18.2}, {"yieldG", 37}, {"grinderSetting", "1+4"}, {"rpm", 1200}, {"notes", "plum"},
                                 {"drinkTdsPct", 9.1}, {"drinkEyPct", 18.5}};
        QJsonObject args = values;
        args["shotId"] = shotId;
        const QJsonObject updated = f.call("update", args);
        QCOMPARE(updated, shot());
        for (const QString& key : values.keys())
            QCOMPARE(updated[key], values[key]);

        QVERIFY(update({}).contains("nothing to change"));
        QVERIFY(update({{"tasteBalance", "sweet"}}).contains("balanced"));
        QVERIFY(update({{"enjoyment0to100", 101}}).contains("100"));
        ScopedWarningFilter refusals("update refused|No shot with id|Failed to async delete shot|operation=loadShotRecord.*result=missingRow");
        QVERIFY(!update({{"bagId", 99999}}).isEmpty());
        QVERIFY(!update({{"equipmentId", 99999}}).isEmpty());
        // A statement that matched no row is not a change that was made.
        QVERIFY(!f.error("update", {{"shotId", 99999}, {"enjoyment0to100", 80}}).isEmpty());
        QVERIFY(!f.error("delete", {{"shotId", 99999}}).isEmpty());
        QVERIFY(!f.error("get", {{"shotId", 99999}}).isEmpty());

        QCOMPARE(f.error("delete", {{"shotId", shotId}}), QString());
        QCOMPARE(f.call("list")["total"].toInt(), 0);
        QTRY_VERIFY(f.storage.isDbWorkIdle());
    }

    void shotToolDetailsAndComparison()
    {
        ShotTool f(m_tempDir.filePath("shot-tool-detail.db"));
        ShotRecord record;
        record.summary.uuid = "portal-detail";
        record.summary.timestamp = 1700000000;
        record.summary.profileName = "Test";
        record.summary.duration = 25.0;
        record.summary.doseWeight = 16.0;
        record.summary.finalWeight = 32.0;
        record.weightSource = "physical_scale";
        record.portalMountingMode = "onScale";
        record.debugLog = "SAW trigger at 34g\nnothing here\nSAW trigger at 36g";
        record.pressure = {{0.0, 2.0}, {25.0, 5.0}};
        for (int s = 5; s <= 25; ++s)
            record.weight.append(QPointF(s, (s - 5) * 1.6));
        for (int i = 0; i <= 250; ++i)
            record.portalSamples.append(PortalSample{i * 0.1, 8.0, 60.0, i == 0});
        const qint64 first = f.storage.importShotRecord(record, true);
        record.summary.uuid = "second";
        record.summary.timestamp += 60;
        record.summary.finalWeight = 40.0;
        record.debugLog.clear();
        const qint64 second = f.storage.importShotRecord(record, true);
        QVERIFY(first > 0 && second > 0);
        ShotRowFixtures::withRawDb(f.storage.databasePath(), "shot_tool_steam", [](QSqlDatabase& db) {
            QVERIFY(QSqlQuery(db).exec(R"(UPDATE shots SET steam_json = '{"hasMilk":true,"flow":80}')"));
        });

        // The advisor and the AI tools share one PORTAL block, described by the shared prompt.
        const QJsonObject detail = f.call("get", {{"shotId", first}});
        QVERIFY(!detail.contains("portalAnalysis") && !detail.contains("pressure") && !detail.contains("debugLog"));
        QCOMPARE(detail["portal"]["tailMean5gRawEc"].toDouble(), 8.0);
        QCOMPARE(detail["timestamp"].toString(), mcpLocalTime(QDateTime::fromSecsSinceEpoch(1700000000)));
        QVERIFY(!detail.contains("timestampIso") && !detail.contains("steamJson"));
        QCOMPARE(detail["steam"]["flowMlPerSec"].toDouble(), 0.8);
        QVERIFY(f.call("get", {{"shotId", first}, {"detail", "full"}}).contains("pressure"));

        const QJsonObject log = f.call("debug_log", {{"shotId", first}, {"filter", "SAW.*3[56]g"}, {"regex", true}});
        QCOMPARE(log["totalLines"].toInt(), 3);
        QCOMPARE(log["lines"].toArray().size(), 1);
        QCOMPARE(log["lines"][0]["line"].toInt(), 2);
        QVERIFY(f.error("debug_log", {{"shotId", second}}).contains("no debug log"));

        const QJsonObject compared = f.call("compare", {{"shotIds", QJsonArray{second, first}}});
        QCOMPARE(compared["count"].toInt(), 2);
        QVERIFY(compared["comparison"].isObject());
        QCOMPARE(compared["sharedProfile"]["profileName"].toString(), QString("Test"));
        QVERIFY(f.error("compare", {{"shotIds", QJsonArray{first}}}).contains("2 to 10"));
        ScopedWarningFilter missing("operation=loadShotRecord.*result=missingRow");
        QVERIFY(f.error("compare", {{"shotIds", QJsonArray{first, 99999}}}).contains("99999"));
        QTRY_VERIFY(f.storage.isDbWorkIdle());
    }

    void shotToolUploadsWhatTheAppWould()
    {
        ShotTool f(m_tempDir.filePath("shot-tool-upload.db"));
        qint64 shotId = 0, shortId = 0, cleaningId = 0;
        ShotRowFixtures::withRawDb(f.storage.databasePath(), "shot_tool_upload", [&](QSqlDatabase& db) {
            shotId = ShotRowFixtures::insertShot(db, {.timestamp = 1000, .profileName = "P"});
            shortId = ShotRowFixtures::insertShot(db, {.timestamp = 2000, .profileName = "P", .duration = 3.0});
            cleaningId = ShotRowFixtures::insertShot(db, {.timestamp = 3000, .profileName = "P", .beverageType = "cleaning"});
        });
        QVERIFY(f.error("upload", {{"shotId", shotId}}).contains("No upload destination"));
        f.review.setDecentActive(true);
        QVERIFY(f.error("upload", {{"shotId", shortId}}).contains("shorter"));
        QVERIFY(f.error("upload", {{"shotId", cleaningId}}).contains("cleaning"));
        QVERIFY(f.review.uploads.isEmpty());
        QCOMPARE(f.call("upload", {{"shotId", shotId}})["destinations"].toArray(), QJsonArray{"decent"});
        QCOMPARE(f.review.uploads.last().value("shotId").toLongLong(), shotId);
        QTRY_VERIFY(f.storage.isDbWorkIdle());
    }
};

QTEST_GUILESS_MAIN(HistoryServiceTest)
#include "tst_historyservice.moc"
