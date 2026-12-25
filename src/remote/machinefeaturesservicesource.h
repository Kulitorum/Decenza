#pragma once

#include "rep_machinefeaturesservice_source.h"
#include "serviceoperation.h"

#include <QList>

class MachineFeature;

class NativeMachineFeaturesServiceSource final : public MachineFeaturesStateSimpleSource
{
    Q_OBJECT
public:
    // The features outlive this.
    explicit NativeMachineFeaturesServiceSource(const QList<MachineFeature*>& features,
                                                QObject* parent = nullptr);
    void poll(QString feature) override;
    void execute(QString requestId, QString feature, QString operation, QVariantMap arguments) override;

private:
    MachineFeature* find(const QString& name) const;
    void publish();

    QList<MachineFeature*> m_features;
    ServiceRequestIds m_requests;
};
