#pragma once

#include "scales/scaletypeids.h"  // ScaleType + ScaleTypeIds::scaleTypeId (dependency-free)

#include <QObject>
#include <QBluetoothDeviceInfo>
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QTimer>

#include <optional>

class ScaleBleTransport;

class ScaleDevice : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ isConnected NOTIFY connectedChanged)
    Q_PROPERTY(bool simulationMode READ simulationMode WRITE setSimulationMode NOTIFY simulationModeChanged)
    Q_PROPERTY(double weight READ weight NOTIFY weightChanged)
    Q_PROPERTY(double flowRate READ flowRate NOTIFY flowRateChanged)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryLevelChanged)
    Q_PROPERTY(bool charging READ charging NOTIFY chargingChanged)
    Q_PROPERTY(QString firmwareVersion READ firmwareVersion NOTIFY firmwareVersionChanged)
    Q_PROPERTY(bool supportsFirmwareUpdate READ supportsFirmwareUpdate NOTIFY firmwareVersionChanged)
    Q_PROPERTY(QString name READ name CONSTANT)
    Q_PROPERTY(bool isFlowScale READ isFlowScale CONSTANT)
    Q_PROPERTY(bool isSimulated READ isSimulated CONSTANT)

public:
    explicit ScaleDevice(QObject* parent = nullptr);
    virtual ~ScaleDevice();

    virtual void connectToDevice(const QBluetoothDeviceInfo& device) = 0;

    bool isConnected() const;
    double weight() const { return m_weight; }
    double flowRate() const { return m_flowRate; }
    int batteryLevel() const { return m_batteryLevel; }
    bool charging() const { return m_charging; }
    virtual QString firmwareVersion() const { return {}; }
    virtual bool supportsFirmwareUpdate() const { return !firmwareVersion().isEmpty(); }
    // True where firmwareVersion() was decoded from the HDS's packed LED-response
    // bytes, which cannot carry a patch above 15 — see
    // HdsFirmwareCatalog::resolveLedPackedVersion.
    virtual bool firmwareVersionIsLedPacked() const { return false; }
    virtual QString name() const { return QString(); }
    virtual QString type() const { return QString(); }
    virtual bool isFlowScale() const { return false; }
    virtual bool isSimulated() const { return false; }
    // The estimate from flow (FlowScale) is always connected and weighs nothing.
    bool realScaleConnected() const { return isConnected() && !isFlowScale(); }

    bool simulationMode() const { return m_simulationMode; }
    void setSimulationMode(bool enabled);

    // Null for FlowScale / USB / WiFi / simulated. Set once by ScaleFactory at
    // creation, so the connection-priority detection (main.cpp) can reach the
    // transport without exposing each driver's private member.
    ScaleBleTransport* bleTransport() const { return m_bleTransport; }
    void setBleTransport(ScaleBleTransport* transport) { m_bleTransport = transport; }

    // main.cpp keeps it equal to "the screensaver is up" (set on connect and on
    // each screensaver edge, cleared on DE1 wake); a driver's connect handshake checks it instead of turning the display on.
    bool displayHeldOff() const { return m_displayHeldOff; }
    void setDisplayHeldOff(bool off) { m_displayHeldOff = off; }

public slots:
    virtual void tare() = 0;
    virtual void startTimer() {}
    virtual void stopTimer() {}
    virtual void resetTimer() {}
    // False where resetTimer() has side effects (e.g., DiFluid sends the same bytes
    // as startTimer). Then MachineState sends reset+start together at extraction
    // start instead of splitting them across the preheating phase.
    virtual bool hasIndependentTimerReset() const { return true; }
    // Whether this scale implements the three timer slots above at all: their
    // EMPTY default bodies accept every command and do nothing, which MCP would
    // report as `{"success": true}`. Defaults to false ON PURPOSE, so a
    // forgotten override reports "not supported" rather than a fictional success.
    virtual bool supportsTimer() const { return false; }
    virtual void sleep() { emit sleepCompleted(); }  // Full power off
    virtual void wake() {}
    virtual void disableLcd() {}  // Scale stays powered (screensaver)
    virtual void sendKeepAlive() {}  // Periodic 30 s hook; do not rewrite CCCDs here (PR Kulitorum/Decenza#1092, #1965)
    virtual void startFirmwareUpdate(const QString& targetVersion) { Q_UNUSED(targetVersion); }
    virtual void disconnectFromScale();
    void resetFlowCalculation();  // Call after tare to avoid flow rate spikes

    // FlowScale integrates this into weight; physical scales ignore it.
    virtual void addFlowSample(double flowRate, double deltaTime) { Q_UNUSED(flowRate); Q_UNUSED(deltaTime); }

signals:
    void connectedChanged();
    void weightChanged(double weight);
    // Liveness signal: emitted for every weight value this layer publishes,
    // including unchanged repeats; weightChanged is deduped. The stall detector
    // and SAW de-jitter need sample *arrival*: a healthy scale reporting a
    // constant weight (a static cup through DE1 preheat) would otherwise look
    // like a dead feed and trip a false stall → mid-shot connection-priority
    // backoff. See #1176, PR Kulitorum/Decenza#1185.
    // WeightProcessor::processWeight is wired to THIS, never weightChanged.
    // measuredFlow: g/s from a scale that measures it; WeightProcessor derives it otherwise.
    void weightSampleReceived(double weight, std::optional<double> measuredFlow = std::nullopt);
    void flowRateChanged(double rate);
    void batteryLevelChanged(int level);
    void chargingChanged(bool charging);
    void firmwareVersionChanged();
    // Emitted when the scale synchronously refuses a just-sent
    // startFirmwareUpdate() — currently WiFi only, the only transport that
    // replies in-band. Never fires for a LATER refusal after acceptance; those
    // reach only the scale's own display (see HdsFirmwareUpdateController).
    void firmwareUpdateRejected(const QString& reason);
    void buttonPressed(int button);
    void errorOccurred(const QString& error);
    void simulationModeChanged();
    void sleepCompleted();  // Immediately where the sleep write cannot be confirmed

protected:
    void setConnected(bool connected);
    // Declare the NEXT disconnect deliberate, so it is reported at INFO rather
    // than WARN. One-shot: consumed by the disconnect transition. Only the
    // driver knows a close was app-initiated.
    void markExpectedDisconnect() { m_expectedDisconnect = true; }
    void setWeight(double weight, std::optional<double> measuredFlow = std::nullopt);
    void setFlowRate(double rate);
    void setBatteryLevel(int level);
    void setCharging(bool charging);

    QLowEnergyController* m_controller = nullptr;
    QLowEnergyService* m_service = nullptr;

private:
    ScaleBleTransport* m_bleTransport = nullptr;  // Not owned (lives inside the concrete driver)
    bool m_connected = false;
    // Set by ~ScaleDevice(): the subclass is gone, so setConnected() must not
    // log through name() or emit into slots that assume a live scale.
    bool m_destroying = false;
    bool m_expectedDisconnect = false;
    bool m_simulationMode = false;
    bool m_displayHeldOff = false;
    double m_weight = 0.0;
    double m_flowRate = 0.0;
    int m_batteryLevel = -1;  // -1 = not reported by this scale
    bool m_charging = false;
    QTimer m_keepAliveTimer;
};
