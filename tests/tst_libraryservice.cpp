#include "remote/libraryservice.h"
#include "rep_libraryservice_source.h"
#include <QQmlEngine>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QScopedPointer>
#include <QSignalSpy>
#include <QScopeGuard>

#include "core/settings.h"
#include "core/settings_network.h"
#include "core/settings_theme.h"
#include "core/widgetlibrary.h"
#include "remote/libraryservicesource.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonObject>
#include <QStandardPaths>
#include <QtTest>

class PendingLibraryServiceSource final : public LibraryStateSimpleSource
{
public:
    QStringList requests;
    bool replyAutomatically = true;
    PendingLibraryServiceSource()
    {
        setReady(true);
    }
    void refresh() override {}
    void execute(QString id, QString operation, QVariantMap) override
    {
        requests.append(id);
        if (replyAutomatically) emit operationCompleted(id, operation, true, {}, {});
    }
};

class TestLibraryService final : public QObject
{
    Q_OBJECT
private slots:
    void queuedReplyFromRetiredReplicaCannotCompleteAReusedId()
    {
        PendingLibraryServiceSource firstSource, secondSource;
        firstSource.replyAutomatically = secondSource.replyAutomatically = false;
        QRemoteObjectHost firstHost, secondHost;
        QVERIFY(firstHost.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(secondHost.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(firstHost.enableRemoting<LibraryStateSourceAPI>(&firstSource));
        QVERIFY(secondHost.enableRemoting<LibraryStateSourceAPI>(&secondSource));
        QRemoteObjectNode firstClient, secondClient;
        QVERIFY(firstClient.connectToNode(firstHost.hostUrl()));
        QVERIFY(secondClient.connectToNode(secondHost.hostUrl()));
        QScopedPointer<LibraryStateReplica> warmed(secondClient.acquire<LibraryStateReplica>());
        QTRY_VERIFY(warmed->isReplicaValid());
        QQmlEngine engine;
        LibraryService* service = LibraryService::create(&engine);
        service->setNode(&firstClient);
        QTRY_VERIFY(service->ready());
        QSignalSpy completed(service, &LibraryService::operationCompleted);
        const QString id = QStringLiteral("reused-request");
        QCOMPARE(service->execute(QStringLiteral("deleteLocal"), {}, id), id);
        QTRY_COMPARE(firstSource.requests, QStringList{id});
        LibraryStateReplica* origin = nullptr;
        for (auto* replica : service->findChildren<LibraryStateReplica*>())
            if (replica->isReplicaValid()) origin = replica;
        QVERIFY(origin);
        // Queue the notification on the shipping handler before replacing its
        // replica. The current admission must survive that already queued reply.
        emit origin->operationCompleted(id, QStringLiteral("deleteLocal"), true, {}, {});
        service->setNode(&secondClient);
        QVERIFY(service->ready());
        QCOMPARE(service->execute(QStringLiteral("deleteLocal"), {}, id), id);
        QTRY_COMPARE(secondSource.requests, QStringList{id});
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.first().at(2).toBool());
        QVERIFY(service->busy());
        emit secondSource.operationCompleted(id, QStringLiteral("deleteLocal"), true, {}, {});
        QTRY_COMPARE(completed.size(), 2);
        QVERIFY(completed.last().at(2).toBool());
        QVERIFY(!service->busy());
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTest::failOnWarning();
    }

    void indexRebuildSkipsJsonThatIsNotAnEntry()
    {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/library");
        QVERIFY(QDir().mkpath(dir));
        QFile cache(dir + QStringLiteral("/community_cache.json"));
        QVERIFY(cache.open(QIODevice::WriteOnly));
        cache.write(R"({"entries":[],"total":0})");
        cache.close();
        QFile::remove(dir + QStringLiteral("/index.json"));
        const auto cleanup = qScopeGuard([&] { cache.remove(); });

        Settings settings;
        WidgetLibrary library(&settings);
        for (const QVariant& value : library.entries())
            QVERIFY(!value.toMap().value(QStringLiteral("id")).toString().isEmpty());
    }

    void libraryServiceValidatesArgumentsAndChecksLongLayoutBaseline()
    {
        Settings settings;
        WidgetLibrary library(&settings);
        NativeLibraryServiceSource source(library, settings);
        QSignalSpy completed(&source, &NativeLibraryServiceSource::operationCompleted);
        QVERIFY(completed.isValid());

        source.execute(QStringLiteral("unknown-key"), QStringLiteral("getEntry"),
                       {{QStringLiteral("entryId"), QStringLiteral("safe-id")},
                        {QStringLiteral("unexpected"), true}});
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.takeFirst().at(4).toString(), QStringLiteral("invalidRequest"));

        // The community library was removed; its operations are unknown, not stubs.
        source.execute(QStringLiteral("retired-operation"), QStringLiteral("browseCommunity"), {});
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.takeFirst().at(4).toString(), QStringLiteral("invalidRequest"));

