#include "usb/usbmanager.h"
#include "ble/de1logging.h"
#include "usb/serialtransport.h"
#include "usb/usbhotplug.h"

#ifdef Q_OS_ANDROID
#include "usb/androidusbbridge.h"
#endif

#include <QDebug>

// Discovery logs under "USB"; the link this hands off to logs under "Serial"
// (see serialtransport.cpp).
#define USB_LOG(msg)  DE1_LOG_TAGGED("USB", msg)
#define USB_INFO(msg) DE1_INFO_TAGGED("USB", msg)
#define USB_WARN(msg) DE1_WARN_TAGGED("USB", msg)

USBManager::USBManager(QObject* parent)
    : QObject(parent)
{
    m_pollTimer.setInterval(POLL_INTERVAL_MS);
    connect(&m_pollTimer, &QTimer::timeout, this, &USBManager::onPollTimerTick);
}

USBManager::~USBManager()
{
    stopPolling();
#ifdef Q_OS_ANDROID
    cleanupAndroidProbe(true);
#else
    cleanupProbe();
#endif
}

bool USBManager::isDe1Connected() const
{
    return m_transport != nullptr;
}

void USBManager::discardUnopenedTransport(SerialTransport* transport, const QString& portLabel)
{
    USB_WARN(QStringLiteral("Transport failed to open on %1 — discarding and re-arming "
                            "discovery").arg(portLabel));

    // deleteLater, not delete: open() may have emitted queued signals on it.
    transport->deleteLater();

#ifdef Q_OS_ANDROID
    // The probe deliberately left the JNI connection open for the transport to
    // adopt (cleanupAndroidProbe(false)). Nobody adopted it, so release it or
    // the next probe finds it already open and re-probes against a stale handle.
    androidUsbSerial.close();
#else
    // Otherwise the still-plugged-in machine is never re-probed.
    m_settledPorts.remove(portLabel);
#endif
}

QString USBManager::portName() const
{
    return m_connectedPortName;
}

QString USBManager::serialNumber() const
{
    return m_connectedSerialNumber;
}

void USBManager::startPolling()
{
    if (m_pollTimer.isActive()) {
        return;
    }

    USB_INFO(QStringLiteral("Polling started (every %1 ms)").arg(POLL_INTERVAL_MS));

    onPollTimerTick();
    m_pollTimer.start();
}

void USBManager::onHotplugEvent()
{
    // DEBUG: one OS event reaches both USB managers; what each probe finds is the story.
    USB_LOG(QStringLiteral("Hotplug event — running a probe pass now"));
    onPollTimerTick();
}

void USBManager::onPermissionResult()
{
    onHotplugEvent();
#ifdef Q_OS_ANDROID
    if (!androidUsbSerial.hasPermission()) {
        USB_WARN(QStringLiteral("USB permission was not granted — the machine cannot be used "
                                "over USB. Unplug and reconnect it to be asked again."));
    }
#endif
}

void USBManager::onPeerReleasedDevice()
{
#ifdef Q_OS_ANDROID
    if (!m_waitingForPeer) return;
    m_waitingForPeer = false;
    onPollTimerTick();
#endif
}

void USBManager::stopPolling()
{
    m_pollTimer.stop();
#ifdef Q_OS_ANDROID
    // Only a probe: the bridge may be holding a connected device.
    if (m_androidProbing)
        cleanupAndroidProbe(true);
#else
    cleanupProbe();
#endif
}

void USBManager::disconnectUsb()
{
    if (!m_transport) return;

    USB_INFO(QStringLiteral("User-initiated USB disconnect"));

    // Cleared when the cable is physically unplugged.
    m_userDisconnected = true;

    m_connectedPortName.clear();
    m_connectedSerialNumber.clear();

    // The de1Lost handler (main.cpp) closes the connection via de1Device.disconnect().
    // Safe after deleteLater because signals are dispatched synchronously.
    m_transport->deleteLater();
    m_transport = nullptr;

    emit de1Lost();
    emit de1ConnectedChanged();
}

void USBManager::onPollTimerTick()
{
#ifdef Q_OS_ANDROID
    onPollTimerTickAndroid();
#else
    onPollTimerTickDesktop();
#endif
}

#ifdef Q_OS_ANDROID

