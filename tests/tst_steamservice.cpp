#include <QtTest>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QRegularExpression>
#include <limits>
#include <memory>
#include "remote/steamservice_qml.h"
#include "rep_steamservice_source.h"
#include "models/steamdatamodel.h"
#include "core/steamgraphupdate.h"
#include "network/steamhealthsnapshot.h"

class TestSteamSource final : public SteamStateSimpleSource
{
    Q_OBJECT
public:
    using SteamStateSimpleSource::setSteamTimeout;
    using SteamStateSimpleSource::setPlannedSteamDurationSec;
    using SteamStateSimpleSource::setEditorRevision;
    using SteamStateSimpleSource::setHostId;
    using SteamStateSimpleSource::setWarningSnapshot;
    using SteamStateSimpleSource::setGraphUpdate;
    using SteamStateSimpleSource::setSteamPitcherPresets;
    using SteamStateSimpleSource::setSelectedSteamPitcher;
    using SteamStateSimpleSource::setSelectedSteamPitcherDisplayIndex;
    using SteamStateSimpleSource::setMilkAutoCaptureEnabled;
    using SteamStateSimpleSource::setLastSteamMilkG;
    using SteamStateSimpleSource::setDeviceConnected;
    using SteamStateSimpleSource::setSteamTemperatureActual;
    using SteamStateSimpleSource::setSteamTemperature;
    using SteamStateSimpleSource::setSteamHeaterOn;
    using SteamStateSimpleSource::setShotTime;
    using SteamStateSimpleSource::setMilkProbePresent;
    using SteamStateSimpleSource::setMilkTemperatureC;
    using SteamStateSimpleSource::setMilkTargetC;
    using SteamStateSimpleSource::setMilkStopActive;
    QVariantMap snapshotForSync;
    int snapshotRequests = 0;
    QVariantMap currentGraphSnapshot() override {
        ++snapshotRequests;
        return snapshotForSync.isEmpty() ? graphUpdate() : snapshotForSync;
    }
    int calls = 0;
    QStringList operations;
    QVariantMap lastFields;
    QVariantMap execute(QString operation, QVariantMap fields,
                        QString revision) override
    {
        ++calls;
        operations.append(operation);
        lastFields = fields;
        if (revision != editorRevision())
            return {{QStringLiteral("success"), false},
                    {QStringLiteral("message"), QStringLiteral("Conflict")},
                    {QStringLiteral("newRevision"), editorRevision()}};
        return {{QStringLiteral("success"), true},
                {QStringLiteral("result"), QVariantMap{{QStringLiteral("operation"), operation}}},
                {QStringLiteral("newRevision"), editorRevision()}};
    }

    void setWarnings(const SteamHealthSnapshot::Snapshot& snapshot)
    {
        setWarningSnapshot(snapshot.toJson().toVariantMap());
    }
};

class tst_SteamService : public QObject
{
    Q_OBJECT

