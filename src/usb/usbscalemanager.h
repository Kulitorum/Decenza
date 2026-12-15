#pragma once

#include "usbhotplug.h"

#include <QObject>
#include <QSet>
#include <QTimer>

#ifndef Q_OS_ANDROID
#include <QSerialPort>
#include <QSerialPortInfo>
#endif

class UsbDecentScale;

/**
 * A probe-confirmed scale is only AVAILABLE: it does NOT auto-connect, so it can
 * be tested over Bluetooth/WiFi instead. Selecting it in the discovered list (or
 * auto-reconnect when it is the saved primary) calls connectToScale().
 */
class UsbScaleManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool scaleConnected READ isScaleConnected NOTIFY scaleConnectedChanged)

public:
    explicit UsbScaleManager(QObject* parent = nullptr);
    ~UsbScaleManager() override;

    bool isScaleConnected() const;
    UsbDecentScale* scale() const { return m_scale; }

    void startPolling();
    void stopPolling();

    // The timer's pass is hasDevice()-driven, so attach and detach need no
    // separate handling.
    //
    // Not probeNow(): that carries user-scan semantics (forgets probed ports, emits
    // probeFinished for the scanning indicator), which a cable event is not.
    void onHotplugEvent();

    // Reports if permission is STILL absent after the dialog closed: the only
    // signal a denial produces.
    void onPermissionResult();

    // The other USB manager closed a device it probed and rejected (Android).
    void onPeerReleasedDevice();

    // Exists because "Scan for Devices" means find my devices, not find my
    // Bluetooth devices: USB detection is otherwise a background poll the scan
    // button does not touch.
    void probeNow();

    // Called via BLEManager::usbConnectRequested, or on startup when the USB scale
    // is the saved primary.
    Q_INVOKABLE void connectToScale();

    // WITHOUT marking it lost: for a switch to a BLE/WiFi scale while this one
    // stays plugged in, so the two do not double-feed WeightProcessor.
    void disconnectScale();

signals:
    void scaleConnectedChanged();
    void scaleDiscovered(UsbDecentScale* scale);
    void scaleLost();
    // Probe-confirmed presence, NOT a connection.
    void usbScaleAvailable();
    void usbScaleUnavailable();
    void probeFinished();
    void androidDeviceReleased();

private slots:
    void onPollTimerTick();

private:
    // The only way this class writes a log line.
    void log(const QString& message);
    void info(const QString& message);
    void warn(const QString& message);

    // Once per scan-initiated pass, when the probe settles rather than when it starts.
    void finishScanProbe();
    bool m_scanProbePending = false;

    QTimer m_pollTimer;
    UsbDecentScale* m_scale = nullptr;
    bool m_hasLoggedInitialPorts = false;
    // Probe-confirmed and still plugged in, NOT necessarily connected.
    bool m_scaleAvailable = false;
    void setScaleAvailable(bool available);

    // Emits scaleLost() BEFORE deleting m_scale: main.cpp's handler reads scale()
    // to unwire weight signals. Idempotent, so the poll detector and the
    // connectedChanged handler cannot double-fire.
    bool teardownConnectedScale();

#ifdef Q_OS_ANDROID
    void onPollTimerTickAndroid();
    void probeAndroid();
    void onAndroidProbeRead();
    void onAndroidProbeTimeout();
    void cleanupAndroidProbe(bool closeConnection);

    bool m_androidProbing = false;
    bool m_waitingForPeer = false;  // skipped a probe while the other manager held the device
    bool m_connectWhenReleased = false;
    bool m_androidPermissionRequested = false;
    QByteArray m_probeBuffer;
    QTimer* m_androidProbeTimer = nullptr;
    QTimer* m_androidReadTimer = nullptr;
#else
    void onPollTimerTickDesktop();
    void probePort(const QSerialPortInfo& portInfo);
    void onProbeReadyRead();
    void onProbeTimeout();
    void cleanupProbe();

    QSet<QString> m_knownPorts;
    QSerialPort* m_probePort = nullptr;
    QTimer* m_probeTimer = nullptr;
    QSerialPortInfo m_probingPortInfo;
    QByteArray m_probeBuffer;
    // Reopened by connectToScale(). Cleared on unplug.
    QString m_confirmedPortName;
#endif

    // Android has hotplug, so the timer only catches a broadcast that never
    // arrived (backgrounded, or an OEM build that drops it) — a safety net, hence
    // slow. Elsewhere there is no hotplug (see usbhotplug.h) and the timer IS the
    // detection path.
#ifdef Q_OS_ANDROID
    static constexpr int POLL_INTERVAL_MS = 60000;
#else
    static constexpr int POLL_INTERVAL_MS = 2000;
#endif
    static constexpr int PROBE_TIMEOUT_MS = 3000;
    static constexpr uint16_t VENDOR_ID_WCH = 0x1A86;
    static bool isScalePid(uint16_t pid) { return usbPidMayBeScale(static_cast<int>(pid)); }
};
