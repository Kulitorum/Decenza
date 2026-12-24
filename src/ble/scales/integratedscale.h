#pragma once

#include "../scaledevice.h"

class DE1Device;
struct ShotSample;

// The scale built into a machine. It has no link of its own: it is connected while a machine
// that has one is, and its weight arrives in that machine's shot samples.
class IntegratedScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit IntegratedScale(DE1Device* machine, QObject* parent = nullptr);

    void connectToDevice(const QBluetoothDeviceInfo&) override {}
    QString name() const override { return ScaleTypeIds::scaleTypeName(ScaleType::Integrated); }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::Integrated); }
    // Keeps a simulated shot out of the saved flow calibration.
    bool isSimulated() const override;

public slots:
    void tare() override;

private:
    void followMachine();
    void onShotSample(const ShotSample& sample);

    DE1Device* m_machine;
};
