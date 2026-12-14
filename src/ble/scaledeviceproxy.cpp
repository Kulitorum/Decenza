#include "scaledeviceproxy.h"

ScaleDeviceProxy::ScaleDeviceProxy(QObject* parent)
    : QObject(parent)
{
}

void ScaleDeviceProxy::setTarget(ScaleDevice* target)
{
    if (m_target == target)
        return;

    if (m_target)
        disconnect(m_target, nullptr, this, nullptr);

    m_target = target;

    if (m_target) {
        // weightSampleReceived must stay distinct from weightChanged (#1176/#1185; see
        // scaledevice.h).
        connect(m_target, &ScaleDevice::connectedChanged, this, &ScaleDeviceProxy::connectedChanged);
        connect(m_target, &ScaleDevice::weightChanged, this, &ScaleDeviceProxy::weightChanged);
        connect(m_target, &ScaleDevice::weightSampleReceived, this, &ScaleDeviceProxy::weightSampleReceived);
        connect(m_target, &ScaleDevice::flowRateChanged, this, &ScaleDeviceProxy::flowRateChanged);
        connect(m_target, &ScaleDevice::batteryLevelChanged, this, &ScaleDeviceProxy::batteryLevelChanged);
        connect(m_target, &ScaleDevice::chargingChanged, this, &ScaleDeviceProxy::chargingChanged);
        connect(m_target, &ScaleDevice::firmwareVersionChanged, this, &ScaleDeviceProxy::firmwareVersionChanged);
        connect(m_target, &ScaleDevice::buttonPressed, this, &ScaleDeviceProxy::buttonPressed);
        connect(m_target, &ScaleDevice::errorOccurred, this, &ScaleDeviceProxy::errorOccurred);
        connect(m_target, &ScaleDevice::simulationModeChanged, this, &ScaleDeviceProxy::simulationModeChanged);
        connect(m_target, &ScaleDevice::sleepCompleted, this, &ScaleDeviceProxy::sleepCompleted);
    }

    // Unconditionally: two scales can report the same weight and still be different devices.
    emit targetChanged();
    emit connectedChanged();
    emit weightChanged(weight());
    emit flowRateChanged(flowRate());
    emit batteryLevelChanged(batteryLevel());
    emit chargingChanged(charging());
    emit firmwareVersionChanged();
    emit simulationModeChanged();
}

void ScaleDeviceProxy::setSimulationMode(bool enabled)
{
    if (m_target)
        m_target->setSimulationMode(enabled);
}

void ScaleDeviceProxy::tare()                { if (m_target) m_target->tare(); }
void ScaleDeviceProxy::startTimer()          { if (m_target) m_target->startTimer(); }
void ScaleDeviceProxy::stopTimer()           { if (m_target) m_target->stopTimer(); }
void ScaleDeviceProxy::resetTimer()          { if (m_target) m_target->resetTimer(); }
void ScaleDeviceProxy::wake()                { if (m_target) m_target->wake(); }
void ScaleDeviceProxy::disableLcd()          { if (m_target) m_target->disableLcd(); }
void ScaleDeviceProxy::sendKeepAlive()       { if (m_target) m_target->sendKeepAlive(); }
void ScaleDeviceProxy::startFirmwareUpdate(const QString& targetVersion) { if (m_target) m_target->startFirmwareUpdate(targetVersion); }
void ScaleDeviceProxy::disconnectFromScale() { if (m_target) m_target->disconnectFromScale(); }
void ScaleDeviceProxy::resetFlowCalculation() { if (m_target) m_target->resetFlowCalculation(); }

void ScaleDeviceProxy::addFlowSample(double flowRate, double deltaTime)
{
    if (m_target)
        m_target->addFlowSample(flowRate, deltaTime);
}

bool ScaleDeviceProxy::hasIndependentTimerReset() const
{
    return m_target ? m_target->hasIndependentTimerReset() : true;
}

bool ScaleDeviceProxy::supportsTimer() const
{
    return m_target && m_target->supportsTimer();
}

void ScaleDeviceProxy::sleep()
{
    if (m_target) {
        m_target->sleep();
        return;
    }
    // As ScaleDevice::sleep()'s base does, so a caller awaiting completion is not left hanging.
    emit sleepCompleted();
}
