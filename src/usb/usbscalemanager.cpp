#include "usb/usbscalemanager.h"
#include "usb/usbdecentscale.h"
#include "ble/protocol/decentscaleprotocol.h"

#include "ble/scales/scalelogging.h"

#ifdef Q_OS_ANDROID
#include "usb/androidusbbridge.h"
#endif

#include <QDebug>

void UsbScaleManager::log(const QString& message)
{
    SCALE_LOG_TAGGED("USB Scale", message);
}

void UsbScaleManager::info(const QString& message)
{
    SCALE_INFO_TAGGED("USB Scale", message);
}

void UsbScaleManager::warn(const QString& message)
{
    SCALE_WARN_TAGGED("USB Scale", message);
}

UsbScaleManager::UsbScaleManager(QObject* parent)
    : QObject(parent)
{
    m_pollTimer.setInterval(POLL_INTERVAL_MS);
    connect(&m_pollTimer, &QTimer::timeout, this, &UsbScaleManager::onPollTimerTick);
}

UsbScaleManager::~UsbScaleManager()
{
    stopPolling();
#ifdef Q_OS_ANDROID
    cleanupAndroidProbe(true);
#else
    cleanupProbe();
#endif
}

bool UsbScaleManager::isScaleConnected() const
{
    return m_scale != nullptr;
}

void UsbScaleManager::setScaleAvailable(bool available)
{
    if (m_scaleAvailable == available) return;
    m_scaleAvailable = available;
    if (available) {
        emit usbScaleAvailable();
    } else {
        emit usbScaleUnavailable();
    }
}

// ---------------------------------------------------------------------------
// Connect on demand (selection / saved-primary auto-reconnect)
// ---------------------------------------------------------------------------

void UsbScaleManager::connectToScale()
{
    if (m_scale) return;
    if (!m_scaleAvailable) {
        log(QStringLiteral("connectToScale() called but no scale available"));
        return;
    }

#ifdef Q_OS_ANDROID
    if (!androidUsbScale.hasDevice()) {
        warn(QStringLiteral("connectToScale(): device no longer present"));
        setScaleAvailable(false);
        return;
    }
    if (!androidUsbScale.hasPermission()) {
        warn(QStringLiteral("connectToScale(): no USB permission"));
        return;
    }

    // Open from the probe, unless disconnectScale() closed it on a switch away.
    if (!androidUsbScale.isOpen() && androidUsbScale.peerHasDeviceOpen()) {
        log(QStringLiteral("DE1 side holds the device — connecting once it lets go"));
        m_waitingForPeer = true;
        m_connectWhenReleased = true;
        return;
    }
    if (!androidUsbScale.isOpen() && !androidUsbScale.open()) {
        warn(QStringLiteral("connectToScale(): reopen failed: %1").arg(androidUsbScale.lastError()));
        setScaleAvailable(false);
        return;
    }

    info(QStringLiteral("Connecting (Android)"));

    m_scale = new UsbDecentScale(this);
    m_scale->open();
#else
    if (m_confirmedPortName.isEmpty()) {
        warn(QStringLiteral("connectToScale(): no confirmed port"));
        return;
    }

    info(QStringLiteral("Connecting on %1").arg(m_confirmedPortName));

    m_scale = new UsbDecentScale(this);
    m_scale->open(m_confirmedPortName);
#endif

    // No scaleDiscovered for a failed open: that would wire a dead object and, on
    // desktop, leave m_confirmedPortName/m_knownPorts pinned so polling never
    // re-probes the still-plugged-in scale.
    if (!m_scale->isConnected()) {
        warn(QStringLiteral("open() failed — scale did not connect, retrying discovery"));
        m_scale->deleteLater();
        m_scale = nullptr;
#ifdef Q_OS_ANDROID
        androidUsbScale.close();
#else
        m_knownPorts.remove(m_confirmedPortName);
        m_confirmedPortName.clear();
#endif
        setScaleAvailable(false);
        return;
    }

    // Unconditional, not Android-only: with USB scanning off (the default) desktop
    // has no poll and no hotplug, so a manual "Scan for Devices" was the only
    // trigger left. Measured on macOS without it: port died t=253.7, scale still
    // held until the scan at t=272.9 — 19 s with neither the USB scale nor its
    // FlowScale fallback.
    connect(m_scale, &ScaleDevice::connectedChanged, this, [this] {
        if (m_scale && !m_scale->isConnected()) {
            warn(QStringLiteral("Connection lost — scale reported disconnected"));
            teardownConnectedScale();
        }
    });

    emit scaleConnectedChanged();
    emit scaleDiscovered(m_scale);
}

