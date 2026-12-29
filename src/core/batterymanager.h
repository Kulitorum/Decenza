#pragma once

#include <QObject>
#include "core/logcollapse.h"

#include <QTimer>

class DE1Device;
class Settings;

// Switches the DE1's USB charge port (MMR 0x803854, 1=on, 0=off) to protect the
// battery of the tablet charging from it. The DE1 re-enables the port by itself
// after 10 minutes without a command, so the decision is resent every 60 s.
//
// Mismatch: port commanded ON but the OS reports DISCHARGING means the port is not
// delivering power (DE1 asleep, or a BLE write silently failed). Alert only after
// 5 consecutive checks (~5 min): the DE1 cuts USB power briefly for its own needs,
// e.g. preheating.
//
// iOS cannot tell the DE1 port from a wall charger, so on wall power a port that is
// off still reads as CHARGING: no false alerts, but no "wrong power source" either.

class BatteryManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(int batteryPercent READ batteryPercent NOTIFY batteryPercentChanged)

    // Android/iOS: the OS charging status, NOT what we commanded. Desktop: the command.
    Q_PROPERTY(bool isCharging READ isCharging NOTIFY isChargingChanged)

    Q_PROPERTY(int chargingMode READ chargingMode WRITE setChargingMode NOTIFY chargingModeChanged)

    // false = keep the DE1 USB port off, ignoring chargingMode.
    Q_PROPERTY(bool usbChargerEnabled READ usbChargerEnabled WRITE setUsbChargerEnabled NOTIFY usbChargerEnabledChanged)

public:
    // Stored as int in QSettings under "smartBatteryCharging".
    enum ChargingMode {
        Off   = 0,  // DE1 USB port always on  — battery charges freely to 100 %
        On    = 1,  // Smart charging 55–65 %  — extends battery lifespan
        Night = 2   // Smart charging 90–95 %  — keeps battery high for morning use
    };
    Q_ENUM(ChargingMode)

    explicit BatteryManager(QObject* parent = nullptr);

    // Required before checkBattery() can send any command.
    void setDE1Device(DE1Device* device);

    void setSettings(Settings* settings);

    // OS readings only. A failed read and desktop USB commands are not measurements.
    int measuredPercent() const { return m_measuredPercent; }
    int measuredCharging() const {
        if (m_measuredPercent < 0 || m_androidBatteryStatus < 2 || m_androidBatteryStatus > 5)
            return -1;
        return osReportsCharging();
    }
    int  batteryPercent() const { return m_batteryPercent; }
    bool isCharging()     const { return m_isCharging; }
    int  chargingMode()   const { return m_chargingMode; }
    bool usbChargerEnabled() const { return m_usbChargerEnabled; }

    // Call on app exit or suspend, so the tablet charges while the app is not
    // running (de1app behaviour).
    void ensureChargerOn();

    // false on Suspended, true on any other state — see m_appActive.
    void setAppActive(bool active);

public slots:
    void setChargingMode(int mode);

    void setUsbChargerEnabled(bool enabled);

    void checkBattery();

signals:
    void measurementsChanged();
    void batteryPercentChanged();
    void isChargingChanged();
    void chargingModeChanged();
    void usbChargerEnabledChanged();

    void chargingMismatchDetected();
    void chargingMismatchResolved();

private:
    // On Android and iOS also captures m_androidBatteryStatus and m_androidPlugged.
    int  readPlatformBatteryPercent();

    void applySmartCharging();

    DE1Device* m_device   = nullptr;
    Settings*  m_settings = nullptr;
    QTimer     m_checkTimer;

    // Suspend gate for the poll. m_checkTimer can tick after applicationStateChanged
    // reports Suspended but before Android freezes the event loop. The poll has
    // nothing to do then: ensureChargerOn() runs later in the same suspend handler,
    // and main.cpp re-runs checkBattery() on resume. It also keeps the poll's JNI
    // allocation out of the suspend window, where crash #1408 surfaced (an abort in
    // ART's AddGlobalRef, a global-ref table overflow from a leak elsewhere; the gate
    // removes this trigger, it does not fix such a leak).
    //
    // Re-armed on ANY non-Suspended state, not just Active: a resume can land on
    // Inactive and stay there (split-screen, overlays), and a gate waiting for Active
    // would stop port-OFF being reasserted, so the DE1's auto-enable would charge the
    // tablet past the ceiling.
    bool m_appActive = true;

    bool osReportsCharging() const { return m_androidBatteryStatus == 2 || m_androidBatteryStatus == 5; }
    int  m_measuredPercent = -1;
    int  m_batteryPercent = 100;
    bool m_isCharging     = true;
    int  m_chargingMode   = On;
    bool m_usbChargerEnabled = true;

    // true = port off, waiting for the lower threshold; false = charging toward the
    // upper. Persisted ("battery/discharging") so restarts don't reset the cycle.
    bool m_discharging = false;

    // OS-reported charging state, independent of what we commanded.
    // m_androidBatteryStatus — Android BATTERY_STATUS_* values, iOS mapped onto them:
    //   1=UNKNOWN  2=CHARGING  3=DISCHARGING  4=NOT_CHARGING  5=FULL
    // m_androidPlugged — 0=UNPLUGGED  1=AC  2=USB (from DE1)  4=WIRELESS;
    //   iOS Charging/Full maps to USB(2), as iOS can't distinguish the source.
    // Both stay -1 on desktop.
    int m_androidBatteryStatus = -1;
    int m_androidPlugged       = -1;

    int  m_chargingMismatchCount = 0;
    bool m_chargingMismatch      = false;
    // False until a command is sent: a port we never commanded cannot be evidence
    // that our command failed.
    bool m_portCommandedOn       = false;

    // Process-lifetime polls: retain state transitions and five-point progress.
    // Pending similar-sample counts ride on the next meaningful change.
    LogCollapse m_pollCollapse{LogCollapse::kChangesOnly};
    int m_lastLoggedBatteryPercent = -1;
    QString m_lastLoggedBatteryState;
};
