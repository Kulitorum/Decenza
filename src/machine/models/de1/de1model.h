#pragma once

#include "machine/models/machinemodel.h"

class De1Model final : public MachineModel {
public:
    QByteArray profileHeader(const Profile& profile) const override;
    QList<QByteArray> profileFrames(const Profile& profile) const override;

    QBluetoothUuid shotSampleCharacteristic() const override;
    std::optional<ShotSample> decodeShotSample(const QByteArray& data) const override;

    bool dropsColdMaintenanceRequests(int build) const override;
    bool reportsStandbySwitch(int build) const override;
    double maxAutoFlowCalibration(int build) const override;

    const QList<DescaleStep>& descaleSteps() const override;
};