bool UsbScaleManager::teardownConnectedScale()
{
    if (!m_scale) return false;

    // BEFORE close(): close() emits connectedChanged synchronously, which would
    // re-enter this function and double-free m_scale.
    disconnect(m_scale, &ScaleDevice::connectedChanged, this, nullptr);

    emit scaleLost();

    m_scale->close();
    m_scale->deleteLater();
    m_scale = nullptr;

#ifdef Q_OS_ANDROID
    m_androidPermissionRequested = false;
    // UsbDecentScale::close() deliberately leaves this to us.
    androidUsbScale.close();
#else
    m_confirmedPortName.clear();
#endif
    m_hasLoggedInitialPorts = false;

    setScaleAvailable(false);
    emit scaleConnectedChanged();
    return true;
}

void UsbScaleManager::disconnectScale()
{
#ifdef Q_OS_ANDROID
    m_connectWhenReleased = false;  // switched elsewhere before the DE1 probe let go
#endif
    if (!m_scale) return;

    info(QStringLiteral("Disconnected (switched to another scale)"));

    // Before close(): same re-entrancy hazard as teardownConnectedScale().
    disconnect(m_scale, &ScaleDevice::connectedChanged, this, nullptr);

    m_scale->close();
    m_scale->deleteLater();
    m_scale = nullptr;

#ifdef Q_OS_ANDROID
    // The device stays enumerated, so m_scaleAvailable is left as is.
    androidUsbScale.close();
#endif

    emit scaleConnectedChanged();
}

void UsbScaleManager::startPolling()
{
    if (m_pollTimer.isActive()) return;

    info(QStringLiteral("Polling started (every %1 ms)").arg(POLL_INTERVAL_MS));

    onPollTimerTick();
    m_pollTimer.start();
}

void UsbScaleManager::onHotplugEvent()
{
    // DEBUG: one OS event reaches both USB managers; what each probe finds is the story.
    log(QStringLiteral("Hotplug event — running a probe pass now"));
    onPollTimerTick();
}

void UsbScaleManager::onPermissionResult()
{
    onHotplugEvent();
#ifdef Q_OS_ANDROID
    if (!m_scale && !androidUsbScale.hasPermission()) {
        warn(QStringLiteral("USB permission was not granted — the scale cannot be used. "
                            "Unplug and reconnect it to be asked again."));
    }
#endif
}

void UsbScaleManager::onPeerReleasedDevice()
{
#ifdef Q_OS_ANDROID
    if (!m_waitingForPeer) return;
    m_waitingForPeer = false;
    if (m_connectWhenReleased) {
        m_connectWhenReleased = false;
        connectToScale();
        return;
    }
#else
    // The port was busy when this side tried it: Qt locks a port while it is open
    // (qserialport_unix.cpp:307-322, Qt 6.12.1).
    m_knownPorts.clear();
#endif
    onPollTimerTick();
}

