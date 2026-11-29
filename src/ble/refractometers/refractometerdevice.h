#pragma once

#include <QBluetoothDeviceInfo>
#include <QObject>
#include <QString>

class DiFluidUpdateLink;

/**
 * Abstract base for refractometer drivers.
 *
 * Defines the QObject surface that BLEManager, MainController, and QML
 * consume so a single `Refractometer` context property can carry any model.
 *
 * The Q_PROPERTYs and signals live on the base — concrete drivers MUST NOT
 * redeclare them. Redeclaring with `NOTIFY` would shadow the base signal in
 * Qt's meta-system; QML bindings that resolve through the base context
 * property would silently miss the subclass emission.
 */
class RefractometerDevice : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ isConnected NOTIFY connectedChanged)
    Q_PROPERTY(double tds READ tds NOTIFY tdsChanged)
    Q_PROPERTY(double temperature READ temperature NOTIFY temperatureChanged)
    Q_PROPERTY(bool measuring READ isMeasuring NOTIFY measuringChanged)
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    // Whether the device starts a measurement by itself. Reflects the device's echo of
    // its own stored setting — never assumed from our write. The value it settles on is
    // driven by Settings.app.refractometerAutoTest, pushed on connect. Devices with no
    // such feature report false and ignore attempts to set it.
    Q_PROPERTY(bool autoTest READ autoTest NOTIFY autoTestChanged)
    // Bindable from QML so the declarative layer can hide a control the device cannot
    // honour. As a Q_INVOKABLE-only method this was invisible to bindings, and the
    // Connections-page toggle was offered for an R1 — which persisted the setting and
    // did nothing on the device, forever, with no feedback.
    Q_PROPERTY(bool supportsAutoTest READ supportsAutoTest CONSTANT)
    // The last level the device reported, kept after it disconnects; -1 if it never has.
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryChanged)
    Q_PROPERTY(bool batteryCharging READ batteryCharging NOTIFY batteryChanged)

public:
    using QObject::QObject;
    ~RefractometerDevice() override = default;

    // Physically implausible reading ceiling shared by all refractometer
    // drivers. Real coffee never approaches this; a value above it is a
    // hardware fault (R2 has an explicit out-of-range sentinel that lands
    // in the TDS field, R1 doesn't but the gate still catches bad decrypts).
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

    // Auto Test: the device starts a measurement itself when it detects the sample
    // being loaded. Off by default on devices that support it; a device that does not
    // reports false and ignores setAutoTest(). The device persists the setting, but
    // Decenza owns the intent — Settings.app.refractometerAutoTest is pushed on every
    // connect, because the R2 is only connected while the review page is open.
    virtual bool autoTest() const { return false; }
    Q_INVOKABLE virtual void setAutoTest(bool enabled) { Q_UNUSED(enabled); }
    // Whether this device supports Auto Test at all — drives whether UI offers it.
    Q_INVOKABLE virtual bool supportsAutoTest() const { return false; }

    virtual int batteryLevel() const { return -1; }
    virtual bool batteryCharging() const { return false; }

    // How many tests a DEVICE-INITIATED measurement takes. Distinct from
    // requestAveragedMeasurement(), which averages a run we asked for: this governs
    // runs the device starts on its own — the physical button and Auto Test — and so
    // is the only way to make those averaged. Devices without the notion ignore it.
    Q_INVOKABLE virtual void setDeviceTestCount(int count) { Q_UNUSED(count); }

    virtual void connectToDevice(const QBluetoothDeviceInfo& device) = 0;
    Q_INVOKABLE virtual void disconnectFromDevice() = 0;
    Q_INVOKABLE virtual void requestMeasurement() = 0;

    // Averaged measurement over `testCount` tests, where the device supports it.
    // Nothing calls this. Measured on an R2, averaging three readings buys about
    // 0.005% TDS — less than the 0.01% step the device reports in — for 12-22s against
    // ~3.5s. Read docs/CLAUDE_MD/BLE_PROTOCOL.md "Averaging is driver-level only"
    // before wiring it to anything.
    //
    // The base implementation falls back to a single measurement, so a device with no
    // averaging (DiFluidR1) needs no code and a caller always gets a reading rather
    // than silence. Drivers that do support it clamp the count to their own range.
    Q_INVOKABLE virtual void requestAveragedMeasurement(int testCount) {
        Q_UNUSED(testCount);
        requestMeasurement();
    }

    // The driver's hook for a WiFi firmware update, or null when it has none.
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
    // Progress through a multi-test averaged run: `completed` of `total` tests done.
    // Lets the UI show that several tests are being taken rather than appearing hung,
    // without putting a half-finished average where a final reading belongs.
    void averageProgress(int completed, int total);
    void errorOccurred(const QString& error);
    // The device answered at connect, but not as this driver expects.
    void connectFailed(const QString& error);
    void logMessage(const QString& message);
};
