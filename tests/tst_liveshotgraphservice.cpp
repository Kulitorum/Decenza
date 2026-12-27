#include <QtTest>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QQmlComponent>
#include <QFileInfo>
#include <QMetaProperty>
#include <memory>

#include "remote/liveshotgraphservice_qml.h"
#include "remote/liveshotgraphservicesource.h"
#include "machine/frameexitreason.h"
#include "models/shotdatamodel.h"
#include "rendering/fastlinerenderer.h"

#include <cmath>
#include <limits>

namespace {
class PaintableLine final : public FastLineRenderer
{
public:
    using FastLineRenderer::updatePaintNode;
};

QVariantList points(std::initializer_list<QPointF> values)
{
    QVariantList result;
    for (const QPointF& value : values) {
        if (std::isnan(value.x()) && std::isnan(value.y()))
            result.append(QVariant::fromValue(QVariantList{QVariant{}, QVariant{}}));
        else
            result.append(QVariant::fromValue(value));
    }
    return result;
}

QVariantMap makeSnapshot(const QVariantList& pressure = {})
{
    QVariantMap series;
    for (const QString& name : {
             QStringLiteral("pressure"), QStringLiteral("flow"), QStringLiteral("temperature"),
             QStringLiteral("temperatureMix"), QStringLiteral("weight"), QStringLiteral("weightFlow"),
             QStringLiteral("resistance"), QStringLiteral("conductance"), QStringLiteral("darcyResistance"),
             QStringLiteral("priorPressure"), QStringLiteral("priorFlow"), QStringLiteral("priorWeight")})
        series.insert(name, name == QLatin1String("pressure") ? pressure : QVariantList{});
    return {
        {QStringLiteral("series"), series},
        {QStringLiteral("rawTime"), 0.0},
        {QStringLiteral("maxTime"), 5.0},
        {QStringLiteral("stopTime"), -1.0},
        {QStringLiteral("weightAtStop"), 0.0},
        {QStringLiteral("finalWeight"), 0.0},
        {QStringLiteral("phaseMarkers"), QVariantList{}},
        {QStringLiteral("pressureGoalPoints"), QVariantList{}},
        {QStringLiteral("flowGoalPoints"), QVariantList{}},
        {QStringLiteral("temperatureGoalPoints"), QVariantList{}},
        {QStringLiteral("temperatureMixGoalPoints"), QVariantList{}},
        {QStringLiteral("portalSamples"), QVariantList{}},
        {QStringLiteral("portalSampleCount"), 0},
        {QStringLiteral("portalEcMin"), 0.0},
        {QStringLiteral("portalEcMax"), 0.1},
        {QStringLiteral("profileTargetWeight"), 0.0},
        {QStringLiteral("machineTargetWeight"), 0.0}
    };
}
}

class TestLiveShotGraphSource final : public LiveShotGraphStateSimpleSource
{
    Q_OBJECT
public:
    TestLiveShotGraphSource()
    {
        setPackageId(QStringLiteral("package-test"));
        setHostId(QStringLiteral("host-test"));
        setReady(true);
        setEpoch(2);
        setSequence(4);
        m_snapshot = makeSnapshot(points({QPointF(1, 2), QPointF(2, 3)}));
    }

    void requestSnapshot(QString requestId) override
    {
        ++snapshotRequests;
        emit snapshotResult(requestId, epoch(), sequence(), m_snapshot, {});
    }

    void appendPoint(double x, double y, qint64 sequence, bool emitDelta = true)
    {
        QVariantMap series = m_snapshot.value(QStringLiteral("series")).toMap();
        QVariantList pressure = series.value(QStringLiteral("pressure")).toList();
        pressure.append(QVariant::fromValue(QPointF(x, y)));
        series.insert(QStringLiteral("pressure"), pressure);
        m_snapshot.insert(QStringLiteral("series"), series);
        m_snapshot.insert(QStringLiteral("rawTime"), x);
        setSequence(sequence);
        if (emitDelta) {
            emit graphDelta({
                {QStringLiteral("type"), QStringLiteral("append")},
                {QStringLiteral("epoch"), epoch()},
                {QStringLiteral("sequence"), sequence},
                {QStringLiteral("append"), QVariantMap{{QStringLiteral("pressure"), points({QPointF(x, y)})}}},
                {QStringLiteral("rawTime"), x}
            });
        }
    }

