#pragma once

#include "difluidframe.h"
#include "difluidupdatelink.h"
#include "refractometerdevice.h"

#include <QBluetoothDeviceInfo>
#include <QBluetoothUuid>
#include <QByteArray>
#include <QTimer>

class ScaleBleTransport;

/**
 * DiFluidRS — BLE driver for the DiFluid RS Extract (DFT-RS01) refractometer.
 *
 * Encrypted protocol on service 0x00FA, characteristic FF01; the codec is
 * difluidframe.h. The link is reported connected only once a device-info
 * reply has decrypted and verified, so a firmware with a different key fails
 * at connect instead of producing readings.
 *
 * Every measurement result is emitted, including ones the device's own button
 * starts. TDS outside ±MAX_PLAUSIBLE_TDS is dropped here; the lower-bound filter
 * and shot gating remain the consumer's.
 */
class DiFluidRS : public RefractometerDevice {
    Q_OBJECT

public:
    explicit DiFluidRS(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~DiFluidRS() override;

    bool isConnected() const override { return m_phase == Phase::Ready; }
    double tds() const override { return m_tds; }
    double temperature() const override { return m_temperature; }
    bool isMeasuring() const override { return m_measuring; }
    QString name() const override { return m_name; }
    int batteryLevel() const override { return m_batteryLevel; }
    bool batteryCharging() const override { return m_batteryCharging; }

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    void disconnectFromDevice() override;
    void requestMeasurement() override;
    DiFluidUpdateLink* difluidUpdateLink() override { return &m_updateLink; }

private slots:
    void onTransportConnected();
    void onTransportDisconnected();
    void onTransportError(const QString& message);
    void onServicesDiscoveryFinished();
    void onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);
    void onNotificationsEnabled(const QBluetoothUuid& characteristicUuid);
    void onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value);

private:
    enum class Phase {
        Disconnected,
        ServiceDiscovery,
        AwaitingIdentity,  // notifications on, device-info query sent
        Ready,
    };

    void handleNotification(const QByteArray& value);
    void handleMessage(const DiFluidFrame::Message& message);
    void handleDeviceProps(const DiFluidFrame::Message& message);
    void handleMeasurement(const DiFluidFrame::Message& message);
    void finishMeasurement();
    void failConnect(const QString& reason);
    void abandonSetup(const QString& reason);
    void resetLinkState();
    bool send(const DiFluidFrame::Command& command, const QByteArray& payload = {},
              quint8 keyLevel = DiFluidFrame::KEY_LEVEL);

#ifdef DECENZA_TESTING
    friend class tst_DiFluidR2;
#endif

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = QStringLiteral("DiFluid RS");
    Phase m_phase = Phase::Disconnected;
    // Survives resetLinkState() so the disconnect after a transport error is labelled right.
    bool m_linkReachedReady = false;
    double m_tds = 0.0;
    double m_temperature = 0.0;
    bool m_measuring = false;
    int m_batteryLevel = -1;
    bool m_batteryCharging = false;
    DiFluidFrame::Channel m_channel;
    DiFluidUpdateLink m_updateLink;
    QTimer m_identityTimer;
    QTimer m_measurementTimer;
};
