#include "difluidrs.h"

#include "../bledeviceid.h"
#include "../protocol/de1characteristics.h"
#include "../transport/scalebletransport.h"
#include "difluidframe.h"
#include "refractometerlogging.h"

#include <cmath>

#define RS_LOG(msg)  REFRACTOMETER_LOG("DiFluidRS", msg)
#define RS_INFO(msg) REFRACTOMETER_INFO("DiFluidRS", msg)
#define RS_WARN(msg) REFRACTOMETER_WARN("DiFluidRS", msg)

DiFluidRS::DiFluidRS(ScaleBleTransport* transport, QObject* parent)
    : RefractometerDevice(parent)
    , m_transport(transport)
    , m_channel(DiFluidFrame::RS_CIPHER, Refractometer::DiFluidRS::SERVICE,
                Refractometer::DiFluidRS::CHARACTERISTIC)
    , m_updateLink(&m_channel,
                   [this](const DiFluidFrame::Command& c, const QByteArray& p, quint8 level) {
                       return send(c, p, level);
                   }, this)
{
    // No reply to the device-info query means the link cannot be used; there is no
    // event to wait on instead, so this is a timeout, not a guard. It starts when the
    // query's write is acknowledged: queued behind another device's discovery, the
    // query can wait longer than this before it reaches the radio.
    m_identityTimer.setSingleShot(true);
    m_identityTimer.setInterval(5000);
    connect(&m_identityTimer, &QTimer::timeout, this, [this]() {
        if (m_phase != Phase::AwaitingIdentity) return;
        failConnect(QStringLiteral("no device-info reply within %1 ms")
                        .arg(m_identityTimer.interval()));
    });

    m_measurementTimer.setSingleShot(true);
    // The RS sends nothing until the sample's temperature settles, 30-40 s for a hot one.
    // An R2 reports progress meanwhile, so its limit can be shorter.
    m_measurementTimer.setInterval(60000);
    connect(&m_measurementTimer, &QTimer::timeout, this, [this]() {
        if (!m_measuring) return;
        RS_WARN(QString("Measurement timeout — no result from the RS for %1 ms")
                    .arg(m_measurementTimer.interval()));
        emit errorOccurred(NO_RESPONSE_ERROR);
        finishMeasurement();
    });

    if (!m_transport) return;
    m_transport->setParent(this);
    connect(m_transport, &ScaleBleTransport::connected, this, &DiFluidRS::onTransportConnected);
    connect(m_transport, &ScaleBleTransport::disconnected, this, &DiFluidRS::onTransportDisconnected);
    connect(m_transport, &ScaleBleTransport::error, this, &DiFluidRS::onTransportError);
    connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
            this, &DiFluidRS::onServicesDiscoveryFinished);
    connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
            this, &DiFluidRS::onCharacteristicsDiscoveryFinished);
    connect(m_transport, &ScaleBleTransport::notificationsEnabled,
            this, &DiFluidRS::onNotificationsEnabled);
    connect(m_transport, &ScaleBleTransport::characteristicChanged,
            this, &DiFluidRS::onCharacteristicChanged);
    connect(m_transport, &ScaleBleTransport::characteristicWritten, this, [this](const QBluetoothUuid& uuid) {
        if (uuid == Refractometer::DiFluidRS::CHARACTERISTIC && m_phase == Phase::AwaitingIdentity
            && !m_identityTimer.isActive())
            m_identityTimer.start();
    });
    connect(m_transport, &ScaleBleTransport::gattOperationFailed, this, [this](const QBluetoothUuid& key) {
        abandonSetup(QStringLiteral("GATT operation on %1 failed").arg(key.toString()));
    });
}

DiFluidRS::~DiFluidRS() {
    if (m_transport) m_transport->disconnectFromDevice();
}

void DiFluidRS::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        RS_WARN("connectToDevice called with no transport");
        return;
    }
    const QString newName = device.name();
    const bool nameChange = (newName != m_name);
    m_name = newName;
    m_phase = Phase::Disconnected;
    m_linkReachedReady = false;
    if (nameChange) emit nameChanged();
    RS_LOG(QString("Connecting to %1 (%2)").arg(m_name, getDeviceIdentifier(device)));
    m_transport->connectToDevice(device);
}

void DiFluidRS::disconnectFromDevice() {
    if (m_transport) m_transport->disconnectFromDevice();
    resetLinkState();
}

void DiFluidRS::resetLinkState() {
    m_identityTimer.stop();
    m_measurementTimer.stop();
    m_channel.clear();
    m_updateLink.setNotReady();
    const bool wasReady = (m_phase == Phase::Ready);
    const bool wasMeasuring = m_measuring;
    m_phase = Phase::Disconnected;
    m_measuring = false;
    if (wasReady) emit connectedChanged();
    if (wasMeasuring) emit measuringChanged();
}