    void reset(const QVariantMap& snapshot)
    {
        m_snapshot = snapshot;
        setEpoch(epoch() + 1);
        setSequence(1);
        emit graphDelta({
            {QStringLiteral("type"), QStringLiteral("reset")},
            {QStringLiteral("epoch"), epoch()},
            {QStringLiteral("sequence"), sequence()},
            {QStringLiteral("snapshot"), snapshot},
            {QStringLiteral("reason"), QString()}
        });
    }

    using LiveShotGraphStateSimpleSource::setSequence;
    void setSnapshotForTest(const QVariantMap& snapshot) { m_snapshot = snapshot; }
    int snapshotRequests = 0;

private:
    QVariantMap m_snapshot;
};

class tst_LiveShotGraphService : public QObject
{
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(); RemoteService::setPublishedNode(nullptr); }
    void cleanup() { RemoteService::setPublishedNode(nullptr); }

    void rendererDrawCountTracksGrowthAndClear()
    {
        PaintableLine line;
        line.setSize(QSizeF(200, 100));
        std::unique_ptr<QSGNode> node;
        const auto drawCount = [&] {
            node.reset(line.updatePaintNode(node.release(), nullptr));
            return static_cast<QSGGeometryNode*>(node.get())->geometry()->vertexCount();
        };
        QCOMPARE(drawCount(), 0);
        line.appendPoint(0.2, 0.3);
        QCOMPARE(drawCount(), 3);
        line.appendPoint(0.7, 0.8);
        QCOMPARE(drawCount(), 4);
        line.clear();
        QCOMPARE(drawCount(), 0);
        line.setPoints({{0.1, 0.1}, {0.5, 0.5}, {0.9, 0.1}});
        QCOMPARE(drawCount(), 6);
        line.setMaxX(line.minX());
        QCOMPARE(drawCount(), 0);
    }

    void midShotJoinAndAppendDelta()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QCOMPARE(service->epoch(), qint64(2));
        QCOMPARE(service->sequence(), qint64(4));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).size(), qsizetype(2));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).at(1), QPointF(2, 3));

        source.appendPoint(3, 4, 5);
        QTRY_COMPARE(service->sequence(), qint64(5));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).size(), qsizetype(3));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).last(), QPointF(3, 4));
        QCOMPARE(service->rawTime(), 3.0);
        QCOMPARE(source.snapshotRequests, 1);
    }

    void weightDeltasDoNotInvalidateMarkersOrGoalCurves()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QSignalSpy markers(service, &LiveShotGraphService::phaseMarkersChanged);
        QSignalSpy pressure(service, &LiveShotGraphService::pressureGoalPointsChanged);
        QSignalSpy flow(service, &LiveShotGraphService::flowGoalPointsChanged);
        QSignalSpy temperature(service, &LiveShotGraphService::temperatureGoalPointsChanged);
        QSignalSpy mix(service, &LiveShotGraphService::temperatureMixGoalPointsChanged);
        // Load the shipping typed graph input and bind it to the real facade.
        // This catches QML sequence invalidation in addition to C++ signal counts.
        const QString graphDataPath = QFINDTESTDATA("../qml/components/ShotGraphData.qml");
        QVERIFY(!graphDataPath.isEmpty());
        QQmlComponent adapter(&engine);
        adapter.setData(R"(
            import QtQml
            ShotGraphData {
                required property QtObject graph
                rawTime: graph.rawTime
                phaseMarkers: graph.phaseMarkers
                pressureGoalPoints: graph.pressureGoalPoints
                flowGoalPoints: graph.flowGoalPoints
                temperatureGoalPoints: graph.temperatureGoalPoints
                temperatureMixGoalPoints: graph.temperatureMixGoalPoints
                finalWeight: graph.finalWeight
            }
        )", QUrl::fromLocalFile(QFileInfo(graphDataPath).absolutePath()
                               + QStringLiteral("/LiveGraphBindingProbe.qml")));
        std::unique_ptr<QObject> binding(adapter.createWithInitialProperties({
            {QStringLiteral("graph"), QVariant::fromValue(service)}}));
        QVERIFY2(binding, qPrintable(adapter.errorString()));
        const auto signalFor = [&](const char* property) {
            return binding->metaObject()->property(binding->metaObject()->indexOfProperty(property)).notifySignal();
        };
        QSignalSpy qmlMarkers(binding.get(), signalFor("phaseMarkers"));
        QSignalSpy qmlPressure(binding.get(), signalFor("pressureGoalPoints"));
        QSignalSpy qmlFlow(binding.get(), signalFor("flowGoalPoints"));
        QSignalSpy qmlTemperature(binding.get(), signalFor("temperatureGoalPoints"));
        QSignalSpy qmlMix(binding.get(), signalFor("temperatureMixGoalPoints"));
        const QList<QSignalSpy*> collections{&markers, &pressure, &flow, &temperature, &mix,
            &qmlMarkers, &qmlPressure, &qmlFlow, &qmlTemperature, &qmlMix};

        QVariantMap curves{
            {QStringLiteral("phaseMarkers"), QVariantList{QVariantMap{
                {QStringLiteral("time"), 1.0}, {QStringLiteral("label"), QStringLiteral("Pour")}}}},
            {QStringLiteral("pressureGoalPoints"), QVariantList{
                QVariant::fromValue(points({QPointF(1, 4), QPointF(2, 5)}))}},
            {QStringLiteral("flowGoalPoints"), QVariantList{
                QVariant::fromValue(points({QPointF(1, 2), QPointF(2, 3)}))}},
            {QStringLiteral("temperatureGoalPoints"), points({QPointF(1, 93)})},
            {QStringLiteral("temperatureMixGoalPoints"), points({QPointF(1, 92)})}
        };
        QVariantMap delta = curves;
        delta.insert(QStringLiteral("type"), QStringLiteral("append"));
        delta.insert(QStringLiteral("epoch"), source.epoch());
        delta.insert(QStringLiteral("sequence"), 5);
        source.setSequence(5);
        emit source.graphDelta(delta);
        QTRY_COMPARE(service->sequence(), qint64(5));
        for (const auto* spy : collections) QCOMPARE(spy->size(), 1);
        QCOMPARE(service->phaseMarkers(), curves.value("phaseMarkers").toList());

        // Resending identical curves must also preserve the QML arrays.
        delta.insert(QStringLiteral("sequence"), 6);
        source.setSequence(6);
        emit source.graphDelta(delta);
        for (int i = 0; i < 100; ++i) {
            source.setSequence(7 + i);
            emit source.graphDelta({
                {QStringLiteral("type"), QStringLiteral("append")},
                {QStringLiteral("epoch"), source.epoch()},
                {QStringLiteral("sequence"), 7 + i},
                {QStringLiteral("append"), QVariantMap{
                    {QStringLiteral("weight"), points({QPointF(3 + i, i)})}}},
                {QStringLiteral("finalWeight"), double(i)}
            });
        }
        QTRY_COMPARE(service->sequence(), qint64(106));
        QCOMPARE(service->finalWeight(), 99.0);
        QCOMPARE(binding->property("finalWeight").toDouble(), 99.0);
        QCOMPARE(service->m_series.value(QStringLiteral("weight")).size(), 100);
        for (const auto* spy : collections) QCOMPARE(spy->size(), 1);

        // A real marker change invalidates that collection alone.
        const QVariantList changedMarkers{QVariantMap{
            {QStringLiteral("time"), 2.0}, {QStringLiteral("label"), QStringLiteral("Finish")}}};
        source.setSequence(107);
        emit source.graphDelta({
            {QStringLiteral("type"), QStringLiteral("append")},
            {QStringLiteral("epoch"), source.epoch()},
            {QStringLiteral("sequence"), 107},
            {QStringLiteral("phaseMarkers"), changedMarkers}
        });
        QTRY_COMPARE(service->phaseMarkers(), changedMarkers);
        QCOMPARE(markers.size(), 2);
        QCOMPARE(qmlMarkers.size(), 2);
        for (const auto* spy : {&pressure, &flow, &temperature, &mix,
                               &qmlPressure, &qmlFlow, &qmlTemperature, &qmlMix}) QCOMPARE(spy->size(), 1);

        source.reset(makeSnapshot());
        QTRY_VERIFY(service->phaseMarkers().isEmpty());
        QCOMPARE(markers.size(), 3);
        QCOMPARE(qmlMarkers.size(), 3);
        for (const auto* spy : {&pressure, &flow, &temperature, &mix,
                               &qmlPressure, &qmlFlow, &qmlTemperature, &qmlMix}) QCOMPARE(spy->size(), 2);
    }

    void sequenceGapRequestsFreshSnapshotAndResetReplacesCurves()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        // The source has advanced one point without sending its delta. A later
        // sequence gap causes an explicit snapshot request and recovers the point.
        source.appendPoint(3, 4, 5, false);
        source.appendPoint(4, 5, 6);
        QTRY_COMPARE(service->sequence(), qint64(6));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).size(), qsizetype(4));
        QCOMPARE(source.snapshotRequests, 2);

        source.reset(makeSnapshot(points({QPointF(0, 9)})));
        QTRY_COMPARE(service->epoch(), qint64(3));
        QCOMPARE(service->sequence(), qint64(1));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).size(), qsizetype(1));
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).first(), QPointF(0, 9));
    }

    void snapshotCollectionsPublishEvenWhenBufferedDeltaNeedsAnotherSnapshot()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QSignalSpy markers(service, &LiveShotGraphService::phaseMarkersChanged);
        QSignalSpy goals(service, &LiveShotGraphService::temperatureGoalPointsChanged);

        // Hold the host replies so we can deliver a snapshot with a gap in its
        // buffered suffix, followed by the recovery snapshot with the same lists.
        const QSignalBlocker holdReplies(&source);
        service->requestSnapshot();
        QVERIFY(!service->ready());
        service->receiveDelta({
            {QStringLiteral("type"), QStringLiteral("append")},
            {QStringLiteral("epoch"), 2},
            {QStringLiteral("sequence"), 7},
            {QStringLiteral("rawTime"), 3.0}
        });
        QCOMPARE(service->m_bufferedDeltas.size(), 1);
        QVariantMap snapshot = makeSnapshot();
        const QVariantList updatedMarkers{QVariantMap{
            {QStringLiteral("time"), 1.0}, {QStringLiteral("label"), QStringLiteral("Pour")}}};
        snapshot.insert(QStringLiteral("phaseMarkers"), updatedMarkers);
        snapshot.insert(QStringLiteral("temperatureGoalPoints"), points({QPointF(1, 93)}));
        service->receiveSnapshot(service->m_pendingSnapshotId, 2, 5, snapshot, {});
        QVERIFY(!service->ready()); // Sequence 6 is missing; another snapshot is pending.
        QCOMPARE(service->phaseMarkers(), updatedMarkers);
        QCOMPARE(markers.size(), 1);
        QCOMPARE(goals.size(), 1);

        service->receiveSnapshot(service->m_pendingSnapshotId, 2, 7, snapshot, {});
        QVERIFY(service->ready());
        QCOMPARE(markers.size(), 1);
        QCOMPARE(goals.size(), 1);
    }

    void snapshotAndResetRejectInvalidPortalOrdering()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());

        QVariantMap invalid = makeSnapshot();
        invalid.insert(QStringLiteral("portalSamples"), QVariantList{
            QVariantMap{{QStringLiteral("time"), 2.0}, {QStringLiteral("ecRaw"), 10.0},
                        {QStringLiteral("temperatureC"), 90.0}, {QStringLiteral("breakBefore"), false}},
            QVariantMap{{QStringLiteral("time"), 1.0}, {QStringLiteral("ecRaw"), 11.0},
                        {QStringLiteral("temperatureC"), 91.0}, {QStringLiteral("breakBefore"), false}}
        });
        invalid.insert(QStringLiteral("portalSampleCount"), 2);
        source.reset(invalid);
        QTRY_VERIFY(!service->ready()
                    && service->errorMessage().contains(QStringLiteral("snapshot"), Qt::CaseInsensitive));
        QCOMPARE(service->portalSamples().size(), 0);
    }

    void initialSnapshotRejectsInvalidPortalOrdering()
    {
        TestLiveShotGraphSource source;
        QVariantMap invalid = makeSnapshot();
        invalid.insert(QStringLiteral("portalSamples"), QVariantList{
            QVariantMap{{QStringLiteral("time"), 3.0}, {QStringLiteral("ecRaw"), 10.0},
                        {QStringLiteral("temperatureC"), 90.0}, {QStringLiteral("breakBefore"), false}},
            QVariantMap{{QStringLiteral("time"), 2.0}, {QStringLiteral("ecRaw"), 11.0},
                        {QStringLiteral("temperatureC"), 91.0}, {QStringLiteral("breakBefore"), false}}
        });
        invalid.insert(QStringLiteral("portalSampleCount"), 2);
        source.setSnapshotForTest(invalid);
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(!service->ready()
                    && service->errorMessage().contains(QStringLiteral("snapshot"), Qt::CaseInsensitive));
        QCOMPARE(service->portalSamples().size(), 0);
    }

    void goalSuffixPreservesSegmentsAndPairedNanBreaks()
    {
        TestLiveShotGraphSource source;
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY_WITH_TIMEOUT(service->ready(), 5000);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        source.setSequence(5);
        emit source.graphDelta({
            {QStringLiteral("type"), QStringLiteral("append")},
            {QStringLiteral("epoch"), source.epoch()},
            {QStringLiteral("sequence"), 5},
            {QStringLiteral("goalAppend"), QVariantMap{
                {QStringLiteral("pressure"), QVariantList{QVariantMap{
                    {QStringLiteral("segment"), 0},
                    {QStringLiteral("points"), points({QPointF(1, 4)})}
                }}},
                {QStringLiteral("temperature"), points({QPointF(nan, nan)})}
            }}
        });
        QTRY_VERIFY_WITH_TIMEOUT(service->temperatureGoalPoints().size() == 1, 5000);
        const QVariantList pressureSegments = service->pressureGoalPoints();
        QCOMPARE(pressureSegments.size(), 1);
        QCOMPARE(pressureSegments.first().toList().first().toPointF(), QPointF(1, 4));
        const QPointF temperatureBreak = service->temperatureGoalPoints().first().toPointF();
        QVERIFY(std::isnan(temperatureBreak.x()) && std::isnan(temperatureBreak.y()));
    }

    void nativeSourcePublishesMidShotSnapshotAndCorrections()
    {
        ShotDataModel model;
        model.clear(); // Starts the same periodic flush used at native shot start.
        NativeLiveShotGraphSource source(model, nullptr, nullptr);
        source.setIdentity(QStringLiteral("package-native"), QStringLiteral("host-native"));
        QVERIFY(source.ready());
        QSignalSpy deltas(&source, &LiveShotGraphStateSource::graphDelta);
        QSignalSpy snapshots(&source, &LiveShotGraphStateSource::snapshotResult);
        QTRY_VERIFY(deltas.count() >= 1);
        deltas.clear(); // Ignore the initial empty epoch baseline.

        model.addSample(1.0, 2.0, 1.0, 90.0, 80.0, 3.0, 2.0, 92.0, 82.0);
        QTRY_VERIFY(deltas.count() >= 1);
        const QVariantMap append = deltas.last().at(0).toMap();
        QCOMPARE(append.value(QStringLiteral("type")).toString(), QStringLiteral("append"));
        QCOMPARE(append.value(QStringLiteral("append")).toMap()
                     .value(QStringLiteral("pressure")).toList().size(), qsizetype(1));
        const QVariantMap goalAppend = append.value(QStringLiteral("goalAppend")).toMap();
        QCOMPARE(goalAppend.value(QStringLiteral("temperature")).toList().size(), qsizetype(1));
        QCOMPARE(goalAppend.value(QStringLiteral("temperature")).toList()
                     .constFirst().toPointF(), QPointF(1, 92));
        QCOMPARE(goalAppend.value(QStringLiteral("pressure")).toList().size(), qsizetype(1));

        source.requestSnapshot(QStringLiteral("f7d332db-b1e1-44e7-9e85-3ee17084575f"));
        QCOMPARE(snapshots.count(), 1);
        const QVariantMap snapshot = snapshots.constFirst().at(3).toMap();
        QCOMPARE(snapshot.value(QStringLiteral("series")).toMap()
                     .value(QStringLiteral("pressure")).toList().size(), qsizetype(1));
        const QVariantList pressureGoals = snapshot.value(QStringLiteral("pressureGoalPoints")).toList();
        QCOMPARE(pressureGoals.size(), 1);
        QCOMPARE(pressureGoals.first().metaType().id(), QMetaType::QVariantList);
        QCOMPARE(pressureGoals.first().toList().size(), 1);

        const qsizetype beforeCorrection = deltas.count();
        model.smoothWeightFlowRate();
        QTRY_VERIFY(deltas.count() > beforeCorrection);
        QCOMPARE(deltas.last().at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("reset"));

        const qsizetype beforeClear = deltas.count();
        model.clear();
        QTRY_VERIFY(deltas.count() > beforeClear);
        QCOMPARE(deltas.last().at(0).toMap().value(QStringLiteral("type")).toString(), QStringLiteral("reset"));
        QCOMPARE(deltas.last().at(0).toMap().value(QStringLiteral("snapshot")).toMap()
                     .value(QStringLiteral("series")).toMap()
                     .value(QStringLiteral("pressure")).toList().size(), qsizetype(0));
    }

    // The plot changes height when a shot starts, after an earlier shot's curves were set.
    void aCurveFollowsItsItemsSize()
    {
        struct Renderer : FastLineRenderer { using FastLineRenderer::updatePaintNode; } line;
        line.setPoints({{0, 0}, {1, 0}});
        QSGNode* node = nullptr;
        for (const double height : {100.0, 50.0}) {
            line.setSize({200, height});
            node = line.updatePaintNode(node, nullptr);
            const auto* vertex = static_cast<QSGGeometryNode*>(node)->geometry()->vertexDataAsPoint2D();
            QCOMPARE((vertex[0].y + vertex[1].y) / 2, float(height));
        }
        delete node;
    }

    void priorShotArrivesMidShotAndGoesWithTheNext()
    {
        ShotDataModel model;
        NativeLiveShotGraphSource source(model, nullptr, nullptr);
        source.setIdentity(QStringLiteral("package-native"), QStringLiteral("host-native"));
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<LiveShotGraphStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        QQmlEngine engine;
        auto* service = LiveShotGraphServiceForeign::create(&engine, &engine);
        QTRY_VERIFY(service->ready());
        QCOMPARE(service->priorShotEnd(), 0.0);

        model.addSample(1.0, 2.0, 1.0, 90.0, 80.0, 3.0, 2.0, 92.0, 82.0);
        const PriorShotCurves prior{{{0, 1}, {30, 9}}, {{0, 4}, {15, 2}, {30, 2}}, {{30, 36}}};
        model.setPriorShot(prior);
        QTRY_COMPARE(service->priorShotEnd(), 30.0);
        QCOMPARE(service->m_series.value(QStringLiteral("priorPressure")), prior.pressure);
        QCOMPARE(service->m_series.value(QStringLiteral("priorFlow")), prior.flow);
        QCOMPARE(service->m_series.value(QStringLiteral("priorWeight")), prior.weight);
        QCOMPARE(service->m_series.value(QStringLiteral("pressure")).size(), 1);

        model.clear();
        QTRY_COMPARE(service->priorShotEnd(), 0.0);
    }

    // The live graph names what ended each step as it ends, and the last one when the shot stops.
    void markersNameWhatEndedEachStep()
    {
        ProfileFrame filling;
        filling.exitIf = true;
        filling.exitType = QStringLiteral("pressure_over");
        filling.exitPressureOver = 3.0;
        ProfileFrame pouring;
        pouring.seconds = 60.0;
        const QList<ProfileFrame> steps{filling, pouring};

        ShotDataModel model;
        const auto endedBy = [&model](int marker) {
            return model.phaseMarkersVariant().at(marker).toMap().value(QStringLiteral("endedBy")).toMap();
        };
        model.addPhaseMarker(0.0, QStringLiteral("Filling"), 0);
        model.markStepEndings(steps, std::nullopt);
        QVERIFY(endedBy(0).isEmpty());

        model.addPhaseMarker(5.0, QStringLiteral("Pouring"), 1, true, QStringLiteral("pressure"));
        model.markStepEndings(steps, std::nullopt);
        QCOMPARE(endedBy(0), (QVariantMap{{"pressureOverBar", 3.0}}));
        QVERIFY(endedBy(1).isEmpty());

        model.markStopAt(25.0);
        model.markStepEndings(steps, FrameExit::ShotStop{QStringLiteral("weight"), 36.0, 0.0, 25.0});
        QCOMPARE(endedBy(0), (QVariantMap{{"pressureOverBar", 3.0}}));
        QCOMPARE(endedBy(1), (QVariantMap{{"weightG", 36.0}}));
        QVERIFY(endedBy(2).isEmpty());
        // Samples go on arriving after the stop.
        model.addSample(25.2, 4.0, 2.0, 90.0, 80.0, 0.0, 2.0, 92.0, 82.0, 1, true);
        QCOMPARE(endedBy(1), (QVariantMap{{"weightG", 36.0}}));
    }

    // The machine ends a step faster than it reports, so the crossing can first show in the next one.
    void aCrossingSeenJustAfterTheStepNamesItsEndingLive()
    {
        ProfileFrame filling;
        filling.seconds = 25.0;
        filling.exitIf = true;
        filling.exitType = QStringLiteral("pressure_over");
        filling.exitPressureOver = 3.0;
        ProfileFrame pouring;
        pouring.seconds = 60.0;

        ShotDataModel model;
        const auto fillingEndedBy = [&model] {
            return model.phaseMarkersVariant().at(0).toMap().value(QStringLiteral("endedBy")).toMap();
        };
        const auto sample = [&model](double time, double pressure, int step) {
            model.addSample(time, pressure, 4.0, 90.0, 80.0, 0.0, 4.0, 92.0, 82.0, step, true);
        };
        model.addPhaseMarker(0.0, QStringLiteral("Filling"), 0);
        sample(4.8, 1.0, 0);
        model.addPhaseMarker(5.0, QStringLiteral("Pouring"), 1, true, QStringLiteral("pressure_unconfirmed"));
        model.markStepEndings({filling, pouring}, std::nullopt);
        sample(5.0, 2.0, 1);
        QVERIFY(fillingEndedBy().isEmpty());

        QSignalSpy changed(&model, &ShotDataModel::phaseMarkersChanged);
        sample(5.2, 3.1, 1);
        QCOMPARE(fillingEndedBy(), (QVariantMap{{"pressureOverBar", 3.0}}));
        sample(5.4, 4.0, 1);
        QCOMPARE(changed.count(), 1);
    }

    void unchangedFlushDoesNotEmitDuplicateDelta()
    {
        ShotDataModel model;
        NativeLiveShotGraphSource source(model, nullptr, nullptr);
        source.setIdentity(QStringLiteral("package-native"), QStringLiteral("host-native"));
        QSignalSpy deltas(&source, &LiveShotGraphStateSource::graphDelta);
        model.addSample(1.0, 2.0, 1.0, 90.0, 80.0, 3.0, 2.0, 92.0, 82.0);
        QTRY_COMPARE(deltas.count(), 1);
        model.flushed(); // A duplicate notification with unchanged vectors is a no-op.
        QCOMPARE(deltas.count(), 1);
    }
};

QTEST_MAIN(tst_LiveShotGraphService)
#include "tst_liveshotgraphservice.moc"