void USBManager::onPollTimerTickAndroid()
{
    bool devicePresent = androidUsbSerial.hasDevice();

    if (!m_hasLoggedInitialPorts && devicePresent) {
        m_hasLoggedInitialPorts = true;
        QString info = androidUsbSerial.deviceInfo();
        USB_INFO(QStringLiteral("Android USB device found: %1").arg(info));
    }

    if (m_transport && !devicePresent) {
        USB_WARN(QStringLiteral("Connected USB device disappeared"));

        m_connectedPortName.clear();
        m_connectedSerialNumber.clear();
        m_transport = nullptr;
        m_androidPermissionRequested = false;

        emit de1Lost();
        emit de1ConnectedChanged();
        return;
    }

    if (m_androidProbing && !devicePresent) {
        USB_LOG(QStringLiteral("Probing device disappeared, aborting probe"));
        cleanupAndroidProbe(true);
        return;
    }

    if (m_userDisconnected) {
        if (!devicePresent) {
            m_userDisconnected = false;
            m_androidPermissionRequested = false;
            m_hasLoggedInitialPorts = false;
            USB_INFO(QStringLiteral("Device unplugged after user disconnect — ready to "
                                    "reconnect"));
        }
        return;
    }

    if (m_transport) return;
    if (m_androidProbing) return;

    if (!devicePresent) {
        m_androidPermissionRequested = false;
        m_hasLoggedInitialPorts = false;
        return;
    }

    if (!androidUsbSerial.hasPermission()) {
        if (!m_androidPermissionRequested) {
            m_androidPermissionRequested = true;
            USB_INFO(QStringLiteral("Requesting Android USB permission..."));
            androidUsbSerial.requestPermission();
        }
        return;
    }

    if (androidUsbSerial.peerHasDeviceOpen()) {
        if (!m_waitingForPeer)
            USB_LOG(QStringLiteral("USB scale side holds the device — probing once it lets go"));
        m_waitingForPeer = true;
        return;
    }

    probeAndroid();
}

void USBManager::probeAndroid()
{
    m_androidProbing = true;
    m_probeBuffer.clear();

    QString info = androidUsbSerial.deviceInfo();
    USB_LOG(QStringLiteral("Probing Android USB device: %1").arg(info));

    if (!androidUsbSerial.open()) {
        QString err = androidUsbSerial.lastError();
        USB_WARN(QStringLiteral("Failed to open Android USB: %1").arg(err));
        m_androidProbing = false;
        return;
    }

    // A DE1 answers a shot-sample subscribe with [M] data.
    QByteArray probeCmd = QByteArrayLiteral("<+M>\n");
    int written = androidUsbSerial.write(probeCmd);
    USB_LOG(QStringLiteral("Sent probe <+M>, wrote %1 bytes").arg(written));

    m_androidProbeTimer = new QTimer(this);
    m_androidProbeTimer->setSingleShot(true);
    m_androidProbeTimer->setInterval(PROBE_TIMEOUT_MS);
    connect(m_androidProbeTimer, &QTimer::timeout, this, &USBManager::onAndroidProbeTimeout);

    m_androidReadTimer = new QTimer(this);
    m_androidReadTimer->setInterval(50);
    connect(m_androidReadTimer, &QTimer::timeout, this, &USBManager::onAndroidProbeRead);

    m_androidProbeTimer->start();
    m_androidReadTimer->start();
}

void USBManager::onAndroidProbeRead()
{
    QByteArray data = androidUsbSerial.readAvailable();
    if (data.isEmpty()) return;

    m_probeBuffer.append(data);

    // toHex, matching the two sibling probe lines: DE1 responses are \n-terminated,
    // and the macro's .noquote() would let a raw newline split the line and leave
    // the continuation with no [DE1] marker. Only the new chunk: a non-DE1 on the
    // shared id (an HDS) streams for the whole timeout, and the timeout line logs
    // the full buffer once.
    USB_LOG(QStringLiteral("Probe received %1 bytes, total: %2 data: %3")
                .arg(data.size()).arg(m_probeBuffer.size())
                .arg(QString::fromLatin1(data.toHex(' '))));

    if (m_probeBuffer.contains("[M]")) {
        QString info = androidUsbSerial.deviceInfo();
        QStringList parts = info.split(QLatin1Char(':'));
        QString sn = (parts.size() > 2) ? parts[2] : QString();

        USB_INFO(QStringLiteral("Machine found via Android USB (S/N: %1)")
                     .arg(sn.isEmpty() ? QStringLiteral("N/A") : sn));

        // Keep the connection open: SerialTransport adopts it.
        cleanupAndroidProbe(false);

        // Published only once it is actually open — see discardUnopenedTransport().
        auto* transport = new SerialTransport(QStringLiteral("android-usb"), this);
        transport->setSerialNumber(sn);

        transport->open();

        if (!transport->isConnected()) {
            discardUnopenedTransport(transport, QStringLiteral("Android USB"));
            return;
        }

        m_transport = transport;
        m_connectedPortName = QStringLiteral("Android USB");
        m_connectedSerialNumber = sn;

        emit de1ConnectedChanged();
        emit de1Discovered(m_transport);
    }
}