void UsbScaleManager::probeNow()
{
    log(QStringLiteral("On-demand probe requested (scan)"));
    m_scanProbePending = true;
#ifdef Q_OS_ANDROID
    // A scan is the user asking again; without this the button is inert for the
    // rest of the session after a denial.
    m_androidPermissionRequested = false;
#endif

#ifndef Q_OS_ANDROID
    // A scan RETRIES a port that previously failed to answer (a scale still
    // booting, a cable reseated). The background poll probes each port once —
    // re-probing every 2 s would hammer a device that isn't a scale.
    //
    // Not cleared when a scale is already connected: m_confirmedPortName is in
    // this set and re-probing the live port would disturb the connection.
    if (!m_scale)
        m_knownPorts.clear();
#endif

    onPollTimerTick();

    // A pass does not always start a probe; without this the scan indicator stays
    // pinned on a probe that never began.
    const bool probeRunning =
#ifdef Q_OS_ANDROID
        m_androidProbeTimer != nullptr;
#else
        m_probePort != nullptr;
#endif
    if (probeRunning) {
        log(QStringLiteral("Probing for USB scale (scan)"));
    } else {
        log(QStringLiteral("Scan: nothing new to probe"));
        finishScanProbe();
    }
}

void UsbScaleManager::finishScanProbe()
{
    if (!m_scanProbePending)
        return;
    m_scanProbePending = false;
    emit probeFinished();
}

void UsbScaleManager::stopPolling()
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

void UsbScaleManager::onPollTimerTick()
{
#ifdef Q_OS_ANDROID
    onPollTimerTickAndroid();
#else
    onPollTimerTickDesktop();
#endif
}

#ifdef Q_OS_ANDROID

void UsbScaleManager::onPollTimerTickAndroid()
{
    bool devicePresent = androidUsbScale.hasDevice();

    if (!m_hasLoggedInitialPorts && devicePresent) {
        m_hasLoggedInitialPorts = true;
        QString deviceInfo = androidUsbScale.deviceInfo();
        info(QStringLiteral("Device found: %1").arg(deviceInfo));
    }

    if (m_scale && !devicePresent) {
        warn(QStringLiteral("Scale disconnected — connected scale disappeared"));
        teardownConnectedScale();
        return;
    }

    // The JNI connection has been held open since the probe confirmed.
    if (!m_scale && m_scaleAvailable && !devicePresent) {
        info(QStringLiteral("Scale unplugged before connect"));
        androidUsbScale.close();
        m_androidPermissionRequested = false;
        m_hasLoggedInitialPorts = false;
        setScaleAvailable(false);
        return;
    }

    if (m_androidProbing && !devicePresent) {
        log(QStringLiteral("Probing device disappeared"));
        cleanupAndroidProbe(true);
        return;
    }

    if (m_scale) return;
    if (m_scaleAvailable) return;   // awaiting selection
    if (m_androidProbing) return;
    if (!devicePresent) {
        m_androidPermissionRequested = false;
        m_hasLoggedInitialPorts = false;
        return;
    }

    if (!androidUsbScale.hasPermission()) {
        if (!m_androidPermissionRequested) {
            m_androidPermissionRequested = true;
            info(QStringLiteral("Requesting USB permission..."));
            androidUsbScale.requestPermission();
        }
        return;
    }

    if (androidUsbScale.peerHasDeviceOpen()) {
        if (!m_waitingForPeer)
            log(QStringLiteral("DE1 side holds the device — probing once it lets go"));
        m_waitingForPeer = true;
        return;
    }

    probeAndroid();
}

void UsbScaleManager::probeAndroid()
{
    m_androidProbing = true;
    m_probeBuffer.clear();

    QString info = androidUsbScale.deviceInfo();
    log(QStringLiteral("Probing: %1").arg(info));

    if (!androidUsbScale.open()) {
        QString err = androidUsbScale.lastError();
        warn(QStringLiteral("Failed to open: %1").arg(err));
        m_androidProbing = false;
        return;
    }

    // The init command wakes the scale.
    QByteArray initCmd(7, 0);
    initCmd[0] = 0x03;
    initCmd[1] = 0x20;
    initCmd[2] = 0x01;
    uint8_t xorVal = 0;
    for (int i = 0; i < 6; i++) xorVal ^= static_cast<uint8_t>(initCmd[i]);
    initCmd[6] = static_cast<char>(xorVal);

    androidUsbScale.write(initCmd);
    log(QStringLiteral("Sent init command"));

    m_androidProbeTimer = new QTimer(this);
    m_androidProbeTimer->setSingleShot(true);
    m_androidProbeTimer->setInterval(PROBE_TIMEOUT_MS);
    connect(m_androidProbeTimer, &QTimer::timeout, this, &UsbScaleManager::onAndroidProbeTimeout);

    m_androidReadTimer = new QTimer(this);
    m_androidReadTimer->setInterval(50);
    connect(m_androidReadTimer, &QTimer::timeout, this, &UsbScaleManager::onAndroidProbeRead);

    m_androidProbeTimer->start();
    m_androidReadTimer->start();
}

