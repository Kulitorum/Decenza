#pragma once

#include "../scaledevice.h"
#include "../transport/scalebletransport.h"
#include "weightfeedwatchdog.h"

class VariaAkuScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit VariaAkuScale(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~VariaAkuScale() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return m_name; }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::VariaAku); }

public slots:
    void tare() override;
    void sendKeepAlive() override;

private slots:
    void onTransportConnected();
    void onTransportDisconnected();
    void onTransportError(const QString& message);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServicesDiscoveryFinished();
    void onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);
    void onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value);

private:
    void sendCommand(const QByteArray& cmd);
    void enableNotifications();

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "Varia Aku";
    bool m_serviceFound = false;
    bool m_characteristicsReady = false;

    WeightFeedWatchdog m_watchdog{*this, QStringLiteral("BLE VariaAkuScale"), 10,
                                  [this] { enableNotifications(); },
                                  [this](bool connected) { setConnected(connected); }};
};