void DiFluidRS::failConnect(const QString& reason) {
    RS_WARN(QString("Connect failed: %1 — disconnecting").arg(reason));
    emit connectFailed("The DiFluid RS did not answer as expected. Its firmware may be "
                       "unsupported; switch it off and on, then try again.");
    disconnectFromDevice();
}

void DiFluidRS::requestMeasurement() {
    if (m_measuring) return;
    if (m_phase != Phase::Ready) {
        RS_WARN("Cannot read — not connected");
        return;
    }
    m_measuring = true;
    emit measuringChanged();
    RS_LOG("Requesting single measurement");
    send(DiFluidFrame::MEAS_SINGLE);
    m_measurementTimer.start();
}

// === Transport callbacks ===

void DiFluidRS::onTransportConnected() {
    RS_LOG(DECENZA_BLE_MSG_TRANSPORT_CONNECTED
           + QStringLiteral(" (instance=%1)")
                 .arg(QString::number(reinterpret_cast<quintptr>(this), 16)));
    m_phase = Phase::ServiceDiscovery;
    m_linkReachedReady = false;
    m_transport->discoverServices();
}

void DiFluidRS::onTransportDisconnected() {
    RS_INFO(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED
            + DECENZA_BLE_MSG_INCOMPLETE_SUFFIX(m_linkReachedReady));
    resetLinkState();
}

void DiFluidRS::onTransportError(const QString& message) {
    RS_WARN(QString("Transport error: %1%2")
                .arg(message, DECENZA_BLE_MSG_INCOMPLETE_SUFFIX(m_linkReachedReady)));
    // A failed write need not drop the link, and an RS still linked does not
    // advertise, so the next scan could not find it: end the link in any phase.
    if (m_measuring) emit errorOccurred(QString::fromLatin1(NO_RESPONSE_ERROR));
    if (m_transport) m_transport->disconnectFromDevice();
    resetLinkState();
}

// A failed setup operation need not drop the link, and nothing else would end it:
// disconnect so the next scan can retry. No dialog, since a radio error says nothing
// about the RS's firmware.
void DiFluidRS::abandonSetup(const QString& reason) {
    if (m_phase != Phase::ServiceDiscovery && m_phase != Phase::AwaitingIdentity) return;
    RS_WARN(QString("Setup failed: %1 — disconnecting").arg(reason));
    if (m_transport) m_transport->disconnectFromDevice();
    resetLinkState();
}

void DiFluidRS::onServicesDiscoveryFinished() {
    if (!m_transport || !m_transport->isConnected()) return;
    m_transport->discoverCharacteristics(Refractometer::DiFluidRS::SERVICE);
}

void DiFluidRS::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (serviceUuid != Refractometer::DiFluidRS::SERVICE) return;
    if (m_phase != Phase::ServiceDiscovery) {
        RS_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }
    RS_LOG("Characteristics discovered, enabling notifications on FF01");
    m_transport->enableNotifications(Refractometer::DiFluidRS::SERVICE,
                                     Refractometer::DiFluidRS::CHARACTERISTIC);
}

// The first write follows the CCCD write: the Qt transport queues it behind that
// write, and CoreBluetooth reports this only after the device acknowledged it.
void DiFluidRS::onNotificationsEnabled(const QBluetoothUuid& characteristicUuid) {
    if (characteristicUuid != Refractometer::DiFluidRS::CHARACTERISTIC
        || m_phase != Phase::ServiceDiscovery)
        return;
    m_phase = Phase::AwaitingIdentity;
    RS_LOG("Notifications enabled, querying device info");
    send(DiFluidFrame::DEVICE_PROPS);
}

void DiFluidRS::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid,
                                        const QByteArray& value) {
    if (characteristicUuid != Refractometer::DiFluidRS::CHARACTERISTIC) return;
    handleNotification(value);
}

// === Frames ===

void DiFluidRS::handleNotification(const QByteArray& value) {
    QStringList problems;
    const QList<DiFluidFrame::Message> messages = m_channel.receive(value, &problems);
    for (const QString& problem : problems) RS_WARN(problem);
    for (const DiFluidFrame::Message& message : messages) handleMessage(message);
}

