#pragma once

#include <QBluetoothDeviceInfo>
#include <QObject>
#include <QString>

class DiFluidUpdateLink;

/**
 * The Q_PROPERTYs and signals live on the base — concrete drivers MUST NOT
 * redeclare them. Redeclaring with `NOTIFY` would shadow the base signal in
 * Qt's meta-system; bindings that resolve through the base would silently
 * miss the subclass emission.
 */
class RefractometerDevice : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ isConnected NOTIFY connectedChanged)
    Q_PROPERTY(double tds READ tds NOTIFY tdsChanged)
    Q_PROPERTY(double temperature READ temperature NOTIFY temperatureChanged)
    Q_PROPERTY(bool measuring READ isMeasuring NOTIFY measuringChanged)
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    // The device's echo of its own stored setting, never assumed from our write.
    Q_PROPERTY(bool autoTest READ autoTest NOTIFY autoTestChanged)
    Q_PROPERTY(bool supportsAutoTest READ supportsAutoTest CONSTANT)
    // The last level the device reported, kept after it disconnects; -1 if it never has.
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryChanged)
    Q_PROPERTY(bool batteryCharging READ batteryCharging NOTIFY batteryChanged)

public:
    using QObject::QObject;
    ~RefractometerDevice() override = default;

    // Above this a reading is a hardware fault: the R2's out-of-range sentinel lands
    // in the TDS field, and for the R1 it catches bad decrypts.
    static constexpr double MAX_PLAUSIBLE_TDS = 35.0;

    // errorOccurred() text for failures every model reports alike.
    static constexpr const char* NO_LIQUID_ERROR = "No liquid detected";
    static constexpr const char* BEYOND_RANGE_ERROR = "Beyond range";
    static constexpr const char* NO_RESPONSE_ERROR =
        "The refractometer stopped responding. Check it is switched on and in range, then try again.";

    virtual bool isConnected() const = 0;
    virtual double tds() const = 0;
    virtual double temperature() const = 0;
    virtual bool isMeasuring() const = 0;
    virtual QString name() const = 0;

    // Auto Test: the device starts a measurement when it detects the sample being
    // loaded. The device persists the setting, but Decenza owns the intent — Settings.app.refractometerAutoTest
    // is pushed on every connect, because the R2 is only connected while the review page is open.
    virtual bool autoTest() const { return false; }
    Q_INVOKABLE virtual void setAutoTest(bool enabled) { Q_UNUSED(enabled); }
    Q_INVOKABLE virtual bool supportsAutoTest() const { return false; }

    virtual int batteryLevel() const { return -1; }
    virtual bool batteryCharging() const { return false; }

    // Tests per DEVICE-INITIATED run (the physical button and Auto Test), the only
    // way to average those; requestAveragedMeasurement() covers runs we ask for.
    Q_INVOKABLE virtual void setDeviceTestCount(int count) { Q_UNUSED(count); }

    virtual void connectToDevice(const QBluetoothDeviceInfo& device) = 0;
    Q_INVOKABLE virtual void disconnectFromDevice() = 0;
    Q_INVOKABLE virtual void requestMeasurement() = 0;

    // Averaged measurement over `testCount` tests, where the device supports it.
    // Nothing calls this. Measured on an R2, averaging three readings buys about
    // 0.005% TDS — less than the 0.01% step the device reports in — for 12-22s against
    // ~3.5s. Read docs/CLAUDE_MD/BLE_PROTOCOL.md "Averaging is driver-level only"
    // before wiring it to anything. Drivers that support it clamp the count to their range.
    Q_INVOKABLE virtual void requestAveragedMeasurement(int testCount) {
        Q_UNUSED(testCount);
        requestMeasurement();
    }

    virtual DiFluidUpdateLink* difluidUpdateLink() { return nullptr; }

signals:
    void connectedChanged();
    void tdsChanged(double tds);
    void temperatureChanged(double temperature);
    void measuringChanged();
    void nameChanged();
    void autoTestChanged();
    void batteryChanged();
    // Actual run boundaries, including device-initiated runs and unsuccessful ends.
    // Drivers without these events retain measuringChanged/measurementComplete.
    void measurementStarted();
    void measurementFinished();
    void measurementComplete();
    // Per test of an averaged run, so the UI does not appear hung and no half-finished
    // average stands in for a reading.
    void averageProgress(int completed, int total);
    void errorOccurred(const QString& error);
    // The device answered at connect, but not as this driver expects.
    void connectFailed(const QString& error);
};
