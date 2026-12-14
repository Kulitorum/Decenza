#pragma once

#include "../scaledevice.h"

class Settings;

// Virtual scale: estimates cup weight from DE1 flow, less puck absorption, when no
// physical scale is connected.
class FlowScale : public ScaleDevice {
    Q_OBJECT

    Q_PROPERTY(double rawFlowIntegral READ rawFlowIntegral NOTIFY rawFlowIntegralChanged)

public:
    explicit FlowScale(QObject* parent = nullptr);

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return "Flow Scale"; }
    QString type() const override { return "flow"; }
    bool isFlowScale() const override { return true; }

    void setSettings(Settings* settings);

    // Call before each shot.
    void setDose(double doseGrams);

    double rawFlowIntegral() const { return m_rawFlowIntegral; }

public slots:
    void tare() override;

    void addFlowSample(double flowRate, double deltaTime) override;

    // Simulator only.
    void setSimulatedWeight(double weight);

signals:
    void rawFlowIntegralChanged();

private:
    void updateEstimatedWeight();

    double m_rawFlowIntegral = 0.0;
    double m_dose = 0.0;             // g
    Settings* m_settings = nullptr;
};