void DiFluidRS::handleMessage(const DiFluidFrame::Message& message) {
    if (DiFluidUpdateLink::isUpdateReply(message)) {
        m_updateLink.deliver(message);
        return;
    }
    RS_LOG(QString("Frame func=%1 reg=%2 payload=%3")
               .arg(message.func).arg(message.reg)
               .arg(QString(message.payload.toHex(' '))));
    if (message.addr != DiFluidFrame::ADDR_RESPONSE) {
        RS_LOG("Ignoring a frame not addressed to the app");
        return;
    }
    if (message.is(DiFluidFrame::DEVICE_PROPS)) {
        handleDeviceProps(message);
    } else if (message.is(DiFluidFrame::MEAS_SINGLE)
               || message.is(DiFluidFrame::MEAS_AVG)) {
        handleMeasurement(message);
    } else if (message.is(DiFluidFrame::POWEROFF_TIME)) {
        const int echoed = message.payload.isEmpty() ? -1 : quint8(message.payload[0]);
        if (echoed == DiFluidFrame::POWEROFF_3_MIN)
            RS_INFO("Auto power-off set to 3 minutes");
        else
            RS_WARN(QString("Auto power-off write did not take: asked for %1, device reports %2")
                        .arg(DiFluidFrame::POWEROFF_3_MIN).arg(echoed));
    } else if (message.is(DiFluidFrame::BATTERY_STATUS)) {
        const auto battery = DiFluidFrame::parseBatteryStatus(message.payload);
        if (!battery) {
            RS_WARN(QString("Battery reply unreadable (%1 bytes, or over 100%%): %2")
                        .arg(message.payload.size()).arg(QString(message.payload.toHex(' '))));
            return;
        }
        RS_INFO(QString("Battery %1% (%2 mV%3)")
                    .arg(battery->percent).arg(battery->millivolts)
                    .arg(battery->charging ? QStringLiteral(", charging") : QString()));
        m_batteryLevel = battery->percent;
        m_batteryCharging = battery->charging;
        emit batteryChanged();
    }
}

void DiFluidRS::handleDeviceProps(const DiFluidFrame::Message& message) {
    if (m_phase != Phase::AwaitingIdentity) return;
    const auto props = DiFluidFrame::parseDeviceProps(message.payload);
    if (!props) {
        failConnect(QStringLiteral("device-info reply too short (%1 bytes)")
                        .arg(message.payload.size()));
        return;
    }
    m_identityTimer.stop();
    m_phase = Phase::Ready;
    m_linkReachedReady = true;
    RS_INFO(QString("Connected and ready for measurements (serial %1, model %2, firmware %3)")
                .arg(props->serial, props->model, props->firmware));
    emit connectedChanged();
    m_updateLink.setReady(QString::fromLatin1(DiFluidFrame::RS_PRODUCT_CODE), props->firmware);

    send(DiFluidFrame::BATTERY_STATUS);
    // Disconnecting turns an R2 off; the RS stays on until its own timer runs out, and
    // has no off command. So every connect sets the shortest timer it offers.
    send(DiFluidFrame::POWEROFF_TIME, QByteArray(1, char(DiFluidFrame::POWEROFF_3_MIN)));
}

void DiFluidRS::handleMeasurement(const DiFluidFrame::Message& message) {
    if (m_phase != Phase::Ready) return;
    const auto result = DiFluidFrame::parseMeasResult(message.payload);
    if (!result) {
        RS_WARN(QString("Measurement result too short (%1 bytes): %2")
                    .arg(message.payload.size()).arg(QString(message.payload.toHex(' '))));
        return;
    }
    if (result->failed()) {
        const QStringList reasons = DiFluidFrame::errorReasons(result->errorFlags);
        RS_WARN(QString("Measurement failed: error code %1, flags 0x%2%3")
                    .arg(result->errorCode).arg(result->errorFlags, 0, 16)
                    .arg(reasons.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(reasons.join(", "))));
        emit errorOccurred(reasons.isEmpty()
            ? QStringLiteral("The RS could not take a reading. Check the sample covers the "
                             "prism, then try again.")
            : reasons.join(QStringLiteral("; ")));
        finishMeasurement();
        return;
    }

    const double tds = std::round(double(result->brix) * 100.0) / 100.0;
    if (!std::isfinite(tds) || tds > MAX_PLAUSIBLE_TDS || tds < -MAX_PLAUSIBLE_TDS) {
        RS_WARN(QString("TDS out of range: %1 — ignoring").arg(result->brix));
        emit errorOccurred("RS reported an out-of-range value");
        finishMeasurement();
        return;
    }

    if (std::isfinite(result->temperatureC)) {
        m_temperature = result->temperatureC;
        emit temperatureChanged(m_temperature);
    }
    m_tds = tds;
    RS_INFO(QString("Measurement %1 %TDS at %2 °C (RI %3)")
                .arg(m_tds, 0, 'f', 2)
                .arg(double(result->temperatureC), 0, 'f', 1)
                .arg(double(result->refraction), 0, 'f', 5));
    emit tdsChanged(m_tds);
    emit measurementComplete();
    finishMeasurement();
}

void DiFluidRS::finishMeasurement() {
    m_measurementTimer.stop();
    if (m_measuring) {
        m_measuring = false;
        emit measuringChanged();
    }
}

bool DiFluidRS::send(const DiFluidFrame::Command& command, const QByteArray& payload, quint8 keyLevel) {
    if (!m_transport || m_phase == Phase::Disconnected) {
        RS_WARN(QString("Dropping command func=%1 reg=%2 — not connected")
                    .arg(command.func).arg(command.reg));
        return false;
    }
    bool sent = false;
    const QString line = m_channel.sendAtLevel(*m_transport, command, payload, keyLevel, &sent);
    if (sent) RS_LOG(line);
    else RS_WARN(line);
    return sent;
}