void USBManager::onAndroidProbeTimeout()
{
    // DEBUG, not WARN: the Half Decent Scale enumerates through the same WCH CH9102
    // (0x55D3) the DE1 uses, so an HDS is probed here on every plug-in and never
    // answers <+M> (observed on the tablet). Giving up is the dual-routing design
    // working (usbIdMayBeScale/MayBeMachine in usbhotplug.h). Re-raise this only if a
    // DE1-EXCLUSIVE id ever exists to gate it on.
    USB_LOG(QStringLiteral("Android USB probe timeout — device did not answer <+M> "
                            "(received %1 bytes: %2)")
                 .arg(m_probeBuffer.size())
                 .arg(QString::fromLatin1(m_probeBuffer.toHex())));
    cleanupAndroidProbe(true);
}

void USBManager::cleanupAndroidProbe(bool closeConnection)
{
    if (m_androidProbeTimer) {
        m_androidProbeTimer->stop();
        m_androidProbeTimer->deleteLater();
        m_androidProbeTimer = nullptr;
    }

    if (m_androidReadTimer) {
        m_androidReadTimer->stop();
        m_androidReadTimer->deleteLater();
        m_androidReadTimer = nullptr;
    }

    if (closeConnection) {
        androidUsbSerial.close();
        emit deviceReleased();
    }

    m_probeBuffer.clear();
    m_androidProbing = false;
}

#endif // Q_OS_ANDROID

#ifndef Q_OS_ANDROID

static bool mayBeMachinePort(const QSerialPortInfo& port)
{
#ifdef Q_OS_MACOS
    // Qt lists each port twice, as cu.* and tty.* (qserialportinfo_osx.cpp:183-191, Qt 6.12.1).
    if (port.portName().startsWith(QLatin1String("tty."))) return false;
#endif
    // An HDS on the shared CH9102 still passes this (usbhotplug.h).
    return usbIdMayBeMachine(port.vendorIdentifier(), port.productIdentifier(), port.description());
}