void UsbScaleManager::onAndroidProbeRead()
{
    QByteArray data = androidUsbScale.readAvailable();
    if (data.isEmpty()) return;

    m_probeBuffer.append(data);

    if (DecentScaleProtocol::indexOfWeightPacket(m_probeBuffer) < 0)
        return;

    info(QStringLiteral("Half Decent Scale confirmed (weight packet received)"));

    // DON'T close: connectToScale() reuses the JNI connection.
    cleanupAndroidProbe(false);

    setScaleAvailable(true);
}

void UsbScaleManager::onAndroidProbeTimeout()
{
    log(QStringLiteral("Probe timeout (%1 bytes: %2)")
            .arg(m_probeBuffer.size())
            .arg(QString::fromLatin1(m_probeBuffer.toHex())));
    cleanupAndroidProbe(true);
}

void UsbScaleManager::cleanupAndroidProbe(bool closeConnection)
{
    // The single point a probe pass ends.
    finishScanProbe();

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
        androidUsbScale.close();
        emit deviceReleased();
    }

    m_probeBuffer.clear();
    m_androidProbing = false;
}

#endif // Q_OS_ANDROID

#ifndef Q_OS_ANDROID

void UsbScaleManager::onPollTimerTickDesktop()
{
    const auto ports = QSerialPortInfo::availablePorts();

    if (!m_hasLoggedInitialPorts && !ports.isEmpty()) {
        m_hasLoggedInitialPorts = true;
        for (const auto& port : ports) {
            if (usbIdMayBeScale(port.vendorIdentifier(), port.productIdentifier())) {
                log(QStringLiteral("Found %1 (VID:%2 PID:%3)")
                        .arg(port.portName())
                        .arg(port.vendorIdentifier(), 4, 16, QLatin1Char('0'))
                        .arg(port.productIdentifier(), 4, 16, QLatin1Char('0')));
            }
        }
    }

    QSet<QString> currentPorts;
    QList<QSerialPortInfo> candidatePorts;

    for (const auto& port : ports) {
        if (usbIdMayBeScale(port.vendorIdentifier(), port.productIdentifier())) {
            currentPorts.insert(port.portName());

            if (!m_knownPorts.contains(port.portName())
                && !m_probePort) {
                candidatePorts.append(port);
            }
        }
    }

    if (m_scale && !m_scale->isConnected()) {
        warn(QStringLiteral("Scale disconnected — port lost"));
        teardownConnectedScale();
    }

    if (!m_scale && m_scaleAvailable && !m_confirmedPortName.isEmpty()
        && !currentPorts.contains(m_confirmedPortName)) {
        info(QStringLiteral("Scale unplugged before connect (%1)").arg(m_confirmedPortName));
        m_confirmedPortName.clear();
        m_hasLoggedInitialPorts = false;
        setScaleAvailable(false);
    }

    if (m_probePort && m_probingPortInfo.portName().isEmpty() == false
        && !currentPorts.contains(m_probingPortInfo.portName())) {
        log(QStringLiteral("Probing port disappeared"));
        cleanupProbe();
    }

    m_knownPorts = currentPorts;

    // Single-scale invariant: never probe while one is connected OR available.
    if (!m_probePort && !candidatePorts.isEmpty() && !m_scale && !m_scaleAvailable) {
        probePort(candidatePorts.first());
    }
}

