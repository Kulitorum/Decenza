#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QSignalSpy>
#include <QStandardPaths>

#include "mocks/McpTestFixture.h"
#include "ble/protocol/de1characteristics.h"
#include "controllers/profilemanager.h"
#include "core/settings_app.h"
#include "mcp/mcptools.h"
#include "profile/profile.h"
#include "../src/remote/profileservice.h"
#include "../src/remote/profileservice_qml.h"
#include "../src/remote/profileservicesource.h"
#include "rep_visualizerprofileimportservice_source.h"

class TestProfileSource final : public ProfileStateSimpleSource
{
    Q_OBJECT
public:
    using ProfileStateSimpleSource::setAllProfilesList;
    using ProfileStateSimpleSource::setBaseProfileName;
    using ProfileStateSimpleSource::setPreviousProfileName;
    using ProfileStateSimpleSource::setCatalogRevision;
    using ProfileStateSimpleSource::setAvailableProfiles;
    using ProfileStateSimpleSource::setAutoLoadProfileFilename;
    using ProfileStateSimpleSource::setAutoLoadRevertMinutes;
    using ProfileStateSimpleSource::setCurrentProfileReadOnly;
    using ProfileStateSimpleSource::setCurrentProfileSummary;
    using ProfileStateSimpleSource::setErrorMessage;
    using ProfileStateSimpleSource::setFavoriteProfiles;
    using ProfileStateSimpleSource::setFavoriteProfileOrder;
    using ProfileStateSimpleSource::setFlowCalibration;
    using ProfileStateSimpleSource::setGrindDirections;
    using ProfileStateSimpleSource::setInstalledProfileTitles;
    using ProfileStateSimpleSource::setLoading;
    using ProfileStateSimpleSource::setProfileModified;
    using ProfileStateSimpleSource::setProfileSummaries;
    using ProfileStateSimpleSource::setProfileUsage;
    using ProfileStateSimpleSource::setRoastAffinities;
    using ProfileStateSimpleSource::setReady;

    int executeCalls = 0;
    int detailCalls = 0;
    bool holdOperation = false;
    QString pendingId;
    QString pendingOperation;
    QString pendingFilename;
    QHash<QString, QString> detailRequests;
    QHash<QString, QPair<QString, QString>> knowledgeRequests;
    qint64 lastExpectedRevision = -1;
    QVariantMap lastFields;

    void refresh() override {}
    void requestProfileDetail(QString requestId, QString filename) override
    {
        ++detailCalls;
        detailRequests.insert(std::move(requestId), std::move(filename));
    }
    void requestKnowledge(QString requestId, QString title, QString profileJson) override
    {
        knowledgeRequests.insert(std::move(requestId), {std::move(title), std::move(profileJson)});
    }
    void execute(QString requestId, QString operation, QString filename,
                 QVariantMap fields, qint64 expectedRevision) override
    {
        ++executeCalls;
        lastExpectedRevision = expectedRevision;
        lastFields = fields;
        if (holdOperation) {
            pendingId = std::move(requestId);
            pendingOperation = std::move(operation);
            pendingFilename = std::move(filename);
            return;
        }
        emit operationCompleted(requestId, operation, filename, true, {},
                                {{QStringLiteral("favorite"), true}});
    }

    void returnDetail(const QString& requestId, const QVariantMap& detail)
    {
        const QString filename = detailRequests.value(requestId);
        emit profileDetailResult(requestId, filename, detail, QString());
    }
    void returnKnowledge(const QString& requestId, const QVariantMap& payload)
    {
        const auto request = knowledgeRequests.value(requestId);
        emit knowledgeResult(requestId, request.first, request.second, payload, QString());
    }
    void finishHeldOperation(bool success, const QString& reason = {})
    {
        emit operationCompleted(pendingId, pendingOperation, pendingFilename,
                                success, reason, {});
    }
};

class FakeProfileImport final : public VisualizerProfileImportStateSimpleSource
{
public:
    QList<std::pair<QString, QVariantMap>> calls;
    QString id;
    void refresh() override {}
    void execute(QString requestId, QString operation, QVariantMap arguments) override
    {
        id = requestId;
        calls.append({operation, arguments});
    }
};

// The AI's profile tool over the app's own profile service.
struct ProfileTool : McpTestFixture
{
    ProfileTool()
    {
        McpServices services;
        services.profileManager = &profileManager;
        services.profiles = &source;
        services.profileImport = &importer;
        registerProfileTools(&registry, services);
    }
    QJsonObject call(const QString& action, QJsonObject args = {})
    {
        args["action"] = action;
        return callAsyncTool("profile", args);
    }
    QString error(const QString& action, const QJsonObject& args = {}) { return call(action, args)["error"].toString(); }

    NativeProfileServiceSource source{profileManager, *settings.app()};
    FakeProfileImport importer;
};

class ProfileServiceTest final : public QObject
{
    Q_OBJECT
private:
    static void clearTestProfileStore()
    {
        const QString base = testProfilesPath();
        for (const QString& sub : {QString(), QStringLiteral("/user"), QStringLiteral("/downloaded")}) {
            QDir dir(base + sub);
            for (const QString& file : dir.entryList({QStringLiteral("*.json")}, QDir::Files))
                QFile::remove(dir.filePath(file));
        }
    }

