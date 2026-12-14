#pragma once

#include "refractometerdevice.h"

#include <QObject>
#include <QPointer>
#include <QString>

// Same reason as ScaleDeviceProxy (scaledeviceproxy.h): main() re-points it as a DiFluid driver
// comes and goes, and a QML_SINGLETON is created once per type and cannot be re-pointed.
//
// A refractometer is only connected while the post-shot review page has it open, so "no device"
// is the normal state.
//
// FOR QML: the proxy is never null, so `typeof Refractometer !== "undefined"` and
// `Refractometer !== null` guard nothing. Test the state: `Refractometer.connected`.
class RefractometerProxy : public QObject {
    Q_OBJECT

    // `supportsAutoTest` is CONSTANT on the device but follows the target here.
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(double tds READ tds NOTIFY tdsChanged)
    Q_PROPERTY(double temperature READ temperature NOTIFY temperatureChanged)
    Q_PROPERTY(bool measuring READ measuring NOTIFY measuringChanged)
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(bool autoTest READ autoTest NOTIFY autoTestChanged)
    Q_PROPERTY(bool supportsAutoTest READ supportsAutoTest NOTIFY targetChanged)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryChanged)
    Q_PROPERTY(bool batteryCharging READ batteryCharging NOTIFY batteryChanged)

public:
    explicit RefractometerProxy(QObject* parent = nullptr);

    void setTarget(RefractometerDevice* target);
    RefractometerDevice* target() const { return m_target; }

    bool connected() const { return m_target && m_target->isConnected(); }
    double tds() const { return m_target ? m_target->tds() : 0.0; }
    double temperature() const { return m_target ? m_target->temperature() : 0.0; }
    bool measuring() const { return m_target && m_target->isMeasuring(); }
    QString name() const { return m_target ? m_target->name() : QString(); }
    bool autoTest() const { return m_target && m_target->autoTest(); }
    bool supportsAutoTest() const { return m_target && m_target->supportsAutoTest(); }
    int batteryLevel() const { return m_target ? m_target->batteryLevel() : -1; }
    bool batteryCharging() const { return m_target && m_target->batteryCharging(); }

public slots:
    // The whole Q_INVOKABLE surface of RefractometerDevice.
    void setAutoTest(bool enabled);
    void setDeviceTestCount(int count);
    void disconnectFromDevice();
    void requestMeasurement();
    void requestAveragedMeasurement(int testCount);

signals:
    void measurementStarted();
    void measurementFinished();
    // Only device samples, excluding the property refresh when the target changes.
    void measurementReading(double tds);
    void connectedChanged();
    void tdsChanged(double tds);
    void temperatureChanged(double temperature);
    void measuringChanged();
    void nameChanged();
    void autoTestChanged();
    void batteryChanged();
    void measurementComplete();
    void averageProgress(int completed, int total);
    void errorOccurred(const QString& error);

    void targetChanged();

private:
    QPointer<RefractometerDevice> m_target;
};
