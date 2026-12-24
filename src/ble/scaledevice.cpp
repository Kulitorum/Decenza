#include "scaledevice.h"

#include "core/logtags.h"
#include "scales/scalelogging.h"
#include <QDebug>

ScaleDevice::ScaleDevice(QObject* parent)
    : QObject(parent)
{
    m_keepAliveTimer.setInterval(30000);
    connect(&m_keepAliveTimer, &QTimer::timeout, this, &ScaleDevice::sendKeepAlive);
}

ScaleDevice::~ScaleDevice() {
    // The subclass is already gone: name() resolves to the base override, and
    // signals would reach slots that expect a live scale.
    m_destroying = true;
    disconnectFromScale();
}

bool ScaleDevice::isConnected() const {
    if (m_simulationMode) {
        return true;
    }
    return m_connected;
}

void ScaleDevice::setSimulationMode(bool enabled) {
    if (m_simulationMode == enabled) {
        return;
    }
    m_simulationMode = enabled;

    if (enabled) {
        m_weight = 0.0;
        m_flowRate = 0.0;
        m_batteryLevel = 85;
        // The stall detector and SAW path listen only to weightSampleReceived (#1176).
        emit weightSampleReceived(m_weight);
        emit weightChanged(m_weight);
        emit flowRateChanged(m_flowRate);
        emit batteryLevelChanged(m_batteryLevel);
    }

    emit simulationModeChanged();
    emit connectedChanged();
}

void ScaleDevice::disconnectFromScale() {
    m_keepAliveTimer.stop();
    if (m_service) {
        m_service->disconnect();
        // deleteLater(): this can run from a signal handler.
        m_service->deleteLater();
        m_service = nullptr;
    }

    if (m_controller) {
        m_controller->disconnect();
        // Avoid calling methods on an errored controller (e.g., GATT error 133)
        if (m_controller->state() == QLowEnergyController::ConnectedState ||
            m_controller->state() == QLowEnergyController::DiscoveringState) {
            m_controller->disconnectFromDevice();
        }
        m_controller->deleteLater();
        m_controller = nullptr;
    }

    // This method IS the deliberate close (DE1 sleep, app exit, the user
    // disconnecting), so marking here covers every driver.
    markExpectedDisconnect();
    setConnected(false);
}

void ScaleDevice::setConnected(bool connected) {
    if (m_connected != connected) {
        m_connected = connected;
        if (m_destroying) {
            m_keepAliveTimer.stop();
            return;
        }
        if (connected) {
            // A mark orphaned by an early return would otherwise downgrade the
            // next real drop.
            m_expectedDisconnect = false;
            // INFO: the canonical "the scale is usable now" line for every
            // driver. Tagged with this base class rather than the driver, so the
            // wording has one copy; the scale's name is in the message.
            // The virtual FlowScale reaches here too, at startup, where
            // "Flow Scale CONNECTED" would read as hardware arriving.
            if (isFlowScale()) {
                SCALE_INFO_TAGGED("ScaleDevice",
                    QStringLiteral("Flow Scale active (no physical scale: weight estimated from DE1 flow)"));
            } else {
                SCALE_INFO_TAGGED("ScaleDevice",
                    QStringLiteral("%1 CONNECTED").arg(name()));
            }
            m_keepAliveTimer.start();
        } else {
            // WARN only when the link dropped on its own; a deliberate close is
            // narrative. A user's 25,720-line capture has eight disconnects, all
            // after "CONTROLLER ERROR: ConnectionError" (correctly WARN); a
            // maintainer's has a deliberate WiFi power-off close, which is not.
            const bool expected = m_expectedDisconnect;
            m_expectedDisconnect = false;
            if (expected) {
                SCALE_INFO_TAGGED("ScaleDevice",
                    QStringLiteral("%1 DISCONNECTED (expected)").arg(name()));
            } else {
                SCALE_WARN_TAGGED("ScaleDevice",
                    QStringLiteral("%1 DISCONNECTED").arg(name()));
            }
            m_keepAliveTimer.stop();
            setBatteryLevel(-1);   // Clear stale reading for reconnect
            setCharging(false);    // Mirror — the next status frame will re-assert if still charging
        }
        emit connectedChanged();
    }
}

void ScaleDevice::setWeight(double weight, std::optional<double> measuredFlow) {
    // m_weight is assigned BEFORE either signal, so weight() is current inside
    // every handler (MachineState's auto-tare reads it as its baseline).
    const bool changed = (m_weight != weight);
    m_weight = weight;
    // Unconditional: sample arrival, not value change (#1176).
    emit weightSampleReceived(weight, measuredFlow);
    // Deduped: drives the `weight` Q_PROPERTY, QML bindings and MQTT.
    if (changed)
        emit weightChanged(weight);
}

void ScaleDevice::setFlowRate(double rate) {
    if (m_flowRate != rate) {
        m_flowRate = rate;
        emit flowRateChanged(rate);
    }
}

void ScaleDevice::setBatteryLevel(int level) {
    if (m_batteryLevel != level) {
        m_batteryLevel = level;
        emit batteryLevelChanged(level);
    }
}

void ScaleDevice::setCharging(bool charging) {
    if (m_charging != charging) {
        m_charging = charging;
        emit chargingChanged(charging);
    }
}

void ScaleDevice::resetFlowCalculation() {
    // Flow rate is computed centrally via LSLR in MachineState::smoothedScaleFlowRate().
    setFlowRate(0.0);
}