    static QString testProfilesPath()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
               + QStringLiteral("/profiles");
    }

    static QString testUserProfilesPath()
    {
        return testProfilesPath() + QStringLiteral("/user");
    }

    static void createSavedProfile(McpTestFixture& fixture, const QString& filename,
                                   const QString& title)
    {
        QVERIFY(tryNewProfile(fixture, QStringLiteral("dflow"), title));
        QVERIFY(fixture.profileManager.saveProfile(filename));
    }

    static QVariantMap row(const QString& filename, const QString& title, int source,
                           const QString& beverage = QStringLiteral("espresso"))
    {
        return {{QStringLiteral("name"), filename}, {QStringLiteral("title"), title},
                {QStringLiteral("source"), source},
                {QStringLiteral("beverageType"), beverage}};
    }

    struct Fixture {
        TestProfileSource source;
        QRemoteObjectHost host;
        QRemoteObjectNode client;
        QQmlEngine engine;
        ProfileService* service = nullptr;

        Fixture()
        {
            source.setReady(true);
            source.setLoading(false);
            source.setCatalogRevision(1);
            source.setAllProfilesList({row(QStringLiteral("a.json"), QStringLiteral("A"), 0),
                                       row(QStringLiteral("b.json"), QStringLiteral("B"), 2,
                                           QStringLiteral("tea"))});
            source.setFavoriteProfiles({QVariantMap{{QStringLiteral("name"), QStringLiteral("A")},
                                                    {QStringLiteral("filename"), QStringLiteral("a.json")}}});
            source.setFavoriteProfileOrder(QStringLiteral("custom"));
            source.setFlowCalibration({
                {QStringLiteral("perProfileFlowCalVersion"), 1},
                {QStringLiteral("autoFlowCalibration"), false},
                {QStringLiteral("flowCalibrationMultiplier"), 1.0},
                {QStringLiteral("profiles"), QVariantMap{}}
            });
            source.setInstalledProfileTitles({QStringLiteral("A"), QStringLiteral("B")});
            QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
            QVERIFY(host.enableRemoting<ProfileStateSourceAPI>(&source));
            QVERIFY(client.connectToNode(host.hostUrl()));
            RemoteService::setPublishedNode(&client);
            service = ProfileServiceForeign::create(&engine, &engine);
            QTRY_VERIFY(service->ready());
        }

        ~Fixture() { RemoteService::setPublishedNode(nullptr); }
    };

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(
            QStringLiteral("DecenzaProfileServiceSourceTest-%1").arg(QCoreApplication::applicationPid()));
        clearTestProfileStore();
    }

    void cleanupTestCase() { clearTestProfileStore(); }

    void init() { QTest::failOnWarning(); }

    void nativeSourceCommitsDraftAndOmitsEditorTypeFromDisk()
    {
        clearTestProfileStore();
        McpTestFixture fixture;
        createSavedProfile(fixture, QStringLiteral("service_source"),
                           QStringLiteral("D-Flow / Service source"));
        NativeProfileServiceSource source(fixture.profileManager, *fixture.settings.app());
        QSignalSpy completed(&source, &ProfileStateSimpleSource::operationCompleted);
        QVERIFY(completed.isValid());

        QVariantMap draft = fixture.profileManager.editorProfileDetail(QStringLiteral("service_source"));
        const QString revision = draft.value(QStringLiteral("_sourceRevision")).toString();
        QVERIFY(!revision.isEmpty());
        draft.insert(QStringLiteral("target_weight"), 41.5);
        draft.insert(QStringLiteral("editorType"), QStringLiteral("dflow"));
        source.execute(QStringLiteral("save-1"), QStringLiteral("saveDraft"),
                       QStringLiteral("service_source"),
                       {{QStringLiteral("draft"), draft},
                        {QStringLiteral("sourceRevision"), revision},
                        {QStringLiteral("saveAsTitle"), QString()},
                        {QStringLiteral("overwriteRevision"), QString()}}, 0);

        QCOMPARE(completed.size(), 1);
        const QList<QVariant> result = completed.takeFirst();
        QCOMPARE(result.at(0).toString(), QStringLiteral("save-1"));
        QCOMPARE(result.at(1).toString(), QStringLiteral("saveDraft"));
        QVERIFY(result.at(3).toBool());
        QVERIFY(result.at(4).toString().isEmpty());
        QVERIFY(!result.at(5).toMap().isEmpty());

        QFile stored(testUserProfilesPath() + QStringLiteral("/service_source.json"));
        QVERIFY(stored.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(stored.readAll()).object();
        QCOMPARE(profileJsonToDouble(saved.value(QStringLiteral("target_weight")), -1.0), 41.5);
        QVERIFY(!saved.contains(QStringLiteral("editor_type")));
        QVERIFY(!saved.contains(QStringLiteral("editorType")));
        QVERIFY(!saved.contains(QStringLiteral("recipe")));
    }

    void currentSummaryTracksLoadedAndUnsavedProfileNumbers()
    {
        clearTestProfileStore();
        McpTestFixture fixture;
        const QString filename = QStringLiteral("summary_source");
        const QString title = QStringLiteral("D-Flow / Summary source");
        createSavedProfile(fixture, filename, title);
        QVERIFY(fixture.profileManager.loadProfile(filename));
        const double storedTemp = fixture.profileManager.profileTargetTemperature();
        const double storedYield = fixture.profileManager.profileTargetWeight();
        QVERIFY(storedTemp > 0);
        QVERIFY(storedYield > 0);

        QFile stored(testUserProfilesPath() + QStringLiteral("/summary_source.json"));
        QVERIFY(stored.open(QIODevice::ReadOnly));
        const QByteArray savedBytes = stored.readAll();
        stored.close();

        NativeProfileServiceSource source(fixture.profileManager, *fixture.settings.app());
        QRemoteObjectHost host;
        QRemoteObjectNode client;
        QQmlEngine engine;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<ProfileStateSourceAPI>(&source));
        QVERIFY(client.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&client);
        struct ResetNode { ~ResetNode() { RemoteService::setPublishedNode(nullptr); } } resetNode;
        auto* service = ProfileServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QTRY_COMPARE(service->currentProfileSummary().value(QStringLiteral("filename")).toString(), filename);
        QCOMPARE(service->currentProfileSummary().value(QStringLiteral("espressoTemperatureC")).toDouble(), storedTemp);
        QCOMPARE(service->currentProfileSummary().value(QStringLiteral("targetWeightG")).toDouble(), storedYield);
        const auto token = service->currentProfileSummary().value("selectionToken").toString();
        QVERIFY(fixture.profileManager.matchesSelection(token));
        const QVariantMap catalog = service->profileCatalogInfoForTitle(title);
        QCOMPARE(catalog.value(QStringLiteral("espressoTemperatureC")).toDouble(), storedTemp);
        QCOMPARE(catalog.value(QStringLiteral("targetWeightG")).toDouble(), storedYield);

        // Change the live profile without saving its catalog entry. The Apply
        // sheet must show these current defaults, rather than the disk defaults.
        const double editedTemp = storedTemp + 2.5;
        const double editedYield = storedYield + 9.5;
        QVariantMap edited = fixture.profileManager.getCurrentProfile();
        edited.insert({{QStringLiteral("espresso_temperature"), editedTemp},
                       {QStringLiteral("target_weight"), editedYield}});
        QVERIFY(tryProfileEdit(fixture, edited));
        QVERIFY(fixture.profileManager.isProfileModified());
        QCOMPARE(source.currentProfileSummary().value(QStringLiteral("espressoTemperatureC")).toDouble(), editedTemp);
        QCOMPARE(source.currentProfileSummary().value(QStringLiteral("targetWeightG")).toDouble(), editedYield);
        QTRY_COMPARE(service->currentProfileSummary().value(QStringLiteral("espressoTemperatureC")).toDouble(), editedTemp);
        QTRY_COMPARE(service->currentProfileSummary().value(QStringLiteral("targetWeightG")).toDouble(), editedYield);
        QVERIFY(!fixture.profileManager.matchesSelection(token));
        QVERIFY(fixture.profileManager.matchesSelection(service->currentProfileSummary().value("selectionToken").toString()));
        QCOMPARE(service->profileCatalogInfoForTitle(title), catalog);
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), savedBytes);
        stored.close();

        // Loading the saved profile again also updates the replicated summary.
        QVERIFY(fixture.profileManager.loadProfile(filename));
        QTRY_COMPARE(service->currentProfileSummary().value(QStringLiteral("espressoTemperatureC")).toDouble(), storedTemp);
        QTRY_COMPARE(service->currentProfileSummary().value(QStringLiteral("targetWeightG")).toDouble(), storedYield);
    }

    void nativeSourceRejectsStaleSourceAndDestinationRevisions()
    {
        clearTestProfileStore();
        McpTestFixture fixture;
        createSavedProfile(fixture, QStringLiteral("service_source"),
                           QStringLiteral("D-Flow / Source"));
        NativeProfileServiceSource source(fixture.profileManager, *fixture.settings.app());
        QSignalSpy completed(&source, &ProfileStateSimpleSource::operationCompleted);
        QVERIFY(completed.isValid());

        const QVariantMap staleDraft = fixture.profileManager.editorProfileDetail(
            QStringLiteral("service_source"));
        const QString staleRevision = staleDraft.value(QStringLiteral("_sourceRevision")).toString();
        QVERIFY(!staleRevision.isEmpty());
        QVERIFY(fixture.profileManager.loadProfile(QStringLiteral("service_source")));
        QVariantMap changed = fixture.profileManager.getCurrentProfile();
        changed.insert(QStringLiteral("target_weight"), 44.0);
        QVERIFY(tryProfileEdit(fixture, changed));
        QVERIFY(fixture.profileManager.saveProfile(QStringLiteral("service_source")));

        source.execute(QStringLiteral("stale-source"), QStringLiteral("saveDraft"),
                       QStringLiteral("service_source"),
                       {{QStringLiteral("draft"), staleDraft},
                        {QStringLiteral("sourceRevision"), staleRevision},
                        {QStringLiteral("saveAsTitle"), QString()},
                        {QStringLiteral("overwriteRevision"), QString()}}, 0);
        QCOMPARE(completed.size(), 1);
        QList<QVariant> result = completed.takeFirst();
        QVERIFY(!result.at(3).toBool());
        QCOMPARE(result.at(4).toString(), QStringLiteral("conflict"));
        QCOMPARE(fixture.profileManager.getProfileByFilename(QStringLiteral("service_source"))
                     .value(QStringLiteral("target_weight")).toDouble(), 44.0);

        const QString destinationTitle = QStringLiteral("D-Flow / Existing destination");
        QVERIFY(fixture.profileManager.duplicateProfile(QStringLiteral("service_source"), destinationTitle));
        const QString destination = fixture.profileManager.titleToFilename(destinationTitle);
        const QVariantMap currentDraft = fixture.profileManager.editorProfileDetail(
            QStringLiteral("service_source"));
        const QString currentRevision = currentDraft.value(QStringLiteral("_sourceRevision")).toString();
        QVERIFY(!currentRevision.isEmpty());
        const QVariantMap saveAsFields{
            {QStringLiteral("draft"), currentDraft},
            {QStringLiteral("sourceRevision"), currentRevision},
            {QStringLiteral("saveAsTitle"), destinationTitle},
            {QStringLiteral("overwriteRevision"), QString()}
        };
        source.execute(QStringLiteral("destination-probe"), QStringLiteral("saveDraft"),
                       QStringLiteral("service_source"), saveAsFields, 0);
        QCOMPARE(completed.size(), 1);
        result = completed.takeFirst();
        QVERIFY(!result.at(3).toBool());
        QCOMPARE(result.at(4).toString(), QStringLiteral("alreadyExists"));
        const QString overwriteRevision = result.at(5).toMap()
                                              .value(QStringLiteral("overwriteRevision")).toString();
        QVERIFY(!overwriteRevision.isEmpty());

        QVERIFY(fixture.profileManager.loadProfile(destination));
        changed = fixture.profileManager.getCurrentProfile();
        changed.insert(QStringLiteral("target_weight"), 48.0);
        QVERIFY(tryProfileEdit(fixture, changed));
        QVERIFY(fixture.profileManager.saveProfile(destination));
        QVariantMap staleOverwriteFields = saveAsFields;
        staleOverwriteFields.insert(QStringLiteral("overwriteRevision"), overwriteRevision);
        source.execute(QStringLiteral("destination-stale"), QStringLiteral("saveDraft"),
                       QStringLiteral("service_source"), staleOverwriteFields, 0);
        QCOMPARE(completed.size(), 1);
        result = completed.takeFirst();
        QVERIFY(!result.at(3).toBool());
        QCOMPARE(result.at(4).toString(), QStringLiteral("conflict"));
        QCOMPARE(fixture.profileManager.getProfileByFilename(destination)
                     .value(QStringLiteral("target_weight")).toDouble(), 48.0);
    }

    void nativeSourceTryDraftReturnsWithoutPersistingSource()
    {
        clearTestProfileStore();
        McpTestFixture fixture;
        createSavedProfile(fixture, QStringLiteral("service_source"),
                           QStringLiteral("D-Flow / Try source"));
        NativeProfileServiceSource source(fixture.profileManager, *fixture.settings.app());
        QSignalSpy completed(&source, &ProfileStateSimpleSource::operationCompleted);
        QVERIFY(completed.isValid());

        QFile stored(testUserProfilesPath() + QStringLiteral("/service_source.json"));
        QVERIFY(stored.open(QIODevice::ReadOnly));
        const QByteArray before = stored.readAll();
        stored.close();
        QVariantMap draft = fixture.profileManager.editorProfileDetail(QStringLiteral("service_source"));
        const QString revision = draft.value(QStringLiteral("_sourceRevision")).toString();
        QVERIFY(!revision.isEmpty());
        draft.insert(QStringLiteral("target_weight"), 52.0);
        source.execute(QStringLiteral("try-1"), QStringLiteral("tryDraft"),
                       QStringLiteral("service_source"),
                       {{QStringLiteral("draft"), draft},
                        {QStringLiteral("sourceRevision"), revision}}, 0);

        QCOMPARE(completed.size(), 1);
        const QList<QVariant> result = completed.takeFirst();
        QVERIFY(result.at(3).toBool());
        QVERIFY(result.at(4).toString().isEmpty());
        QVERIFY(!result.at(5).toMap().isEmpty());
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), before);
        stored.close();
        QVERIFY(QFile::exists(testProfilesPath() + QStringLiteral("/_current.json")));

        source.execute(QStringLiteral("try-stale"), QStringLiteral("tryDraft"),
                       QStringLiteral("service_source"),
                       {{QStringLiteral("draft"), draft},
                        {QStringLiteral("sourceRevision"), QString()}}, 0);
        QCOMPARE(completed.size(), 1);
        const QList<QVariant> rejected = completed.takeFirst();
        QVERIFY(!rejected.at(3).toBool());
        QCOMPARE(rejected.at(4).toString(), QStringLiteral("conflict"));
        QVERIFY(stored.open(QIODevice::ReadOnly));
        QCOMPARE(stored.readAll(), before);
    }
    void catalogFilterAndFacetUseReplicatedRows()
    {
        Fixture f;
        const QVariantList filtered = f.service->filterProfiles(
            f.service->allProfilesList(), {{QStringLiteral("favorites"), true}}, QString(), {},
            f.service->favoriteProfiles());
        QCOMPARE(filtered.size(), 1);
        QCOMPARE(filtered.first().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("a.json"));

        const QVariantMap counts = f.service->facetCounts(f.service->allProfilesList(), {}, QString(), {},
                                                        f.service->favoriteProfiles());
        QCOMPARE(counts.value(QStringLiteral("favorites")).toInt(), 1);
        QCOMPARE(counts.value(QStringLiteral("tea")).toInt(), 1);
        QCOMPARE(f.service->installedProfileTitles(),
                 QStringList({QStringLiteral("A"), QStringLiteral("B")}));
        QCOMPARE(f.service->beverageBucketForTitle(QStringLiteral("A")), QStringLiteral("espresso"));
        QCOMPARE(f.service->beverageBucketForTitle(QStringLiteral("B")), QStringLiteral("tea"));
        QCOMPARE(f.service->beverageBucketForTitle(QStringLiteral("missing")), QString());
    }

    void everyReplicatedStateFieldUpdatesTheFacade()
    {
        Fixture f;
        QSignalSpy stateChanged(f.service, &ProfileService::stateChanged);
        f.source.setErrorMessage(QStringLiteral("catalog warning"));
        f.source.setReady(false);
        f.source.setLoading(true);
        f.source.setCatalogRevision(8);
        f.source.setAllProfilesList({row(QStringLiteral("c.json"), QStringLiteral("C"), 1)});
        f.source.setAvailableProfiles({row(QStringLiteral("c.json"), QStringLiteral("C"), 1)});
        f.source.setInstalledProfileTitles({QStringLiteral("C")});
        f.source.setBaseProfileName(QStringLiteral("c.json"));
        f.source.setPreviousProfileName(QStringLiteral("b.json"));
        f.source.setProfileModified(true);
        f.source.setCurrentProfileReadOnly(true);
        f.source.setProfileUsage({{QStringLiteral("c.json"), 4}});
        f.source.setFavoriteProfiles({QVariantMap{{QStringLiteral("name"), QStringLiteral("C")},
                                                {QStringLiteral("filename"), QStringLiteral("c.json")}}});
        f.source.setFavoriteProfileOrder(QStringLiteral("custom"));
        f.source.setAutoLoadProfileFilename(QStringLiteral("c.json"));
        f.source.setAutoLoadRevertMinutes(7);
        f.source.setProfileSummaries({{QStringLiteral("C"), QVariantMap{{QStringLiteral("baseTempC"), 93.0}}}});
        f.source.setCurrentProfileSummary({{QStringLiteral("name"), QStringLiteral("C")},
                                           {QStringLiteral("stepTempsC"), QVariantList{93.0, 94.0}}});
        f.source.setRoastAffinities({{QStringLiteral("C"), QStringList{QStringLiteral("light")}}});
        f.source.setGrindDirections({{QStringLiteral("C"), QVariantMap{{QStringLiteral("A"), QStringLiteral("finer")}}}});
        f.source.setFlowCalibration({
            {QStringLiteral("perProfileFlowCalVersion"), 2},
            {QStringLiteral("autoFlowCalibration"), true},
            {QStringLiteral("flowCalibrationMultiplier"), 1.23},
            {QStringLiteral("profiles"), QVariantMap{
                {QStringLiteral("c.json"), QVariantMap{
                    {QStringLiteral("effectiveFlowCalibration"), 1.7},
                    {QStringLiteral("hasProfileFlowCalibration"), true}
                }}
            }}
        });

        QTRY_COMPARE(f.service->errorMessage(), QStringLiteral("catalog warning"));
        QTRY_VERIFY(!f.service->ready());
        QTRY_VERIFY(f.service->loading());
        QTRY_COMPARE(f.service->catalogRevision(), qint64(8));
        QTRY_COMPARE(f.service->allProfilesList().size(), 1);
        QTRY_COMPARE(f.service->availableProfiles().size(), 1);
        QTRY_COMPARE(f.service->installedProfileTitles(), QStringList{QStringLiteral("C")});
        QTRY_COMPARE(f.service->baseProfileName(), QStringLiteral("c.json"));
        QTRY_COMPARE(f.service->previousProfileName(), QStringLiteral("b.json"));
        QTRY_VERIFY(f.service->profileModified());
        QTRY_VERIFY(f.service->isCurrentProfileReadOnly());
        QTRY_COMPARE(f.service->profileUsage().value(QStringLiteral("c.json")).toInt(), 4);
        QTRY_VERIFY(f.service->isFavoriteProfile(QStringLiteral("c.json")));
        QTRY_COMPARE(f.service->favoriteProfileOrder(), QStringLiteral("custom"));
        QTRY_COMPARE(f.service->autoLoadProfileFilename(), QStringLiteral("c.json"));
        QTRY_COMPARE(f.service->autoLoadRevertMinutes(), 7);
        QTRY_COMPARE(f.service->profileSummaryForTitle(QStringLiteral("C"))
                         .value(QStringLiteral("baseTempC")).toDouble(), 93.0);
        QTRY_COMPARE(f.service->currentProfileSummary().value(QStringLiteral("name")).toString(),
                     QStringLiteral("C"));
        QTRY_COMPARE(f.service->roastAffinities().value(QStringLiteral("C")).toStringList(),
                     QStringList{QStringLiteral("light")});
        QTRY_COMPARE(f.service->grindDirectionBetween(QStringLiteral("C"), QStringLiteral("A")),
                     QStringLiteral("finer"));
        QTRY_COMPARE(f.service->flowCalibration().value(QStringLiteral("perProfileFlowCalVersion")).toInt(), 2);
        QTRY_VERIFY(f.service->flowCalibration().value(QStringLiteral("autoFlowCalibration")).toBool());
        QTRY_COMPARE(f.service->flowCalibration().value(QStringLiteral("flowCalibrationMultiplier")).toDouble(), 1.23);
        QTRY_COMPARE(f.service->flowCalibration().value(QStringLiteral("profiles")).toMap()
                         .value(QStringLiteral("c.json")).toMap()
                         .value(QStringLiteral("effectiveFlowCalibration")).toDouble(), 1.7);
        f.source.setReady(true);
        QTRY_VERIFY(f.service->ready());
        QVERIFY(stateChanged.count() > 0);
    }

    void detailsAreCorrelatedCachedAndInvalidatedByCatalogRevision()
    {
        Fixture f;
        QSignalSpy detailReady(f.service, &ProfileService::profileDetailReady);
        const QString requestId = f.service->requestProfileDetail(QStringLiteral("a.json"));
        const QString secondId = f.service->requestProfileDetail(QStringLiteral("b.json"));
        QVERIFY(!requestId.isEmpty() && !secondId.isEmpty());
        QTRY_COMPARE(f.source.detailCalls, 2);
        emit f.source.profileDetailResult(QStringLiteral("unknown-id"), QStringLiteral("a.json"),
                                          {{QStringLiteral("title"), QStringLiteral("wrong")}}, {});
        QCoreApplication::processEvents();
        QCOMPARE(detailReady.count(), 0);
        f.source.returnDetail(secondId, {{QStringLiteral("title"), QStringLiteral("B")},
                                         {QStringLiteral("steps"), QVariantList{4, 5}}});
        QTRY_COMPARE(detailReady.count(), 1);
        QCOMPARE(detailReady.first().at(0).toString(), secondId);
        QCOMPARE(detailReady.first().at(1).toString(), QStringLiteral("b.json"));
        f.source.returnDetail(requestId, {{QStringLiteral("title"), QStringLiteral("A")},
                                         {QStringLiteral("steps"), QVariantList{1, 2, 3}}});
        QTRY_COMPARE(detailReady.count(), 2);
        QCOMPARE(detailReady.last().at(0).toString(), requestId);
        QCOMPARE(f.service->m_detailCache.value(QStringLiteral("a.json"))
                     .value(QStringLiteral("steps")).toList().size(), 3);
        QCOMPARE(f.service->m_detailCache.value(QStringLiteral("b.json"))
                     .value(QStringLiteral("steps")).toList().size(), 2);

        f.source.setCatalogRevision(2);
        QTRY_VERIFY(f.service->m_detailCache.value(QStringLiteral("a.json")).isEmpty());
        QTRY_VERIFY(f.service->m_detailCache.value(QStringLiteral("b.json")).isEmpty());

        QSignalSpy knowledgeReady(f.service, &ProfileService::knowledgeReady);
        const QString knowledgeId = f.service->requestKnowledge(
            QStringLiteral("A"), QStringLiteral("{\"title\":\"A\"}"));
        QTRY_VERIFY(f.source.knowledgeRequests.contains(knowledgeId));
        emit f.source.knowledgeResult(QStringLiteral("unrelated-id"), QStringLiteral("A"),
                                      QStringLiteral("{}"), {}, {});
        emit f.source.knowledgeResult(knowledgeId, QStringLiteral("A"),
                                      QStringLiteral("{\"title\":\"wrong\"}"), {}, {});
        QCoreApplication::processEvents();
        QCOMPARE(knowledgeReady.count(), 0);
        f.source.returnKnowledge(knowledgeId,
            {{QStringLiteral("hasKnowledge"), true}, {QStringLiteral("content"), QStringLiteral("notes")}});
        QTRY_COMPARE(knowledgeReady.count(), 1);
        QCOMPARE(knowledgeReady.first().at(0).toString(), knowledgeId);
        QCOMPARE(knowledgeReady.first().at(1).toString(), QStringLiteral("A"));
        QCOMPARE(knowledgeReady.first().at(2).toString(), QStringLiteral("{\"title\":\"A\"}"));
        QCOMPARE(knowledgeReady.first().at(3).toMap().value(QStringLiteral("content")).toString(),
                 QStringLiteral("notes"));
    }

    void mutationsCarryCurrentRevisionAndDisconnectDoesNotReplay()
    {
        Fixture f;
        QSignalSpy completed(f.service, &ProfileService::operationCompleted);
        const QString completedId = f.service->toggleFavoriteProfile(QStringLiteral("a.json"));
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(completed.first().at(0).toString(), completedId);
        QVERIFY(completed.first().at(3).toBool());
        QCOMPARE(f.source.lastExpectedRevision, qint64(1));
        QCOMPARE(f.source.executeCalls, 1);

        f.source.holdOperation = true;
        const QString pendingId = f.service->renameProfile(QStringLiteral("b.json"),
                                                           QStringLiteral("B renamed"));
        QTRY_VERIFY(!f.source.pendingId.isEmpty());
        QCOMPARE(f.source.lastFields.value(QStringLiteral("title")).toString(),
                 QStringLiteral("B renamed"));
        const int callsWhileHeld = f.source.executeCalls;
        const QString rejectedId = f.service->deleteProfile(QStringLiteral("a.json"));
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(completed.last().at(0).toString(), rejectedId);
        QVERIFY(!completed.last().at(3).toBool());
        QCOMPARE(completed.last().at(4).toString(), QStringLiteral("busy"));
        QCOMPARE(f.source.executeCalls, callsWhileHeld);
        f.service->setNode(nullptr);
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(completed.last().at(0).toString(), pendingId);
        QVERIFY(!completed.last().at(3).toBool());
        const int calls = f.source.executeCalls;
        f.service->setNode(&f.client);
        QTRY_VERIFY(f.service->ready());
        QCoreApplication::processEvents();
        QCOMPARE(f.source.executeCalls, calls);
        QCOMPARE(completed.count(), 3);
    }

    // An edit must reach the machine, and only the fields its editor shows can be changed.
    void profileToolEditsWhatTheEditorShows()
    {
        ProfileTool f;
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);
        f.transport.clearWrites();

        const QJsonObject edited = f.call("edit", {{"targetWeightG", 40}, {"pourFlowMlPerSec", 2.5}, {"recommendedDoseG", 20.5}});
        QVERIFY2(edited["success"].toBool(), qPrintable(edited["error"].toString()));
        QCOMPARE(edited["editorType"].toString(), QString("dflow"));
        QCOMPARE(f.profileManager.profileTargetWeight(), 40.0);
        QCOMPARE(f.profileManager.profileRecommendedDose(), 20.5);
        QVERIFY(!f.writesTo(DE1::Characteristic::HEADER_WRITE).isEmpty());
        QVERIFY(!f.writesTo(DE1::Characteristic::FRAME_WRITE).isEmpty());

        QJsonObject shown = f.call("get");
        QCOMPARE(shown["pourFlowMlPerSec"].toDouble(), 2.5);
        QCOMPARE(shown["recommendedDoseG"].toDouble(), 20.5);
        QVERIFY(shown["unsavedChanges"].toBool());
        QVERIFY(!shown.contains("steps") && !shown.contains("holdFlowMlPerSec"));

        // Another editor's field, and the rest of that call, change nothing.
        const QString refused = f.error("edit", {{"targetWeightG", 30}, {"holdFlowMlPerSec", 1}});
        QVERIFY2(refused.contains("holdFlowMlPerSec") && refused.contains("pourFlowMlPerSec"), qPrintable(refused));
        QVERIFY(f.error("edit").contains("nothing to change"));
        QCOMPARE(f.profileManager.profileTargetWeight(), 40.0);

        // 0 is no recommendation, not one of zero grams.
        QVERIFY(f.call("edit", {{"recommendedDoseG", 0}})["success"].toBool());
        QVERIFY(!f.profileManager.profileHasRecommendedDose());
        QVERIFY(f.call("get")["recommendedDoseG"].isNull());
    }

    void profileToolChecksAdvancedStepsBeforeAnyEdit()
    {
        ProfileTool f;
        loadAdvancedProfile(f);
        const QJsonObject before = f.call("get");
        const QJsonArray steps = before["steps"].toArray();
        QCOMPARE(steps.size(), 1);
        f.transport.clearWrites();

        const auto edit = [&](const QJsonArray& frames) {
            return f.error("edit", {{"recommendedDoseG", 18}, {"steps", frames}});
        };
        const auto with = [&](const QString& key, const QJsonValue& value) {
            QJsonObject frame = steps.first().toObject();
            if (value.isUndefined()) frame.remove(key);
            else frame[key] = value;
            return frame;
        };
        QVERIFY(edit({}).contains("every step"));
        QVERIFY(edit({with("name", QJsonValue::Undefined)}).contains("steps[0].name"));
        QVERIFY(edit({with("name", 42)}).contains("steps[0].name"));
        QVERIFY(edit({with("temperature", QJsonValue::Undefined)}).contains("steps[0].temperature"));
        QVERIFY(edit({with("temperature", 200)}).contains("steps[0].temperature"));
        QVERIFY(edit({steps.first(), with("flow", "fast")}).contains("steps[1].flow"));
        QVERIFY(edit({with("exit_pressure_over", QJsonValue::Undefined)}).contains("steps[0].exit_type"));
        QCOMPARE(f.call("get"), before);
        QVERIFY(f.writesTo(DE1::Characteristic::FRAME_WRITE).isEmpty());

        // Unnamed frames are editable in Decenza but can trigger a Decaid portability warning.
        ScopedWarningFilter unnamedFrame("Decaid.*step\\[0\\] missing 'name' \\| profile:");
        QCOMPARE(edit({with("name", "")}), QString());
        QCOMPARE(f.call("get")["steps"].toArray().first().toObject()["name"].toString(), QString());
        QVERIFY(!f.writesTo(DE1::Characteristic::FRAME_WRITE).isEmpty());
    }

    void profileToolTemperatures()
    {
        ProfileTool f;
        loadDFlowProfile(f, "D-Flow / Temperatures", 36.0, 93.0, /*withInfuse=*/true);
        // The machine brews the steps, so they all shift with the first one's temperature.
        QCOMPARE(f.error("edit", {{"firstStepTemperatureC", 91}}), QString());
        for (const ProfileFrame& frame : f.profileManager.currentProfile().steps())
            QCOMPARE(frame.temperature, 91.0);
        QCOMPARE(f.call("get")["firstStepTemperatureC"].toDouble(), 91.0);
        QVERIFY(f.error("edit", {{"firstStepTemperatureC", 300}}).contains("firstStepTemperatureC"));
        QVERIFY(f.error("edit", {{"pourTemperatureC", 200}}).contains("pourTemperatureC"));

        f.profileManager.loadProfileFromJson(QJsonDocument(QJsonObject{
            {"title", "Mcp Steps"}, {"legacy_profile_type", "settings_2a"}, {"espresso_temperature", 90.0},
            {"target_weight", 36.0}, {"temp_steps_enabled", true},
            {"temperature_presets", QJsonArray{90.0, 88.0, 88.0, 88.0}}}).toJson());
        QCOMPARE(f.call("get")["tempStepsEnabled"], QJsonValue(true));
        // Off stays off with a new start temperature; a later step's own turns them on.
        QCOMPARE(f.error("edit", {{"tempStepsEnabled", false}, {"tempStartC", 92}}), QString());
        QJsonObject shown = f.call("get");
        QCOMPARE(shown["tempStepsEnabled"], QJsonValue(false));
        QCOMPARE(shown["tempDeclineC"].toDouble(), 92.0);
        QCOMPARE(f.error("edit", {{"tempHoldC", 89}}), QString());
        shown = f.call("get");
        QCOMPARE(shown["tempStepsEnabled"], QJsonValue(true));
        QCOMPARE(shown["tempHoldC"].toDouble(), 89.0);
        QCOMPARE(shown["tempDeclineC"].toDouble(), 92.0);
    }

    // Saving never replaces another profile, and a built-in one cannot be changed at all.
    void profileToolKeepsOtherProfiles()
    {
        clearTestProfileStore();
        ProfileTool f;
        const QJsonObject created = f.call("create", {{"editorType", "dflow"}, {"title", "Mcp First"}});
        QVERIFY2(created["success"].toBool(), qPrintable(created["error"].toString()));
        QCOMPARE(created["title"].toString(), QString("D-Flow / Mcp First"));
        const QString first = created["filename"].toString();
        QCOMPARE(f.error("save", {{"title", "D-Flow / Mcp Second"}}), QString());
        QVERIFY(f.error("save", {{"title", "D-Flow / Mcp First"}}).contains("Another profile"));

        const auto row = [&](const QString& filename) {
            for (const QJsonValue& value : f.call("list")["profiles"].toArray())
                if (value["filename"].toString() == filename) return value.toObject();
            return QJsonObject();
        };
        QVERIFY(row(first)["favorite"].toBool());
        QCOMPARE(row(first)["category"].toString(), QString("D-Flow"));
        QVERIFY(row("default")["readOnly"].toBool());
        QCOMPARE(f.call("list", {{"nameContains", "mcp"}})["count"].toInt(), 2);

        // Only a favorite can be the profile the app returns to; "" picks none.
        QVERIFY(f.error("auto_load", {{"filename", "default"}}).contains("favorite"));
        QCOMPARE(f.error("auto_load", {{"filename", first}}), QString());
        QVERIFY(row(first)["autoLoad"].toBool());
        QCOMPARE(f.error("auto_load", {{"filename", ""}}), QString());
        QVERIFY(!row(first)["autoLoad"].toBool());

        ScopedWarningFilter refusals("cannot rename built-in profile|deleteProfile|duplicateProfile");
        QCOMPARE(f.error("activate", {{"filename", "default"}}), QString());
        QCOMPARE(f.error("edit", {{"targetWeightG", 41}}), QString());
        QVERIFY(f.error("save").contains("cannot be changed"));
        QVERIFY(f.error("rename", {{"filename", "default"}, {"title", "Mine"}}).contains("built-in"));
        QVERIFY(f.error("delete", {{"filename", "default"}}).contains("in use"));
        QVERIFY(f.error("delete", {{"filename", "best_practice_light_roast"}}).contains("cannot be deleted"));
        QVERIFY(f.error("duplicate", {{"filename", first}, {"title", "D-Flow / Mcp Second"}}).contains("Another profile"));
        QVERIFY(f.error("rename", {{"filename", "no_such"}, {"title", "Mine"}}).contains("no profile"));

        const QJsonObject renamed = f.call("rename", {{"filename", first}, {"title", "D-Flow / Mcp Renamed"}});
        QCOMPARE(renamed["title"].toString(), QString("D-Flow / Mcp Renamed"));
        QCOMPARE(renamed, row(first));
        // The title's prefix is what opens the D-Flow editor.
        const QJsonObject copy = f.call("duplicate", {{"filename", first}, {"title", "Mcp Copy"}});
        QCOMPARE(copy["editorType"].toString(), QString("advanced"));
        QCOMPARE(copy, row(copy["filename"].toString()));

        for (const bool wanted : {true, false, false, true})
            QCOMPARE(f.call("favorite", {{"filename", first}, {"favorite", wanted}})["favorite"], QJsonValue(wanted));
        QCOMPARE(f.error("delete", {{"filename", first}}), QString());
        QVERIFY(row(first).isEmpty());
    }

    void profileToolImportAsksBeforeATakenTitle()
    {
        ProfileTool f;
        QVERIFY(f.error("import").contains("shareCode"));
        QJsonObject reply;
        const auto start = [&](const QJsonObject& args) {
            QString error;
            reply = {};
            f.registry.callAsyncTool("profile", args, 2, error, [&](const QJsonObject& r) { reply = r; });
        };
        // The app cancels an import whose title is taken, whether Visualizer gave it or the client.
        const auto refusedAsTaken = [&](const QString& operation) {
            emit f.importer.duplicateFound(f.importer.id, "Taken");
            QCOMPARE(f.importer.calls.last().first, QString("cancelPending"));
            emit f.importer.operationCompleted(f.importer.id, operation, false, {}, "cancelled");
            QVERIFY(reply["error"].toString().contains("already have"));
        };
        start({{"action", "import"}, {"shareCode", "AB12"}});
        refusedAsTaken("importFromShareCode");

        const QJsonObject titled{{"action", "import"}, {"visualizerShotId", "x"}, {"title", "Mine"}};
        start(titled);
        QCOMPARE(f.importer.calls.last(), std::pair(QString("importFromShotId"), QVariantMap{{"shotId", "x"}, {"name", "Mine"}}));
        emit f.importer.operationCompleted(f.importer.id, "importFromShotId", true, {{"title", "Mine"}}, {});
        QCOMPARE(reply["title"].toString(), QString("Mine"));
        start(titled);
        refusedAsTaken("importFromShotId");
    }
};

QTEST_GUILESS_MAIN(ProfileServiceTest)
#include "tst_profileservice.moc"
