#pragma once

#include "scaledevice.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <optional>

// A stable identity for whichever scale is currently live, for QML and for C++ listeners.
// ActiveScale re-points it as hardware comes and goes; a QML_SINGLETON cannot be re-pointed, so
// the singleton is this proxy.
//
// READ THIS BEFORE ADDING A NULL GUARD: the proxy is NEVER null. With no target every property
// returns its disconnected default (`connected` false, `batteryLevel` -1, `name` empty), so a
// guard on the OBJECT (`ScaleDevice !== null`, `typeof ScaleDevice !== "undefined"`) guards
// nothing. Write `ScaleDevice.connected`. See "registered singleton" in QML_GOTCHAS.md.
//
// Every public slot of ScaleDevice is forwarded, not just the ones QML calls today: a missing
// one would parse in QML and silently do nothing (PR Kulitorum/Decenza#1687). If you add a
// public slot to ScaleDevice, add it here in the same edit.
//
// m_target is a QPointer: a BLE scale is destroyed on disconnect, and a stale target degrades
// to "no scale". setTarget() disconnects the previous target, so a destroyed scale cannot
// deliver a queued signal through the proxy.
class ScaleDeviceProxy : public QObject {
    Q_OBJECT

    // name, isFlowScale and isSimulated are CONSTANT on ScaleDevice but not here: they describe
    // *which scale is attached*, which is what this class changes.
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(bool realScaleConnected READ realScaleConnected NOTIFY connectedChanged)
    Q_PROPERTY(bool simulationMode READ simulationMode WRITE setSimulationMode NOTIFY simulationModeChanged)
    Q_PROPERTY(double weight READ weight NOTIFY weightChanged)
    Q_PROPERTY(double flowRate READ flowRate NOTIFY flowRateChanged)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryLevelChanged)
    Q_PROPERTY(bool charging READ charging NOTIFY chargingChanged)
    Q_PROPERTY(QString firmwareVersion READ firmwareVersion NOTIFY firmwareVersionChanged)
    Q_PROPERTY(bool supportsFirmwareUpdate READ supportsFirmwareUpdate NOTIFY firmwareVersionChanged)
    Q_PROPERTY(QString name READ name NOTIFY targetChanged)
    Q_PROPERTY(bool isFlowScale READ isFlowScale NOTIFY targetChanged)
    Q_PROPERTY(bool isSimulated READ isSimulated NOTIFY targetChanged)

public:
    explicit ScaleDeviceProxy(QObject* parent = nullptr);

    // Emits every change signal, so bindings re-evaluate even where a value is unchanged.
    void setTarget(ScaleDevice* target);
    ScaleDevice* target() const { return m_target; }

    bool connected() const { return m_target && m_target->isConnected(); }
    bool realScaleConnected() const { return m_target && m_target->realScaleConnected(); }
    bool simulationMode() const { return m_target && m_target->simulationMode(); }
    double weight() const { return m_target ? m_target->weight() : 0.0; }
    double flowRate() const { return m_target ? m_target->flowRate() : 0.0; }
    // -1: ScaleDevice's "does not report battery".
    int batteryLevel() const { return m_target ? m_target->batteryLevel() : -1; }
    bool charging() const { return m_target && m_target->charging(); }
    QString firmwareVersion() const { return m_target ? m_target->firmwareVersion() : QString(); }
    bool supportsFirmwareUpdate() const { return m_target && m_target->supportsFirmwareUpdate(); }
    QString name() const { return m_target ? m_target->name() : QString(); }
    QString type() const { return m_target ? m_target->type() : QString(); }
    bool isFlowScale() const { return m_target && m_target->isFlowScale(); }
    bool isSimulated() const { return m_target && m_target->isSimulated(); }

    void setSimulationMode(bool enabled);

public slots:
    // No-ops with no target.
    void tare();
    void startTimer();
    void stopTimer();
    void resetTimer();
    void sleep();
    void wake();
    void disableLcd();
    void sendKeepAlive();
    void startFirmwareUpdate(const QString& targetVersion);
    void disconnectFromScale();
    void resetFlowCalculation();
    void addFlowSample(double flowRate, double deltaTime);

    // Queries. With no target each returns ScaleDevice's base default: true here, false for
    // supportsTimer(), which must not claim a timer that cannot exist.
    bool hasIndependentTimerReset() const;
    bool supportsTimer() const;

signals:
    void connectedChanged();
    void weightChanged(double weight);
    void weightSampleReceived(double weight, std::optional<double> measuredFlow = std::nullopt);
    void flowRateChanged(double rate);
    void batteryLevelChanged(int level);
    void chargingChanged(bool charging);
    void firmwareVersionChanged();
    void buttonPressed(int button);
    void errorOccurred(const QString& error);
    void simulationModeChanged();
    void sleepCompleted();

    void targetChanged();

private:
    QPointer<ScaleDevice> m_target;
};
