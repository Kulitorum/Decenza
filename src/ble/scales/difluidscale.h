#pragma once

#include "../scaledevice.h"
#include "../transport/scalebletransport.h"

#include <QBluetoothUuid>
#include <QStringList>

class DifluidScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit DifluidScale(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~DifluidScale() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return m_name; }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::Difluid); }

public slots:
    void tare() override;
    bool supportsTimer() const override { return true; }
    void startTimer() override;
    void stopTimer() override;
    void resetTimer() override;
    bool hasIndependentTimerReset() const override { return false; }  // Same bytes as startTimer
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
    // So a dropped connection cannot leave sendCommand's guards passing against a
    // torn-down transport.
    void resetLinkState();
    void enableNotifications();
    void setToGrams();

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "Difluid";
    // 0x00EE on the original Microbalance, 0x00DD on the Ti. Null until discovery
    // finds one, so it doubles as the "service found" flag.
    QBluetoothUuid m_serviceUuid;
    // So a "not a DiFluid" failure can say what the device did advertise.
    QStringList m_discoveredServices;
    bool m_characteristicsReady = false;
};
