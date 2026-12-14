#include "flowscale.h"
#include "../../core/settings.h"
#include <QDateTime>
#include <QDebug>

FlowScale::FlowScale(QObject* parent)
    : ScaleDevice(parent)
{
    setConnected(true);
}

void FlowScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    Q_UNUSED(device);
}

void FlowScale::setSettings(Settings* settings) {
    m_settings = settings;
}

void FlowScale::setDose(double doseGrams) {
    m_dose = doseGrams;
}

void FlowScale::tare() {
    m_rawFlowIntegral = 0.0;
    setWeight(0.0);
    setFlowRate(0.0);
}

void FlowScale::addFlowSample(double flowRate, double deltaTime) {
    // Redundant on the shadow path, where MainController already checks useFlowScale.
    if (m_settings && !m_settings->useFlowScale())
        return;

    // mL/s × s
    if (deltaTime > 0 && deltaTime < 1.0) {
        double rawIncrement = flowRate * deltaTime;
        m_rawFlowIntegral += rawIncrement;
        emit rawFlowIntegralChanged();

        updateEstimatedWeight();
        setFlowRate(flowRate);
    }
}

void FlowScale::updateEstimatedWeight() {
    // Empirical testing with two dose sizes shows puck absorption has two components:
    //   - Fixed base (~6g): water retained by group head, shower screen, basket
    //   - Dose-proportional (~0.95× dose): water absorbed by the coffee puck
    //
    // Validated against:
    //   - 22g dose: predicted 26.9g retention vs 26.6g actual (during active pour)
    //   - 14.5g dose: predicted 19.8g retention vs 19.5g actual (during active pour)
    //   - Gives ±0.5g accuracy during pouring
    double puckAbsorption = m_dose * 0.95 + 6.0;

    double estimatedCupWeight = m_rawFlowIntegral - puckAbsorption;
    if (estimatedCupWeight < 0.0)
        estimatedCupWeight = 0.0;

    setWeight(estimatedCupWeight);
}

void FlowScale::setSimulatedWeight(double weight) {
    setWeight(weight);

    // Approximate, for display in simulation only.
    static double lastWeight = 0.0;
    static qint64 lastTime = 0;
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (lastTime > 0 && now > lastTime) {
        double dt = (now - lastTime) / 1000.0;
        if (dt > 0 && dt < 1.0) {
            double flowRate = (weight - lastWeight) / dt;
            setFlowRate(qMax(0.0, flowRate));
        }
    }
    lastWeight = weight;
    lastTime = now;
}
