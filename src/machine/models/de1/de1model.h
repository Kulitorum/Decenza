#pragma once

#include "machine/models/machinemodel.h"

class De1Model final : public MachineModel {
public:
    QString name() const override { return QStringLiteral("DE1"); }

    QByteArray profileHeader(const Profile& profile) const override;
    QList<QByteArray> profileFrames(const Profile& profile) const override;

    QBluetoothUuid shotSampleCharacteristic() const override;
    std::optional<ShotSample> decodeShotSample(const QByteArray& data) const override;

    QString firmwareFamily() const override { return QStringLiteral("de1"); }
    bool dropsColdMaintenanceRequests(int build) const override;
    bool reportsStandbySwitch(int build) const override;
    double maxAutoFlowCalibration(int build) const override;

    const QList<DescaleStep>& descaleSteps() const override;
};
