#include "sensorcalibrationservice.h"

#include <QJSEngine>
#include <QQmlEngine>


SensorCalibrationService* SensorCalibrationService::create(QQmlEngine* engine)
{
    auto* service = new SensorCalibrationService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}

SensorCalibrationService::SensorCalibrationService(QRemoteObjectNode* node, QObject* parent)
    : RequestService(parent)
{
    setNode(node);
}

SensorCalibrationService::~SensorCalibrationService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}


void SensorCalibrationService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
                                      [this] { failPending(QStringLiteral("disconnected")); })) return;
    connect(m_state, &QRemoteObjectReplica::stateChanged, this, [this] {
        if (!replicaConnected()) failPending(QStringLiteral("disconnected"));
        emit stateChanged();
    });
    connect(m_state, &QRemoteObjectReplica::notified, this, &SensorCalibrationService::stateChanged);
    connect(m_state, &SensorCalibrationStateReplica::readyChanged, this, &SensorCalibrationService::stateChanged);
    connect(m_state, &SensorCalibrationStateReplica::snapshotChanged, this, &SensorCalibrationService::stateChanged);
    connect(m_state, &SensorCalibrationStateReplica::errorMessageChanged, this, &SensorCalibrationService::stateChanged);
    connectReplies(m_state);
    emit stateChanged();
}

bool SensorCalibrationService::replicaConnected() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}
bool SensorCalibrationService::ready() const { return replicaConnected() && m_state->ready(); }
QVariantMap SensorCalibrationService::snapshot() const { return replicaConnected() ? m_state->snapshot() : QVariantMap(); }
QVariantList SensorCalibrationService::sensors() const { return snapshot().value(QStringLiteral("sensors")).toList(); }
QString SensorCalibrationService::errorMessage() const { return replicaConnected() ? m_state->errorMessage() : QStringLiteral("Sensor calibration is disconnected"); }
bool SensorCalibrationService::connected() const { return ready() && snapshot().value(QStringLiteral("connected")).toBool(); }
int SensorCalibrationService::sensorCount() const { return static_cast<int>(snapshot().value(QStringLiteral("sensors")).toList().size()); }

void SensorCalibrationService::refresh()
{
    if (replicaConnected()) m_state->refresh();
}

QString SensorCalibrationService::readCalibration(int sensor, const QString& requestId)
{
    return send(QStringLiteral("readCalibration"), requestId, [sensor](auto* state, const QString& id) {
        state->readCalibration(id, sensor);
    });
}

QString SensorCalibrationService::validateCorrection(int sensor, double instrumentReading,
                                                      qint64 expectedContextRevision,
                                                      const QString& requestId)
{
    return send(QStringLiteral("validateCorrection"), requestId,
                [sensor, instrumentReading, expectedContextRevision](auto* state, const QString& id) {
        state->validateCorrection(id, sensor, instrumentReading, expectedContextRevision);
    });
}

QString SensorCalibrationService::applyCorrection(int sensor, double instrumentReading,
                                                   qint64 expectedContextRevision,
                                                   qint64 expectedCalibrationRevision,
                                                   const QString& requestId)
{
    return send(QStringLiteral("applyCorrection"), requestId,
                [sensor, instrumentReading, expectedContextRevision,
                 expectedCalibrationRevision](auto* state, const QString& id) {
        state->applyCorrection(id, sensor, instrumentReading, expectedContextRevision,
                               expectedCalibrationRevision);
    });
}
