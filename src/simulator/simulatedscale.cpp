// Whole file compiles to nothing without DECENZA_SIMULATOR — see the rationale
// in CMakeLists.txt. (moc then reports "No relevant classes found" for the
// headers on those builds; that note is expected, not a fault.)
#ifdef DECENZA_SIMULATOR

#include "simulatedscale.h"
#include "ble/scales/scalelogging.h"
#include <QDebug>
#include <QDateTime>

// Alias the shared scale helpers — never copy a body. The simulated scale IS the
// scale as far as the app is concerned, so it logs under [Scale] beside the real
// drivers, with "Simulator" naming which one it is.
#define SIMSCALE_INFO(msg) SCALE_INFO_TAGGED("Simulator", msg)
#define SIMSCALE_LOG(msg)  SCALE_LOG_TAGGED("Simulator", msg)

SimulatedScale::SimulatedScale(QObject* parent)
    : ScaleDevice(parent)
{
}

void SimulatedScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    Q_UNUSED(device);
    // Simulation handles connection via simulateConnection()
}

void SimulatedScale::simulateConnection() {
    SIMSCALE_INFO(QStringLiteral("Simulated scale connected"));
    setConnected(true);
}

void SimulatedScale::simulateDisconnection() {
    // Called unconditionally when the simulated-scale setting is applied at
    // startup, so report only a disconnect that disconnected something: beneath
    // a real scale's CONNECTED line it would read as a lost scale.
    if (isConnected()) {
        SIMSCALE_INFO(QStringLiteral("Simulated scale disconnected"));
    }
    m_lastTime = 0;
    setConnected(false);
}

void SimulatedScale::tare() {
    m_tareOffset = m_currentWeight;
    m_lastWeight = 0.0;
    m_lastTime = 0;
    setWeight(0.0);
    setFlowRate(0.0);
    SIMSCALE_LOG(QStringLiteral("Tared at %1 g").arg(m_tareOffset, 0, 'f', 2));
}

void SimulatedScale::setSimulatedWeight(double weight) {
    // Unlike a physical scale, which tares inside the device, this one publishes
    // (raw - m_tareOffset), and the raw value belongs to DE1Simulator, which
    // zeroes its yield at the start of every operation. If the app's tare lands
    // before that reset (independent events, either order), every later reading
    // is negative. Flow, a derivative, hides it, but the espresso readout and
    // CupFillView clamp MachineState.scaleWeight at zero and never fill.
    //
    // A raw value below the offset can only mean that reset happened: there is
    // no cup to lift off, and the producer is monotonic within an operation. So
    // treat the drop as the new zero.
    if (weight < m_tareOffset) {
        m_tareOffset = weight;
        m_lastWeight = 0.0;
        m_lastTime = 0;
    }

    m_currentWeight = weight;
    double displayWeight = weight - m_tareOffset;

    qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (m_lastTime > 0 && now > m_lastTime) {
        double dt = (now - m_lastTime) / 1000.0;
        if (dt > 0 && dt < 1.0) {
            double flowRate = (displayWeight - m_lastWeight) / dt;
            setFlowRate(qMax(0.0, flowRate));
        }
    }

    m_lastWeight = displayWeight;
    m_lastTime = now;

    setWeight(displayWeight);
}

#endif  // DECENZA_SIMULATOR