void USBManager::onPollTimerTickDesktop()
{
    const auto ports = QSerialPortInfo::availablePorts();

    if (!m_hasLoggedInitialPorts && !ports.isEmpty()) {
        m_hasLoggedInitialPorts = true;
        for (const auto& port : ports) {
            USB_LOG(QStringLiteral("Found port %1 VID:%2 PID:%3 desc:\"%4\" mfg:\"%5\" "
                                   "serial:%6 sysLoc:%7")
                        .arg(port.portName())
                        .arg(port.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                        .arg(port.productIdentifier(), 4, 16, QLatin1Char('0'))
                        .arg(port.description(), port.manufacturer(), port.serialNumber(),
                             port.systemLocation()));
        }
    }

    QSet<QString> currentPorts;
    QList<QSerialPortInfo> candidatePorts;

    for (const auto& port : ports) {
        if (!mayBeMachinePort(port)) continue;
        currentPorts.insert(port.portName());
        if (!m_settledPorts.contains(port.portName()))
            candidatePorts.append(port);
    }

    if (!m_connectedPortName.isEmpty() && !currentPorts.contains(m_connectedPortName)) {
        USB_WARN(QStringLiteral("Connected port %1 disappeared").arg(m_connectedPortName));

        m_connectedPortName.clear();
        m_connectedSerialNumber.clear();

        // Not deleted: DE1Device may own it via setTransport.
        m_transport = nullptr;

        emit de1Lost();
        emit de1ConnectedChanged();
    }

    if (m_userDisconnected) {
        if (currentPorts.isEmpty()) {
            m_userDisconnected = false;
            m_hasLoggedInitialPorts = false;
            USB_INFO(QStringLiteral("Device unplugged after user disconnect — ready to "
                                    "reconnect"));
        }
        m_settledPorts = currentPorts;
        return;
    }

    if (m_probePort && !currentPorts.contains(m_probingPortInfo.portName())) {
        USB_LOG(QStringLiteral("Probing port %1 disappeared, aborting probe")
                    .arg(m_probingPortInfo.portName()));
        cleanupProbe();
    }

    if (m_transport) {
        m_settledPorts = currentPorts;
        return;
    }
    m_settledPorts.intersect(currentPorts);

    // One probe at a time; onProbeTimeout() comes back for the next port.
    for (const auto& port : candidatePorts) {
        if (m_probePort) break;
        probePort(port);
    }
}

void USBManager::probePort(const QSerialPortInfo& portInfo)
{
    if (m_probePort) {
        return;
    }

    if (m_transport) {
        return;
    }

    USB_LOG(QStringLiteral("Probing port %1 VID:%2 PID:%3 sysLoc:%4")
                .arg(portInfo.portName())
                .arg(portInfo.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                .arg(portInfo.productIdentifier(), 4, 16, QLatin1Char('0'))
                .arg(portInfo.systemLocation()));

    m_probingPortInfo = portInfo;
    m_settledPorts.insert(portInfo.portName());
    m_probeBuffer.clear();

    m_probePort = new QSerialPort(this);
    m_probePort->setPortName(portInfo.portName());
    m_probePort->setBaudRate(115200);
    m_probePort->setDataBits(QSerialPort::Data8);
    m_probePort->setStopBits(QSerialPort::OneStop);
    m_probePort->setParity(QSerialPort::NoParity);
    m_probePort->setFlowControl(QSerialPort::NoFlowControl);

    if (!m_probePort->open(QIODevice::ReadWrite)) {
        USB_WARN(QStringLiteral("Failed to open %1 for probing: %2")
                     .arg(portInfo.portName(), m_probePort->errorString()));
        cleanupProbe();
        return;
    }

    m_probePort->setDataTerminalReady(false);
    m_probePort->setRequestToSend(false);

    connect(m_probePort, &QSerialPort::readyRead, this, &USBManager::onProbeReadyRead);

    m_probeTimer = new QTimer(this);
    m_probeTimer->setSingleShot(true);
    m_probeTimer->setInterval(PROBE_TIMEOUT_MS);
    connect(m_probeTimer, &QTimer::timeout, this, &USBManager::onProbeTimeout);
    m_probeTimer->start();

    m_probePort->write("<+M>\n");
}

void USBManager::onProbeReadyRead()
{
    if (!m_probePort) {
        return;
    }

    m_probeBuffer.append(m_probePort->readAll());

    if (m_probeBuffer.contains("[M]")) {
        QString confirmedPortName = m_probingPortInfo.portName();
        QString sn = m_probingPortInfo.serialNumber();

        USB_INFO(QStringLiteral("Machine found on %1 (S/N: %2)")
                     .arg(confirmedPortName, sn.isEmpty() ? QStringLiteral("N/A") : sn));

        cleanupProbe();

        // Published only once it is actually open — see discardUnopenedTransport().
        auto* transport = new SerialTransport(confirmedPortName, this);
        transport->setSerialNumber(sn);
        transport->open();

        if (!transport->isConnected()) {
            discardUnopenedTransport(transport, confirmedPortName);
            return;
        }

        m_transport = transport;
        m_connectedPortName = confirmedPortName;
        m_connectedSerialNumber = sn;

        emit de1ConnectedChanged();
        emit de1Discovered(m_transport);
    }
}

void USBManager::onProbeTimeout()
{
    if (!m_probePort) {
        return;
    }

    // DEBUG, as on Android: the HDS shares 0x55D3, so a scale is probed here too
    // and never answers <+M>.
    USB_LOG(QStringLiteral("Probe timeout on %1 — device did not answer <+M> "
                            "(received %2 bytes: %3)")
                 .arg(m_probingPortInfo.portName())
                 .arg(m_probeBuffer.size())
                 .arg(QString::fromLatin1(m_probeBuffer.toHex())));

    cleanupProbe();
    emit deviceReleased();
    // One cable can bring several ports, and with scanning off no tick follows this one.
    onPollTimerTickDesktop();
}

void USBManager::cleanupProbe()
{
    if (m_probeTimer) {
        m_probeTimer->stop();
        m_probeTimer->deleteLater();
        m_probeTimer = nullptr;
    }

    if (m_probePort) {
        if (m_probePort->isOpen()) {
            m_probePort->close();
        }
        m_probePort->deleteLater();
        m_probePort = nullptr;
    }

    m_probeBuffer.clear();
}

#endif // !Q_OS_ANDROID