        const QString previousLayout = settings.network()->layoutConfiguration();
        settings.network()->setLayoutConfiguration(QStringLiteral("{\"zones\":{\"centerStatus\":[]}}"));
        const QString layoutId = library.addCurrentLayout(false);
        QVERIFY(!layoutId.isEmpty());
        QString baseline = QStringLiteral("{\"zones\":{\"centerStatus\":[]},\"padding\":\"");
        baseline += QString(400, QLatin1Char('x')) + QStringLiteral("\"}");
        settings.network()->setLayoutConfiguration(baseline);
        baseline = settings.network()->layoutConfiguration();

        QImage thumbnail(12, 12, QImage::Format_ARGB32);
        thumbnail.fill(Qt::green);
        library.saveThumbnail(layoutId, thumbnail);
        library.saveThumbnailCompact(layoutId, thumbnail);
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LibraryStateSourceAPI>(&source));
        QRemoteObjectNode client;
        QVERIFY(client.connectToNode(host.hostUrl()));
        QQmlEngine engine;
        LibraryService::setPublishedLocalLibrary(&library);
        LibraryService* service = LibraryService::create(&engine);
        service->setNode(&client);
        QTRY_VERIFY(service->ready());
        QVariantMap projected;
        for (const QVariant& value : service->localEntries()) {
            const QVariantMap entry = value.toMap();
            if (entry.value(QStringLiteral("id")).toString() == layoutId)
                projected = entry;
        }
        QCOMPARE(projected.value(QStringLiteral("thumbnailFullUrl")).toString(),
                 QUrl::fromLocalFile(library.thumbnailPath(layoutId)).toString());
        QCOMPARE(projected.value(QStringLiteral("thumbnailCompactUrl")).toString(),
                 QUrl::fromLocalFile(library.thumbnailCompactPath(layoutId)).toString());

        source.execute(QStringLiteral("stale-layout"), QStringLiteral("applyLayout"),
                       {{QStringLiteral("entryId"), layoutId},
                        {QStringLiteral("expectedLayout"), baseline + QStringLiteral(" ")}});
        QCOMPARE(completed.size(), 1);
        const QList<QVariant> stale = completed.takeFirst();
        QCOMPARE(stale.at(2).toBool(), false);
        QCOMPARE(stale.at(4).toString(), QStringLiteral("conflict"));

        source.execute(QStringLiteral("matching-long-layout"), QStringLiteral("applyLayout"),
                       {{QStringLiteral("entryId"), layoutId},
                        {QStringLiteral("expectedLayout"), baseline}});
        QCOMPARE(completed.size(), 1);
        const QList<QVariant> applied = completed.takeFirst();
        QCOMPARE(applied.at(2).toBool(), true);
        QVERIFY(settings.network()->layoutConfiguration() != baseline);

        library.removeEntry(layoutId);
        settings.network()->setLayoutConfiguration(previousLayout);

        settings.theme()->setGlassChrome(true);
        settings.theme()->setBackgroundPreset(QStringLiteral("espresso"));
        settings.theme()->setBackgroundPattern(QStringLiteral("dots"));
        const QString themeId = library.addCurrentTheme(QStringLiteral("Library theme test"));
        QVERIFY(!themeId.isEmpty());
        const auto cleanupTheme = qScopeGuard([&] {
            library.removeEntry(themeId);
            settings.theme()->deleteUserTheme(QStringLiteral("Library theme test"));
        });
        QVERIFY(!QImage(library.thumbnailPath(themeId)).isNull());
        QVERIFY(!QImage(library.thumbnailCompactPath(themeId)).isNull());
        const QVariantMap savedTheme = library.getEntry(themeId).value(QStringLiteral("data")).toMap()
            .value(QStringLiteral("theme")).toMap();
        QCOMPARE(QJsonObject::fromVariantMap(savedTheme.value(QStringLiteral("appearance")).toMap()),
                 settings.theme()->savedAppearance());
        settings.theme()->setGlassChrome(false);
        settings.theme()->clearBackground();
        QVERIFY(library.applyThemeEntry(themeId));
        QVERIFY(settings.theme()->glassChrome());
        QCOMPARE(settings.theme()->backgroundPreset(), QStringLiteral("espresso"));
        QCOMPARE(settings.theme()->backgroundPattern(), QStringLiteral("dots"));
    }

    void applyingAnItemWritesOnceAndNeverOverfillsTheLayout()
    {
        Settings settings;
        SettingsNetwork* network = settings.network();
        const QString previousLayout = network->layoutConfiguration();
        const auto restore = qScopeGuard([&] { network->setLayoutConfiguration(previousLayout); });
        network->setLayoutConfiguration(QStringLiteral(
            R"({"zones":{"topLeft":[{"type":"custom","id":"custom1"}]},"offsets":{}})"));
        const QString image(100 * 1024, QLatin1Char('x'));
        QVERIFY(network->setItemProperties(QStringLiteral("custom1"),
            {{QStringLiteral("image"), image}, {QStringLiteral("content"), QStringLiteral("Logo")}}));
        WidgetLibrary library(&settings);
        const QString entryId = library.addItemFromLayout(QStringLiteral("custom1"));
        QVERIFY(!entryId.isEmpty());
        const auto cleanup = qScopeGuard([&] { library.removeEntry(entryId); });
        NativeLibraryServiceSource source(library, settings);
        QSignalSpy completed(&source, &NativeLibraryServiceSource::operationCompleted);
        QSignalSpy written(network, &SettingsNetwork::layoutConfigurationChanged);
        const auto apply = [&](const QString& requestId) {
            source.execute(requestId, QStringLiteral("applyItem"),
                {{QStringLiteral("entryId"), entryId}, {QStringLiteral("targetZone"), QStringLiteral("statusBar")},
                 {QStringLiteral("expectedLayout"), network->layoutConfiguration()}});
            return completed.takeLast();
        };

        QCOMPARE(apply(QStringLiteral("fits")).at(2).toBool(), true);
        QCOMPARE(written.size(), 1);
        const QVariantMap added = network->getZoneItems(QStringLiteral("statusBar")).last().toMap();
        QCOMPARE(added.value(QStringLiteral("image")).toString(), image);
        QCOMPARE(added.value(QStringLiteral("content")).toString(), QStringLiteral("Logo"));
        QCOMPARE(added.value(QStringLiteral("id")).toString(), QStringLiteral("custom2"));

        const QString full = network->layoutConfiguration();
        const QList<QVariant> refused = apply(QStringLiteral("too-large"));
        QCOMPARE(refused.at(2).toBool(), false);
        QCOMPARE(refused.at(4).toString(), QStringLiteral("tooLarge"));
        QCOMPARE(network->layoutConfiguration(), full);
    }
};

QTEST_GUILESS_MAIN(TestLibraryService)
#include "tst_libraryservice.moc"
