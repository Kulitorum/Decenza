#pragma once

#include "../scaledevice.h"
#include "../transport/scalebletransport.h"
#include "weightfeedwatchdog.h"

class AtomheartEclairScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit AtomheartEclairScale(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~AtomheartEclairScale() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return m_name; }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::AtomheartEclair); }

public slots:
    void tare() override;
    bool supportsTimer() const override { return true; }
    void startTimer() override;
    void stopTimer() override;
    void resetTimer() override;
    // de1app PR #349 gives the Eclair a dedicated timer-reset opcode (0x52) distinct from
    // tare, so the base class default (true) applies — reset/start can be split across the
    // preheating phase.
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
    bool validateXor(const QByteArray& data);
    void enableNotifications();

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "Atomheart Eclair";
    bool m_serviceFound = false;
    bool m_characteristicsReady = false;

    // Five retries, not ten: each re-enable rewrites the CCCD, which the Eclair is
    // sensitive to (see sendKeepAlive).
    WeightFeedWatchdog m_watchdog{*this, QStringLiteral("BLE AtomheartEclairScale"), 5,
                                  [this] { enableNotifications(); },
                                  [this](bool connected) { setConnected(connected); }};
};
