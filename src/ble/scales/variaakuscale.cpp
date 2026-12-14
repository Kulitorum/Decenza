#include "variaakuscale.h"
#include "../protocol/de1characteristics.h"
#include "scalelogging.h"

#define VARIA_LOG(msg)  SCALE_LOG("VariaAkuScale", msg)
#define VARIA_INFO(msg) SCALE_INFO("VariaAkuScale", msg)
#define VARIA_WARN(msg) SCALE_WARN("VariaAkuScale", msg)

VariaAkuScale::VariaAkuScale(ScaleBleTransport* transport, QObject* parent)
    : ScaleDevice(parent)
    , m_transport(transport)
{
    if (m_transport) {
        m_transport->setParent(this);

        connect(m_transport, &ScaleBleTransport::connected,
                this, &VariaAkuScale::onTransportConnected);
        connect(m_transport, &ScaleBleTransport::disconnected,
                this, &VariaAkuScale::onTransportDisconnected);
        connect(m_transport, &ScaleBleTransport::error,
                this, &VariaAkuScale::onTransportError);
        connect(m_transport, &ScaleBleTransport::serviceDiscovered,
                this, &VariaAkuScale::onServiceDiscovered);
        connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
                this, &VariaAkuScale::onServicesDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
                this, &VariaAkuScale::onCharacteristicsDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicChanged,
                this, &VariaAkuScale::onCharacteristicChanged);
    }
}

VariaAkuScale::~VariaAkuScale() {
    m_watchdog.stop();
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
}

void VariaAkuScale::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        VARIA_WARN("connectToDevice called with no transport");
        return;
    }

    m_name = device.name();
    m_serviceFound = false;
    m_characteristicsReady = false;

    VARIA_LOG(QString("Connecting to %1 (%2)")
              .arg(device.name())
              .arg(device.address().toString()));

    m_transport->connectToDevice(device);
}

void VariaAkuScale::onTransportConnected() {
    VARIA_LOG(DECENZA_BLE_MSG_TRANSPORT_CONNECTED);
    m_transport->discoverServices();
}

void VariaAkuScale::onTransportDisconnected() {
    VARIA_LOG(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED);  // ScaleDevice reports the drop
    m_watchdog.stop();
    setConnected(false);
}

void VariaAkuScale::onTransportError(const QString& message) {
    VARIA_WARN(QString("Transport error: %1").arg(message));
    m_watchdog.stop();  // the next weight frame reports connected again
    setConnected(false);
}

void VariaAkuScale::onServiceDiscovered(const QBluetoothUuid& uuid) {
    VARIA_LOG(QString("Service discovered: %1").arg(uuid.toString()));

    if (uuid == Scale::VariaAku::SERVICE) {
        VARIA_LOG("Found Varia service (FFF0)");
        m_serviceFound = true;
    }
}

void VariaAkuScale::onServicesDiscoveryFinished() {
    VARIA_LOG(QString("Service discovery finished, service found: %1").arg(m_serviceFound));

    if (!m_serviceFound) {
        VARIA_WARN(QString("Varia Aku service %1 not found!").arg(Scale::VariaAku::SERVICE.toString()));
        return;
    }

    m_transport->discoverCharacteristics(Scale::VariaAku::SERVICE);
}

void VariaAkuScale::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (serviceUuid != Scale::VariaAku::SERVICE) return;
    if (m_characteristicsReady) {
        VARIA_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }

    VARIA_LOG("Characteristics discovered");

    m_characteristicsReady = true;

    // Delay notification enable by 200ms (matching de1app pattern)
    // The Varia Aku scale needs time to stabilize after service discovery
    VARIA_LOG(DECENZA_BLE_MSG_NOTIFY_SCHEDULED(200));
    QTimer::singleShot(200, this, [this]() {
        // Check if still connected (scale may have disconnected during delay)
        if (!m_transport || !m_characteristicsReady) {
            VARIA_WARN("Transport gone before notification enable!");
            return;
        }

        VARIA_LOG("200ms delay complete, enabling notifications...");

        enableNotifications();
        m_watchdog.start();  // reports connected on the first weight frame
    });
}

void VariaAkuScale::enableNotifications() {
    if (!m_transport || !m_characteristicsReady) {
        VARIA_WARN("enableNotifications() - transport or characteristics not ready!");
        return;
    }

    VARIA_LOG("Enabling notifications on STATUS characteristic");
    m_transport->enableNotifications(Scale::VariaAku::SERVICE, Scale::VariaAku::STATUS);
}

void VariaAkuScale::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value) {
    if (characteristicUuid == Scale::VariaAku::STATUS) {
        // Varia Aku format: header command length payload xor
        // Weight notification: command 0x01, length 0x03, payload w1 w2 w3 xor
        if (value.size() >= 4) {
            const uint8_t* d = reinterpret_cast<const uint8_t*>(value.constData());

            uint8_t command = d[1];
            uint8_t length = d[2];

            // Weight notification
            if (command == 0x01 && length == 0x03 && value.size() >= 7) {
                m_watchdog.feed();

                uint8_t w1 = d[3];
                uint8_t w2 = d[4];
                uint8_t w3 = d[5];

                // Sign is in highest nibble of w1 (0x10 means negative)
                bool isNegative = (w1 & 0x10) != 0;

                // Weight is 3 bytes big-endian in hundredths of gram
                // Strip sign nibble from w1
                uint32_t weightRaw = ((w1 & 0x0F) << 16) | (w2 << 8) | w3;
                double weight = weightRaw / 100.0;

                if (isNegative) {
                    weight = -weight;
                }

                setWeight(weight);
            }
            // Battery notification
            else if (command == 0x85 && length == 0x01 && value.size() >= 5) {
                uint8_t battery = d[3];
                VARIA_LOG(QString("Battery update: %1%").arg(battery));
                setBatteryLevel(battery);
            }
        }
    }
}

void VariaAkuScale::sendCommand(const QByteArray& cmd) {
    if (!m_transport || !m_characteristicsReady) {
        VARIA_WARN("Cannot send command - transport or characteristics not ready");
        return;
    }
    m_transport->writeCharacteristic(Scale::VariaAku::SERVICE, Scale::VariaAku::CMD, cmd);
}

void VariaAkuScale::sendKeepAlive() {
    // No keep-alive needed — notifications stay active without periodic CCCD re-writes.
    // Re-writing the CCCD risks AuthorizationError disconnects.
}

void VariaAkuScale::tare() {
    VARIA_LOG("Sending tare command");
    sendCommand(QByteArray::fromHex("FA82010182"));
}
