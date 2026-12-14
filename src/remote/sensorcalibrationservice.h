#pragma once

#include "requestservice.h"
#include "rep_sensorcalibrationservice_replica.h"

#include <QPointer>
#include <QVariantMap>
#include <QVariantList>

class QRemoteObjectNode;
class QQmlEngine;

class SensorCalibrationService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(QVariantList sensors READ sensors NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool connected READ connected NOTIFY stateChanged FINAL)
public:
    ~SensorCalibrationService() override;
    bool ready() const override;
    QVariantMap snapshot() const;
    QVariantList sensors() const;
    QString errorMessage() const;
    bool connected() const;
    int sensorCount() const;

    void setNode(QRemoteObjectNode* node) override;
    static SensorCalibrationService* create(QQmlEngine* engine);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString readCalibration(int sensor, const QString& requestId = QString());
    Q_INVOKABLE QString validateCorrection(int sensor, double instrumentReading,
                                           qint64 expectedContextRevision,
                                           const QString& requestId = QString());
    Q_INVOKABLE QString applyCorrection(int sensor, double instrumentReading,
                                        qint64 expectedContextRevision,
                                        qint64 expectedCalibrationRevision,
                                        const QString& requestId = QString());

signals:
    void stateChanged();

private:
    friend struct SensorCalibrationServiceForeign;
    explicit SensorCalibrationService(QRemoteObjectNode* node, QObject* parent);
    bool replicaConnected() const;
    template<class Call> QString send(const QString& operation, const QString& requestId, Call call)
    {
        return request(operation, requestId, 64, m_state, call);
    }

    QPointer<QRemoteObjectNode> m_node;
    QPointer<SensorCalibrationStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
};
