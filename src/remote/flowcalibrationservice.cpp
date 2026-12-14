#include "flowcalibrationservice.h"

#include "../models/flowcalibrationmath.h"

#include <QJSEngine>
#include <QQmlEngine>
#include <QVariantMap>

#include <cmath>


FlowCalibrationService* FlowCalibrationService::create(QQmlEngine* engine)
{
    auto* service = new FlowCalibrationService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}

FlowCalibrationService::FlowCalibrationService(QRemoteObjectNode* node, QObject* parent)
    : RequestService(parent)
{
    // Connected before any QML handler, so the page reads the new snapshot.
    connect(this, &RequestService::operationCompleted, this,
            [this](const QString&, const QString& operation, bool success, const QVariantMap& result) {
        if (success && (operation == QLatin1String("loadRecentShots")
                        || operation == QLatin1String("loadShot"))) {
            m_flowSnapshot = result;
            emit flowSnapshotChanged();
        }
    });
    setNode(node);
}

FlowCalibrationService::~FlowCalibrationService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}


void FlowCalibrationService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
                                      [this] { failPending(QStringLiteral("disconnected")); })) return;
    connect(m_state, &QRemoteObjectReplica::stateChanged, this, [this] {
        if (!connected()) failPending(QStringLiteral("disconnected"));
        emit stateChanged();
    });
    connect(m_state, &QRemoteObjectReplica::notified, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::readyChanged, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::loadingChanged, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::savedMultiplierChanged, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::calibrationRevisionChanged, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::shotListRevisionChanged, this, &FlowCalibrationService::stateChanged);
    connect(m_state, &FlowCalibrationStateReplica::errorMessageChanged, this, &FlowCalibrationService::stateChanged);
    connectReplies(m_state);
    emit stateChanged();
}

bool FlowCalibrationService::connected() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}
bool FlowCalibrationService::ready() const { return connected() && m_state->ready(); }
bool FlowCalibrationService::loading() const { return connected() && m_state->loading(); }
double FlowCalibrationService::savedMultiplier() const { return connected() ? m_state->savedMultiplier() : 1.0; }
qint64 FlowCalibrationService::calibrationRevision() const { return connected() ? m_state->calibrationRevision() : -1; }
quint64 FlowCalibrationService::shotListRevision() const { return connected() ? m_state->shotListRevision() : 0; }
QString FlowCalibrationService::errorMessage() const
{
    return connected() ? m_state->errorMessage() : QStringLiteral("Flow calibration is unavailable");
}

void FlowCalibrationService::refresh()
{
    if (connected()) m_state->refresh();
}

QString FlowCalibrationService::loadRecentShots(const QString& requestId)
{
    return send(QStringLiteral("loadRecentShots"), requestId, [](auto* state, const QString& id) {
        state->loadRecentShots(id);
    });
}

QString FlowCalibrationService::loadShot(int index, quint64 expectedShotListRevision,
                                         const QString& requestId)
{
    return send(QStringLiteral("loadShot"), requestId, [index, expectedShotListRevision](auto* state, const QString& id) {
        state->loadShot(id, index, expectedShotListRevision);
    });
}

QString FlowCalibrationService::save(double multiplier, qint64 expectedCalibrationRevision,
                                     const QString& requestId)
{
    return send(QStringLiteral("save"), requestId, [multiplier, expectedCalibrationRevision](auto* state, const QString& id) {
        state->save(id, multiplier, expectedCalibrationRevision);
    });
}

QVariantList FlowCalibrationService::replayFlowData(const QVariantList& original,
                                                     double recordedMultiplier,
                                                     double proposedMultiplier) const
{
    if (!std::isfinite(recordedMultiplier) || !std::isfinite(proposedMultiplier)) return {};
    QVector<QPointF> points;
    points.reserve(original.size());
    for (const QVariant& value : original) {
        const QVariantMap point = value.toMap();
        bool xOk = false, yOk = false;
        const double x = point.value(QStringLiteral("x")).toDouble(&xOk);
        const double y = point.value(QStringLiteral("y")).toDouble(&yOk);
        if (!xOk || !yOk || !std::isfinite(x) || !std::isfinite(y)) return {};
        points.append(QPointF(x, y));
    }
    const QVector<QPointF> replayed = FlowCalibrationMath::replay(points, recordedMultiplier,
                                                                  proposedMultiplier);
    QVariantList result;
    result.reserve(replayed.size());
    for (const QPointF& point : replayed)
        result.append(QVariantMap{{QStringLiteral("x"), point.x()},
                                  {QStringLiteral("y"), point.y()}});
    return result;
}
