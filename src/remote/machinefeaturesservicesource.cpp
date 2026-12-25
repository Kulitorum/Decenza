#include "machinefeaturesservicesource.h"

#include "machine/features/machinefeature.h"

NativeMachineFeaturesServiceSource::NativeMachineFeaturesServiceSource(
    const QList<MachineFeature*>& features, QObject* parent)
    : MachineFeaturesStateSimpleSource(parent), m_features(features)
{
    for (MachineFeature* feature : features)
        connect(feature, &MachineFeature::changed, this, &NativeMachineFeaturesServiceSource::publish);
    publish();
    setReady(true);
}

void NativeMachineFeaturesServiceSource::publish()
{
    QVariantMap snapshot;
    for (const MachineFeature* feature : std::as_const(m_features))
        if (feature->available()) snapshot.insert(feature->name(), feature->snapshot());
    setSnapshot(snapshot);
}

MachineFeature* NativeMachineFeaturesServiceSource::find(const QString& name) const
{
    for (MachineFeature* feature : m_features)
        if (feature->name() == name) return feature;
    return nullptr;
}

void NativeMachineFeaturesServiceSource::poll(QString feature)
{
    if (MachineFeature* found = find(feature)) found->refresh();
}

void NativeMachineFeaturesServiceSource::execute(QString requestId, QString feature,
                                                 QString operation, QVariantMap arguments)
{
    const auto start = m_requests.begin(requestId);
    if (start == ServiceRequestIds::Start::DuplicateId) return;
    if (start != ServiceRequestIds::Start::Accepted) {
        emit operationCompleted(requestId, operation, false, {}, QStringLiteral("tooManyRequests"));
        return;
    }
    const auto finish = [this, requestId, operation](const QString& refused) {
        if (m_requests.finish(requestId))
            emit operationCompleted(requestId, operation, refused.isEmpty(), {}, refused);
    };
    if (MachineFeature* found = find(feature)) found->run(operation, arguments, finish);
    else finish(QStringLiteral("unavailable"));
}