void UsbScaleManager::probePort(const QSerialPortInfo& portInfo)
{
    if (m_probePort || m_scale) return;

    log(QStringLiteral("Probing %1").arg(portInfo.portName()));

    m_probingPortInfo = portInfo;
    m_probeBuffer.clear();

    m_probePort = new QSerialPort(this);
    m_probePort->setPortName(portInfo.portName());
    m_probePort->setBaudRate(115200);
    m_probePort->setDataBits(QSerialPort::Data8);
    m_probePort->setStopBits(QSerialPort::OneStop);
    m_probePort->setParity(QSerialPort::NoParity);
    m_probePort->setFlowControl(QSerialPort::NoFlowControl);

    if (!m_probePort->open(QIODevice::ReadWrite)) {
        warn(QStringLiteral("Failed to open %1: %2")
                 .arg(portInfo.portName(), m_probePort->errorString()));
        cleanupProbe();
        return;
    }

    m_probePort->setDataTerminalReady(false);
    m_probePort->setRequestToSend(false);

    connect(m_probePort, &QSerialPort::readyRead, this, &UsbScaleManager::onProbeReadyRead);

    m_probeTimer = new QTimer(this);
    m_probeTimer->setSingleShot(true);
    m_probeTimer->setInterval(PROBE_TIMEOUT_MS);
    connect(m_probeTimer, &QTimer::timeout, this, &UsbScaleManager::onProbeTimeout);
    m_probeTimer->start();

    QByteArray initCmd(7, 0);
    initCmd[0] = 0x03;
    initCmd[1] = 0x20;
    initCmd[2] = 0x01;
    uint8_t xorVal = 0;
    for (int i = 0; i < 6; i++) xorVal ^= static_cast<uint8_t>(initCmd[i]);
    initCmd[6] = static_cast<char>(xorVal);

    m_probePort->write(initCmd);
}

void UsbScaleManager::onProbeReadyRead()
{
    if (!m_probePort) return;

    m_probeBuffer.append(m_probePort->readAll());

    // The scale ALWAYS emits a plain-text weight line —
    // "<millis> Weight: <value>" from sendUsbTextWeight(), which is ungated in
    // firmware. The binary packet below is gated on b_usbweight_enabled, which
    // defaults to false and is only turned on by the 0x20 command we send on
    // probe — and a scale busy serving BLE or WiFi does not act on that command.
    // Accepting the text line lists the scale on all three transports; binary
    // streaming is (re)requested by connectToScale() when USB is actually selected.
    if (m_probeBuffer.contains(" Weight: ")) {
        const QString confirmedPort = m_probingPortInfo.portName();
        info(QStringLiteral("Half Decent Scale found on %1 (text weight stream)")
                .arg(confirmedPort));
        cleanupProbe();
        m_confirmedPortName = confirmedPort;
        setScaleAvailable(true);
        return;
    }

    if (DecentScaleProtocol::indexOfWeightPacket(m_probeBuffer) < 0)
        return;

    const QString confirmedPort = m_probingPortInfo.portName();
    info(QStringLiteral("Half Decent Scale found on %1 (binary weight packet)")
            .arg(confirmedPort));

    cleanupProbe();

    m_confirmedPortName = confirmedPort;
    setScaleAvailable(true);
}

void UsbScaleManager::onProbeTimeout()
{
    if (!m_probePort) return;

    log(QStringLiteral("Probe timeout on %1 (received %2 bytes)")
            .arg(m_probingPortInfo.portName())
            .arg(m_probeBuffer.size()));

    // A byte count alone cannot tell a non-scale from a scale whose framing we
    // fail to parse.
    if (!m_probeBuffer.isEmpty()) {
        const QByteArray head = m_probeBuffer.left(64);
        log(QStringLiteral("Rejected %1 bytes; first %2: %3")
                .arg(m_probeBuffer.size())
                .arg(head.size())
                .arg(QString::fromLatin1(head.toHex(' '))));
    }

    cleanupProbe();
}

void UsbScaleManager::cleanupProbe()
{
    // The one place a desktop probe pass ends, which is what a scan waits on.
    finishScanProbe();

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
