#pragma once

#include "machine/models/bengle/benglefeatures.h"
#include "machine/models/machinemodel.h"

class BengleModel final : public MachineModel,
                          private IntegratedScaleFeature,
                          private MilkTemperatureStopFeature {
public:
    QString name() const override { return QStringLiteral("Bengle"); }

    QBluetoothUuid shotSampleCharacteristic() const override;
    std::optional<ShotSample> decodeShotSample(const QByteArray& data) const override;

    QString firmwareFamily() const override { return QStringLiteral("bengle"); }
    bool dropsColdMaintenanceRequests(int build) const override;
    bool reportsStandbySwitch(int build) const override;
    double maxAutoFlowCalibration(int build) const override;

    const QList<DescaleStep>& descaleSteps() const override;

    const IntegratedScaleFeature* integratedScale() const override { return this; }
    const MilkTemperatureStopFeature* milkTemperatureStop() const override { return this; }
    const CupWarmerFeature* cupWarmer() const override { return &Bengle::cupWarmer(); }
    const LightsFeature* lights() const override { return &Bengle::lights(); }
    const WakeScheduleFeature* wakeSchedule() const override { return &Bengle::wakeSchedule(); }
    const ScaleCalibrationFeature* scaleCalibration() const override { return &Bengle::scaleCalibration(); }
    const PistonPurgeFeature* pistonPurge() const override { return &Bengle::pistonPurge(); }

private:
    RegisterWrite tare() const override;
    RegisterWrite stopWeight(double grams) const override;
    RegisterWrite milkTarget(double celsius) const override;

protected:
    ProfileWire::Format profileFormat() const override;
    const DE1::MMR::RegisterInfo* registerInfo(uint32_t address) const override;
};
