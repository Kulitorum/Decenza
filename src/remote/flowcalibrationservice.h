#pragma once

#include "requestservice.h"
#include "rep_flowcalibrationservice_replica.h"

#include <QPointer>
#include <QVariantList>
#include <QVariantMap>

class QRemoteObjectNode;
class QQmlEngine;

class FlowCalibrationService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged FINAL)
    Q_PROPERTY(double savedMultiplier READ savedMultiplier NOTIFY stateChanged FINAL)
    Q_PROPERTY(qint64 calibrationRevision READ calibrationRevision NOTIFY stateChanged FINAL)
    Q_PROPERTY(quint64 shotListRevision READ shotListRevision NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged FINAL)
    Q_PROPERTY(QVariantMap flowSnapshot READ flowSnapshot NOTIFY flowSnapshotChanged FINAL)
public:
    ~FlowCalibrationService() override;
    bool ready() const override;
    bool loading() const;
    double savedMultiplier() const;
    qint64 calibrationRevision() const;
    quint64 shotListRevision() const;
    QString errorMessage() const;
    QVariantMap flowSnapshot() const { return m_flowSnapshot; }

    void setNode(QRemoteObjectNode* node) override;
    static FlowCalibrationService* create(QQmlEngine* engine);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString loadRecentShots(const QString& requestId = QString());
    Q_INVOKABLE QString loadShot(int index, quint64 expectedShotListRevision,
                                 const QString& requestId = QString());
    Q_INVOKABLE QString save(double multiplier, qint64 expectedCalibrationRevision,
                             const QString& requestId = QString());
    // Local, pure preview using the same transform as FlowCalibrationModel.
    Q_INVOKABLE QVariantList replayFlowData(const QVariantList& original,
                                            double recordedMultiplier,
                                            double proposedMultiplier) const;

signals:
    void stateChanged();
    void flowSnapshotChanged();

private:
    friend struct FlowCalibrationServiceForeign;
    explicit FlowCalibrationService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    template<class Call> QString send(const QString& operation, const QString& requestId, Call call)
    {
        return request(operation, requestId, 32, m_state, call);
    }

    QPointer<QRemoteObjectNode> m_node;
    QPointer<FlowCalibrationStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
    QVariantMap m_flowSnapshot;
};