    // The declarations of these read-only properties, as the QML file has them.
    static QString qmlProperties(const QString& path, const QStringList& names)
    {
        QFile file(QStringLiteral(DECENZA_SOURCE_DIR) + path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const QString sourceText = QString::fromUtf8(file.readAll());
        QString declarations;
        for (const QString& name : names) {
            const QRegularExpression expression(QStringLiteral(
                R"((readonly property \w+ %1:\s*(?:\{[\s\S]*?\n    \}|[^\n]+(?:\n {8,}[^\n]+)*)))").arg(name));
            const auto match = expression.match(sourceText);
            if (!match.hasMatch()) {
                QTest::qFail(qPrintable(name + QStringLiteral(" not found")), __FILE__, __LINE__);
                return {};
            }
            declarations += match.captured(1) + QLatin1Char('\n');
        }
        return declarations.replace(QStringLiteral("SteamService."), QStringLiteral("steam."));
    }

private slots:
    void init() { QTest::failOnWarning(); RemoteService::setPublishedNode(nullptr); }
    void cleanup() { RemoteService::setPublishedNode(nullptr); }

    void generatedStateAndQueuedCompletion()
    {
        TestSteamSource source;
        source.setSteamTimeout(30);
        source.setEditorRevision(QStringLiteral("revision-a"));
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        QRemoteObjectNode clientNode;
        QVERIFY(clientNode.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&clientNode);
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QCOMPARE(service->state()->steamTimeout(), 30);
        source.setSteamTimeout(45);
        QTRY_COMPARE(service->state()->steamTimeout(), 45);
        QSignalSpy completed(service, &SteamService::completed);
        const QString id = service->request(QStringLiteral("test"), {}, QStringLiteral("revision-a"));
        QVERIFY(!id.isEmpty());
        QCOMPARE(completed.count(), 0); // Caller can store its correlation ID before completion.
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(completed.at(0).at(0).toString(), id);
        QVERIFY(completed.at(0).at(2).toBool());
        QCOMPARE(source.calls, 1);
        QVERIFY(!service->busy());

        // Quick taps and Stop go out before the first reply; a setting still waits its turn.
        source.setEditorRevision({});
        QTRY_VERIFY(service->editorRevision().isEmpty());
        completed.clear();
        service->request(QStringLiteral("step-milk-target"), {}, {});
        service->request(QStringLiteral("step-milk-target"), {}, {});
        const QString refused = service->request(QStringLiteral("set-milk-target"), {}, {});
        service->request(QStringLiteral("steam-stop"), {}, {});
        QVERIFY(service->busy());
        QTRY_COMPARE(completed.count(), 4);
        QVERIFY(!service->busy());
        QCOMPARE(source.operations.mid(1), QStringList({QStringLiteral("step-milk-target"),
            QStringLiteral("step-milk-target"), QStringLiteral("steam-stop")}));
        for (const auto& reply : completed)
            QCOMPARE(reply.at(2).toBool(), reply.at(0).toString() != refused);
    }

    void pitcherReadoutsAndDurationUseTheSharedSteamState()
    {
        const QVariantMap pitcher{{QStringLiteral("name"), QStringLiteral("Small pitcher")},
            {QStringLiteral("duration"), 180}, {QStringLiteral("pitcherWeightG"), 310.0},
            {QStringLiteral("secondsPerGram"), 0.15}};
        const QVariantMap off{{QStringLiteral("disabled"), true}, {QStringLiteral("builtin"), true}};
        TestSteamSource source;
        source.setSteamPitcherPresets({pitcher, off});
        source.setSelectedSteamPitcher(0);
        source.setSelectedSteamPitcherDisplayIndex(0);
        source.setMilkAutoCaptureEnabled(true);
        source.setLastSteamMilkG(200.0);
        source.setSteamTimeout(65);
        source.setPlannedSteamDurationSec(65);
        source.setDeviceConnected(true);
        source.setSteamTemperatureActual(130.0);
        source.setSteamTemperature(155.0);
        source.setSteamHeaterOn(true);
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QString bindings;
        const QList<QPair<QString, QStringList>> bindingSources{
            {QStringLiteral("/qml/components/SteamPlanText.qml"),
                {QStringLiteral("_preset"), QStringLiteral("_presetOff"), QStringLiteral("_pitcherName"),
                 QStringLiteral("_targetMilk"), QStringLiteral("_duration"), QStringLiteral("_milkStr"), QStringLiteral("_durStr")}},
            {QStringLiteral("/qml/components/layout/items/MilkWeightItem.qml"),
                {QStringLiteral("liveMilkG"), QStringLiteral("milkG")}},
            {QStringLiteral("/qml/components/layout/items/SteamTemperatureItem.qml"),
                {QStringLiteral("currentTemp"), QStringLiteral("targetTemp"),
                 QStringLiteral("heaterOff"), QStringLiteral("readoutText")}}
        };
        for (const auto& entry : bindingSources) {
            const QString declarations = qmlProperties(entry.first, entry.second);
            QVERIFY(!declarations.isEmpty());
            bindings += declarations;
        }
        bindings.replace(QStringLiteral("PreparationService.state."), QStringLiteral("preparation."));
        bindings.replace(QStringLiteral("SteamLabels.temperatureText"), QStringLiteral("temperatureText"));
        QQmlComponent planComponent(&engine);
        planComponent.setData(QStringLiteral(R"QML(
            import QtQml
            QtObject {
                id: root
                required property var steam
                property QtObject preparation: QtObject { property real sessionMeasuredMilkG: 0 }
                function temperatureText(off, temperature) { return off ? "Off" : String(temperature) }
                %1
            }
        )QML").arg(bindings).toUtf8(), QUrl());
        std::unique_ptr<QObject> plan(planComponent.createWithInitialProperties(
            {{QStringLiteral("steam"), QVariant::fromValue(service)}}));
        QVERIFY2(plan, qPrintable(planComponent.errorString()));
        QCOMPARE(plan->property("_targetMilk").toDouble(), 0.0);
        QCOMPARE(plan->property("_duration").toInt(), 0);
        QCOMPARE(plan->property("milkG").toDouble(), 0.0);
        QCOMPARE(plan->property("readoutText").toString(), QString(QChar(0x2014)));
        RemoteService::setPublishedNode(&node);
        service->setNode(&node);
        QTRY_VERIFY(service->ready());
        QTRY_COMPARE(plan->property("_pitcherName").toString(), QStringLiteral("Small pitcher"));
        QCOMPARE(plan->property("_targetMilk").toDouble(), 200.0);
        QCOMPARE(plan->property("_duration").toInt(), 65);
        QCOMPARE(plan->property("milkG").toDouble(), 200.0);
        QCOMPARE(plan->property("currentTemp").toDouble(), 130.0);
        QCOMPARE(plan->property("targetTemp").toDouble(), 155.0);
        QCOMPARE(plan->property("readoutText").toString(), QStringLiteral("130"));
        auto* preparation = plan->property("preparation").value<QObject*>();
        QVERIFY(preparation);
        QVERIFY(preparation->setProperty("sessionMeasuredMilkG", 100.0));
        QCOMPARE(plan->property("_targetMilk").toDouble(), 100.0);
        QCOMPARE(plan->property("_duration").toInt(), 65);
        QCOMPARE(plan->property("milkG").toDouble(), 100.0);

        QCOMPARE(service->state()->steamPitcherPresets().size(), 2);
        QCOMPARE(service->state()->selectedSteamPitcher(), 0);
        QCOMPARE(service->getSteamPitcherPreset(0), pitcher);
        QVERIFY(service->steamPitcherNameTaken(QStringLiteral("  SMALL PITCHER ")));
        QVERIFY(service->steamPitcherNameTaken(QStringLiteral("heater OFF")));
        QVERIFY(!service->steamPitcherNameTaken(QStringLiteral("Small pitcher"), 0));
        // The pure preset preview remains available independently of the host
        // operation plan, which also accounts for locks and current milk.
        QCOMPARE(service->state()->lastSteamMilkG(), 200.0);
        QCOMPARE(service->effectiveSteamDurationSec(0, 100.0), 15);
        QCOMPARE(service->effectiveSteamDurationSec(0, 1000.0), 120);
        QCOMPARE(service->effectiveSteamDurationSec(0, std::numeric_limits<double>::max()), 120);
        QCOMPARE(service->effectiveSteamDurationSec(0, 0.0), 180);
        QCOMPARE(service->effectiveSteamDurationSec(0, std::numeric_limits<double>::quiet_NaN()), 180);
        QCOMPARE(service->effectiveSteamDurationSec(-1, 100.0), 0);

        QVariantMap fasterPitcher = pitcher;
        fasterPitcher.insert(QStringLiteral("secondsPerGram"), 0.25);
        source.setSteamPitcherPresets({fasterPitcher, off});
        QTRY_COMPARE(service->effectiveSteamDurationSec(0, 100.0), 25);
        // A historical/captured milk label cannot override the host's chosen
        // timeout. Only the host's preparation policy publishes a new duration.
        QCOMPARE(plan->property("_duration").toInt(), 65);
        source.setPlannedSteamDurationSec(25);
        QTRY_COMPARE(plan->property("_duration").toInt(), 25);
        source.setMilkAutoCaptureEnabled(false);
        QTRY_COMPARE(service->effectiveSteamDurationSec(0, 100.0), 180);
        QCOMPARE(plan->property("_duration").toInt(), 25);
        source.setSteamTimeout(47);
        source.setPlannedSteamDurationSec(47);
        QTRY_COMPARE(plan->property("_duration").toInt(), 47);
        QVariantMap renamed = pitcher;
        renamed.insert(QStringLiteral("name"), QStringLiteral("Large pitcher"));
        renamed.insert(QStringLiteral("duration"), 45);
        source.setSteamPitcherPresets({renamed, off});
        QTRY_COMPARE(service->getSteamPitcherPreset(0), renamed);
        QTRY_COMPARE(plan->property("_pitcherName").toString(), QStringLiteral("Large pitcher"));
        QCOMPARE(plan->property("_duration").toInt(), 47);
        QCOMPARE(service->effectiveSteamDurationSec(0, 100.0), 45);
        source.setSelectedSteamPitcher(-1);
        source.setSelectedSteamPitcherDisplayIndex(1);
        source.setPlannedSteamDurationSec(0);
        QTRY_COMPARE(service->state()->selectedSteamPitcherDisplayIndex(), 1);
        QVERIFY(service->getSteamPitcherPreset(-1).value(QStringLiteral("disabled")).toBool());
        QTRY_VERIFY(plan->property("_presetOff").toBool());
        QTRY_COMPARE(plan->property("_duration").toInt(), 0);

        renamed.insert(QStringLiteral("duration"), std::numeric_limits<double>::max());
        source.setSteamPitcherPresets({renamed, off});
        QTRY_COMPARE(service->effectiveSteamDurationSec(0, 100.0), 0);
        QVERIFY(host.disableRemoting(&source));
        QTRY_VERIFY(!service->ready());
        QCOMPARE(plan->property("_targetMilk").toDouble(), 0.0);
        QCOMPARE(plan->property("readoutText").toString(), QString(QChar(0x2014)));
        QCOMPARE(plan->property("milkG").toDouble(), 100.0); // Still owned by PreparationService.
        QVERIFY(preparation->setProperty("sessionMeasuredMilkG", 0.0));
        QCOMPARE(plan->property("milkG").toDouble(), 0.0);
        service->setNode(nullptr);
        QVERIFY(!service->ready());
        QVERIFY(service->getSteamPitcherPreset(0).isEmpty());
        QCOMPARE(service->effectiveSteamDurationSec(0, 100.0), 0);
        QCOMPARE(plan->property("_targetMilk").toDouble(), 0.0);
        QCOMPARE(plan->property("_duration").toInt(), 0);
        QCOMPARE(plan->property("_pitcherName").toString(), QString());
    }

    void theSteamPageCountsTowardsWhateverEndsTheSteam()
    {
        TestSteamSource source;
        source.setSteamTimeout(45);
        source.setShotTime(12.0);
        source.setMilkTargetC(60.0);
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        QString bindings = qmlProperties(QStringLiteral("/qml/pages/SteamPage.qml"),
            {QStringLiteral("milkProbePresent"), QStringLiteral("milkStopActive"),
             QStringLiteral("flushCountdownShown"), QStringLiteral("elapsedText"),
             QStringLiteral("liveProgressText"), QStringLiteral("liveMilkDetailText")});
        QVERIFY(!bindings.isEmpty());
        bindings.remove(QStringLiteral("SteamLabels."));
        QQmlComponent component(&engine);
        component.setData(QStringLiteral(R"QML(
            import QtQml
            QtObject {
                required property var steam
                property bool isSteamHeating: false
                property bool isPuffing: false
                property string steamTempPairText: ""
                function temperaturePairText(off, now, target) { return now + " / " + target }
                function milkText(celsius) { return "Milk " + celsius }
                %1
            }
        )QML").arg(bindings).toUtf8(), QUrl());
        std::unique_ptr<QObject> page(component.createWithInitialProperties(
            {{QStringLiteral("steam"), QVariant::fromValue(service)}}));
        QVERIFY2(page, qPrintable(component.errorString()));

        QVERIFY(!page->property("milkProbePresent").toBool());
        QCOMPARE(page->property("liveProgressText").toString(), QStringLiteral("12.0s / 45s"));

        // A probe with the target off: the time still ends the steam.
        source.setMilkTemperatureC(42.5);
        source.setMilkProbePresent(true);
        QTRY_VERIFY(page->property("milkProbePresent").toBool());
        QCOMPARE(page->property("liveProgressText").toString(), QStringLiteral("12.0s / 45s"));
        QCOMPARE(page->property("liveMilkDetailText").toString(), QStringLiteral("Milk 42.5"));

        source.setMilkStopActive(true);
        QTRY_COMPARE(page->property("liveProgressText").toString(), QStringLiteral("42.5 / 60"));
        QCOMPARE(page->property("liveMilkDetailText").toString(), QStringLiteral("12.0s"));
    }

    void conflictAndDisconnectNeverReplay()
    {
        TestSteamSource source;
        source.setEditorRevision(QStringLiteral("revision-b"));
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        QRemoteObjectNode clientNode;
        QVERIFY(clientNode.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&clientNode);
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QSignalSpy completed(service, &SteamService::completed);
        service->request(QStringLiteral("test"), {}, QStringLiteral("old-revision"));
        QTRY_COMPARE(completed.count(), 1);
        QVERIFY(!completed.at(0).at(2).toBool());
        const QString id = service->request(QStringLiteral("test"), {}, QStringLiteral("revision-b"));
        service->setNode(nullptr);
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(completed.at(1).at(0).toString(), id);
        QVERIFY(!completed.at(1).at(2).toBool());
        QVERIFY(!service->ready());
        QVERIFY(!service->busy());
        const QString detachedId = service->request(QStringLiteral("detached"), {}, QStringLiteral("revision-b"));
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(completed.at(2).at(0).toString(), detachedId);
        QVERIFY(!completed.at(2).at(2).toBool());
        // Detaching may race with a request already sent to the host. Let that
        // original request settle, then ensure reconnect does not replay it.
        QTRY_COMPARE(source.calls, 2);
        service->setNode(&clientNode);
        QTRY_VERIFY(service->ready());
        QCoreApplication::sendPostedEvents();
        QCOMPARE(source.calls, 2);
        QCOMPARE(completed.count(), 3);
    }

    void warningLedgerBaselinesAndResumesByHost()
    {
        TestSteamSource source;
        source.setHostId(QStringLiteral("host-a"));
        SteamHealthSnapshot::Snapshot warnings;
        SteamHealthSnapshot::Warning initial;
        initial.id = 1;
        initial.sessionId = QStringLiteral("c8a5f76f-049b-43fe-9f77-214a5a15eb62");
        initial.kind = SteamHealthSnapshot::Kind::PressureTooHigh;
        QVERIFY(SteamHealthSnapshot::appendBoundedEvent(&warnings, initial));
        source.setWarnings(warnings);

        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        auto clientNode = std::make_unique<QRemoteObjectNode>();
        QVERIFY(clientNode->connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(clientNode.get());
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QSignalSpy pressure(service, &SteamService::pressureTooHigh);
        QSignalSpy missed(service, &SteamService::warningEventsMissed);
        QTRY_VERIFY(service->ready());

        auto addPressure = [&warnings](qint64 id) {
            SteamHealthSnapshot::Warning event;
            event.id = id;
            event.sessionId = QStringLiteral("c8a5f76f-049b-43fe-9f77-214a5a15eb62");
            event.kind = SteamHealthSnapshot::Kind::PressureTooHigh;
            QVERIFY(SteamHealthSnapshot::appendBoundedEvent(&warnings, event));
        };

        QCoreApplication::processEvents();
        QCOMPARE(pressure.count(), 0); // First snapshot is a baseline.

        service->setNode(nullptr);
        clientNode.reset();
        addPressure(2);
        source.setWarnings(warnings);
        clientNode = std::make_unique<QRemoteObjectNode>();
        QVERIFY(clientNode->connectToNode(host.hostUrl()));
        service->setNode(clientNode.get());
        QTRY_VERIFY(service->ready());
        QTRY_COMPARE(pressure.count(), 1); // Same host resumes after the last cursor.
        QCOMPARE(missed.count(), 0);

        service->setNode(nullptr);
        clientNode.reset();
        addPressure(3);
        source.setWarnings(warnings);
        source.setHostId(QStringLiteral("host-b"));
        clientNode = std::make_unique<QRemoteObjectNode>();
        QVERIFY(clientNode->connectToNode(host.hostUrl()));
        service->setNode(clientNode.get());
        QTRY_VERIFY(service->ready());
        QCoreApplication::processEvents();
        QCOMPARE(pressure.count(), 1); // A new host starts from a clean baseline.

        addPressure(4);
        source.setWarnings(warnings);
        QTRY_COMPARE(pressure.count(), 2);

        warnings.events.clear();
        warnings.oldestEventId = 10;
        warnings.latestEventId = 11;
        for (qint64 id : {10, 11})
            addPressure(id);
        source.setWarnings(warnings);
        QTRY_COMPARE(missed.count(), 1);
        QCOMPARE(missed.at(0).at(0).toInt(), 5);
        QTRY_COMPARE(pressure.count(), 4);
    }

    void graphSnapshotsPreserveNestedSeriesPairs()
    {
        TestSteamSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("steam-test:///service")),
                                QRemoteObjectHost::AllowExternalRegistration));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        RemoteService::setPublishedNode(&host);
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        const auto pair = [](double x, double y) {
            return QVariant::fromValue(QVariantList{x, y});
        };
        const QVariantList pressure{pair(0.0, 1.0), pair(0.25, 2.0)};
        const QVariantList flow{pair(0.0, 3.0), pair(0.25, 4.0)};
        const QVariantList temperature{pair(0.0, 90.0), pair(0.25, 91.0)};
        source.setGraphUpdate({{QStringLiteral("revision"), 2},
                                 {QStringLiteral("rawTime"), 0.25},
                                 {QStringLiteral("pressure"), pressure},
                                 {QStringLiteral("flow"), flow},
                                 {QStringLiteral("temperature"), temperature},
                                 {QStringLiteral("flowGoalPoints"), QVariantList{}}});

        QTRY_COMPARE(service->graph()->sampleCount(), 2);
        QCOMPARE(service->graph()->pressureData().at(1), QPointF(0.25, 2.0));
        QCOMPARE(service->graph()->flowData().at(1), QPointF(0.25, 4.0));
        QCOMPARE(service->graph()->temperatureData().at(1), QPointF(0.25, 91.0));
    }

    void graphStreamAppendsAndResynchronizesMissingHistory()
    {
        SteamDataModel graph;
        SteamGraphUpdate::Publisher publisher;
        graph.addFlowGoalPoint(0, 2);
        graph.addSample(0, 1, 2, 130);
        publisher.next(graph); // The joining client only sees the latest delta.
        graph.addSample(1, 1, 2, 130);
        TestSteamSource source;
        source.setHostId(QStringLiteral("stream-host"));
        source.snapshotForSync = SteamGraphUpdate::capture(graph);
        source.setGraphUpdate(publisher.next(graph));
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_COMPARE(service->graph()->sampleCount(), 2);
        QCOMPARE(source.snapshotRequests, 1);
        QSignalSpy goalChanges(service->graph(), &SteamDataModel::flowGoalPointsChanged);
        qsizetype transmittedPoints = 0;
        for (int i = 2; i < 302; ++i) {
            graph.addSample(i, 1, 2, 130);
            const auto delta = publisher.next(graph);
            QVERIFY(delta.contains(QStringLiteral("baseRevision")));
            QVERIFY(!delta.contains(QStringLiteral("flowGoalPoints")));
            transmittedPoints += delta.value(QStringLiteral("pressure")).toList().size()
                + delta.value(QStringLiteral("flow")).toList().size()
                + delta.value(QStringLiteral("temperature")).toList().size();
            source.setGraphUpdate(delta);
            QTRY_COMPARE(service->graph()->revision(), graph.revision());
        }
        QCOMPARE(transmittedPoints, 900); // Three new points per sample, independent of history length.
        QCOMPARE(goalChanges.size(), 0);
        QCOMPARE(source.snapshotRequests, 1);
        QCOMPARE(service->graph()->pressureData(), graph.pressureData());
        graph.addSample(302, 3, 4, 140);
        publisher.next(graph); // Simulate one lost publication.
        graph.addSample(303, 3, 4, 140);
        source.snapshotForSync = SteamGraphUpdate::capture(graph);
        source.setGraphUpdate(publisher.next(graph));
        QTRY_COMPARE(service->graph()->sampleCount(), 304);
        QCOMPARE(source.snapshotRequests, 2);
        QCOMPARE(service->graph()->temperatureData(), graph.temperatureData());
        QCOMPARE(goalChanges.size(), 0);
        // An older publication cannot roll the client back.
        source.setGraphUpdate(SteamGraphUpdate::capture(graph, 303, graph.revision() - 1));
        QCoreApplication::processEvents();
        QCOMPARE(service->graph()->sampleCount(), 304);
        // Clearing starts a fresh graph and publisher cursor.
        graph.clear();
        publisher.reset();
        graph.addSample(0, 5, 6, 120);
        source.setGraphUpdate(publisher.next(graph));
        QTRY_COMPARE(service->graph()->sampleCount(), 1);
        QCOMPARE(service->graph()->pressureData().first(), QPointF(0, 5));
        QCOMPARE(goalChanges.size(), 1);
        // A new host epoch may restart revisions below the previous graph's cursor.
        SteamDataModel restartedGraph;
        restartedGraph.addSample(0, 9, 8, 125);
        source.snapshotForSync = SteamGraphUpdate::capture(restartedGraph);
        source.setHostId(QStringLiteral("restarted-host"));
        QTRY_COMPARE(service->graph()->revision(), restartedGraph.revision());
        QCOMPARE(service->graph()->pressureData().first(), QPointF(0, 9));
        restartedGraph.addSample(1, 7, 6, 126);
        source.setGraphUpdate(SteamGraphUpdate::capture(restartedGraph, 1, 1, false));
        QTRY_COMPARE(service->graph()->sampleCount(), 2);
        QCOMPARE(service->graph()->pressureData(), restartedGraph.pressureData());
    }

    void nodeDestructionInvalidatesFacade()
    {
        TestSteamSource source;
        const QVariant points = QVariant::fromValue(
            QVariantList{QVariant::fromValue(QVariantList{0.0, 1.0})});
        source.setGraphUpdate({{QStringLiteral("revision"), 1},
                                 {QStringLiteral("rawTime"), 0.0},
                                 {QStringLiteral("pressure"), points},
                                 {QStringLiteral("flow"), points},
                                 {QStringLiteral("temperature"), points},
                                 {QStringLiteral("flowGoalPoints"), QVariantList{}}});
        auto host = std::make_unique<QRemoteObjectHost>();
        QVERIFY(host->setHostUrl(QUrl(QStringLiteral("steam-test:///service")),
                                 QRemoteObjectHost::AllowExternalRegistration));
        QVERIFY(host->enableRemoting<SteamStateSourceAPI>(&source));
        RemoteService::setPublishedNode(host.get());
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QTRY_COMPARE(service->graph()->sampleCount(), 1);

        host.reset();
        QCoreApplication::processEvents();
        // A destroyed node must not leave a valid-looking facade backed by its
        // obsolete replica; callers can safely request the disconnected state.
        service->setNode(nullptr);
        QTRY_VERIFY(!service->ready());
        QVERIFY(service->graph()->sampleCount() == 0);
    }

    void hostIdentityChangeIsObservedBeforeNextWarning()
    {
        TestSteamSource source;
        source.setHostId(QStringLiteral("host-a"));
        SteamHealthSnapshot::Snapshot warnings;
        auto addPressure = [&warnings](qint64 id) {
            SteamHealthSnapshot::Warning event;
            event.id = id;
            event.sessionId = QStringLiteral("c8a5f76f-049b-43fe-9f77-214a5a15eb62");
            event.kind = SteamHealthSnapshot::Kind::PressureTooHigh;
            QVERIFY(SteamHealthSnapshot::appendBoundedEvent(&warnings, event));
        };
        addPressure(10);
        source.setWarnings(warnings);

        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("steam-test:///service")),
                                QRemoteObjectHost::AllowExternalRegistration));
        QVERIFY(host.enableRemoting<SteamStateSourceAPI>(&source));
        RemoteService::setPublishedNode(&host);
        QQmlEngine engine;
        SteamService* service = SteamServiceForeign::create(&engine, &engine);
        QSignalSpy pressure(service, &SteamService::pressureTooHigh);
        QTRY_VERIFY(service->ready());
        QCOMPARE(pressure.count(), 0); // Existing events are not replayed.

        // Change only the host identity first, leaving warningSnapshot intact.
        source.setHostId(QStringLiteral("host-b"));
        QTRY_COMPARE(service->state()->hostId(), QStringLiteral("host-b"));
        addPressure(11);
        source.setWarnings(warnings);
        QTRY_COMPARE(pressure.count(), 1);
    }
};

QTEST_MAIN(tst_SteamService)
#include "tst_steamservice.moc"
