#pragma once

#include <QObject>
#include <QSet>
#include <QTimer>

#ifndef Q_OS_ANDROID
#include <QSerialPort>
#include <QSerialPortInfo>
#endif

class SerialTransport;

/**
 * USB discovery for the DE1. On Android it goes through androidUsbSerial, since
 * Qt's serial classes cannot reach USB devices there.
 */
class USBManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool de1Connected READ isDe1Connected NOTIFY de1ConnectedChanged)
    Q_PROPERTY(QString portName READ portName NOTIFY de1ConnectedChanged)
    Q_PROPERTY(QString serialNumber READ serialNumber NOTIFY de1ConnectedChanged)

public:
    explicit USBManager(QObject* parent = nullptr);
    ~USBManager() override;

    bool isDe1Connected() const;
    QString portName() const;
    QString serialNumber() const;

    void startPolling();
    void stopPolling();

    // See UsbScaleManager::onHotplugEvent — same contract, same reason: the tick is
    // hasDevice()-driven, so hotplug runs it rather than duplicating it.
    void onHotplugEvent();

    // Reports if permission is STILL absent after the dialog closed: the only
    // signal a denial produces.
    void onPermissionResult();

    // The other USB manager closed a device it probed and rejected (Android).
    void onPeerReleasedDevice();

    Q_INVOKABLE void disconnectUsb();

    SerialTransport* transport() const { return m_transport; }

signals:
    void de1ConnectedChanged();
    void de1Discovered(SerialTransport* transport);
    void de1Lost();
    void androidDeviceReleased();

private slots:
    void onPollTimerTick();

private:
    // For a confirmed DE1 whose transport failed to open.
    //
    // Must run BEFORE m_transport is assigned. isDe1Connected() is
    // `m_transport != nullptr`, and main.cpp reads it to skip the BLE connect on
    // de1Discovered and the retry in the reconnect ladder — so a non-null pointer
    // to a transport that never opened leaves the DE1 unreachable over both
    // transports until a restart.
    //
    // Safe to delete only because de1Discovered() has not been emitted yet. Once
    // the transport is live DE1Device owns it — see the port-disappeared path.
    void discardUnopenedTransport(SerialTransport* transport, const QString& portLabel);

    QTimer m_pollTimer;
    SerialTransport* m_transport = nullptr;
    bool m_userDisconnected = false;  // Suppress auto-reconnect after user-initiated disconnect
    QString m_connectedPortName;
    QString m_connectedSerialNumber;
    QByteArray m_probeBuffer;
    bool m_hasLoggedInitialPorts = false;

#ifdef Q_OS_ANDROID
    void onPollTimerTickAndroid();
    void probeAndroid();
    void onAndroidProbeRead();
    void onAndroidProbeTimeout();
    void cleanupAndroidProbe(bool closeConnection);

    bool m_androidProbing = false;
    bool m_waitingForPeer = false;  // skipped a probe while the other manager held the device
    bool m_androidPermissionRequested = false;
    QTimer* m_androidProbeTimer = nullptr;
    QTimer* m_androidReadTimer = nullptr;
#else
    void onPollTimerTickDesktop();
    void probePort(const QSerialPortInfo& portInfo);
    void onProbeReadyRead();
    void onProbeTimeout();
    void cleanupProbe();

    QSet<QString> m_knownPorts;
    QSet<QString> m_probingPorts;
    QSerialPort* m_probePort = nullptr;
    QTimer* m_probeTimer = nullptr;
    QSerialPortInfo m_probingPortInfo;
#endif

    static constexpr int POLL_INTERVAL_MS = 2000;
    static constexpr int PROBE_TIMEOUT_MS = 2000;
    static constexpr uint16_t VENDOR_ID_WCH = 0x1A86;
    static constexpr uint16_t PRODUCT_ID_DE1 = 0x55D3;  // CH9102 — shared with the HDS (usbhotplug.h)
};
