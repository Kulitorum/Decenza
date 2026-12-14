#pragma once

#include "../scaledevice.h"
#include "../transport/scalebletransport.h"
#include "weightfeedwatchdog.h"

#include <QSet>

class TimemoreScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit TimemoreScale(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~TimemoreScale() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return m_name; }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::Timemore); }

public slots:
    void tare() override;
    bool supportsTimer() const override { return true; }
    void startTimer() override;
    void stopTimer() override;
    void resetTimer() override;
    void sendKeepAlive() override;

private slots:
    void onTransportConnected();
    void onTransportDisconnected();
    void onTransportError(const QString& message);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServicesDiscoveryFinished();
    void onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);
    void onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value);
    void onNotificationsIssued(const QBluetoothUuid& characteristicUuid);

private:
    void sendCommand(const QByteArray& cmd);
    void handleFrame(const QByteArray& frame);
    void enableNotifications();
    void resetLinkState();

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "Timemore";
    bool m_serviceFound = false;
    bool m_characteristicsReady = false;
    bool m_watchdogArmPending = false;  // until the first notification enable is issued
    QByteArray m_buffer;  // bytes of a frame still arriving
    bool m_unitIsOunces = false;  // set by the scale's unit button; weights are dropped until grams returns
    bool m_badBatteryLogged = false;
    bool m_resyncBeforeFrameLogged = false;
    bool m_resyncAfterFrameLogged = false;
    QSet<quint16> m_seenFrameKinds;  // opcode << 8 | cmd

    WeightFeedWatchdog m_watchdog{*this, QStringLiteral("BLE TimemoreScale"), 10,
                                  [this] { enableNotifications(); },
                                  [this](bool connected) { setConnected(connected); }};
};
