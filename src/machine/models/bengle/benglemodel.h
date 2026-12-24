#pragma once

#include "machine/models/machinemodel.h"

class BengleModel final : public MachineModel,
                          private IntegratedScaleFeature,
                          private MilkTemperatureStopFeature {
public:
    QString name() const override { return QStringLiteral("Bengle"); }

    QByteArray profileHeader(const Profile& profile) const override;
    QList<QByteArray> profileFrames(const Profile& profile) const override;

    QBluetoothUuid shotSampleCharacteristic() const override;
    std::optional<ShotSample> decodeShotSample(const QByteArray& data) const override;

    QString firmwareFamily() const override { return QStringLiteral("bengle"); }
    bool dropsColdMaintenanceRequests(int build) const override;
    bool reportsStandbySwitch(int build) const override;
    double maxAutoFlowCalibration(int build) const override;

    const QList<DescaleStep>& descaleSteps() const override;

    const IntegratedScaleFeature* integratedScale() const override { return this; }
    const MilkTemperatureStopFeature* milkTemperatureStop() const override { return this; }

private:
    RegisterWrite tare() const override;
    RegisterWrite stopWeight(double grams) const override;
    RegisterWrite milkTarget(double celsius) const override;

protected:
    const DE1::MMR::RegisterInfo* registerInfo(uint32_t address) const override;
};
