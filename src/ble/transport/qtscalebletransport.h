#pragma once

#include "scalebletransport.h"
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QBluetoothDeviceInfo>
#include <QBluetoothAddress>
#include <QMap>
#include <QElapsedTimer>
#include "bleprioritydetector.h"

// QLowEnergyController-based transport (Android, Windows, Linux).
class QtScaleBleTransport : public ScaleBleTransport {
    Q_OBJECT

public:
    explicit QtScaleBleTransport(QObject* parent = nullptr, BleGattQueue* queue = nullptr);
    ~QtScaleBleTransport() override;

    void connectToDevice(const QString& address, const QString& name) override;
    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    void disconnectFromDevice() override;
    void discoverServices() override;
    void discoverCharacteristics(const QBluetoothUuid& serviceUuid) override;
    void enableNotifications(const QBluetoothUuid& serviceUuid,
                            const QBluetoothUuid& characteristicUuid) override;
    void writeCharacteristic(const QBluetoothUuid& serviceUuid,
                            const QBluetoothUuid& characteristicUuid,
                            const QByteArray& data,
                            WriteType writeType = WriteType::WithResponse) override;
    void readCharacteristic(const QBluetoothUuid& serviceUuid,
                           const QBluetoothUuid& characteristicUuid) override;
    bool isConnected() const override;
    bool isConnecting() const override;

protected:
    void setConnectionPriorityManaged(bool managed) override { m_connectionPriorityManaged = managed; }

public slots:
    // Connection-priority detection (#1093/#1176). Correlated against the
    // internal HIGH-request window; ≥ kDe1FaultThreshold faults in-window, or
    // any in-shot scale-feed stall, triggers the skip-HIGH + self-reconnect
    // backoff. No-ops once backed off or when starting at BALANCED.
    void onDe1LinkFault(const QString& kind) override;
    void onScaleFeedStalled(qint64 gapMs) override;
    void onScaleFeedStallConfirmed(qint64 gapMs) override;
    void onScaleFeedResumed(qint64 gapMs) override;
    void setShotActive(bool active) override;

private slots:
    void onControllerConnected();
    void onControllerDisconnected();
    void onControllerError(QLowEnergyController::Error err);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServiceDiscoveryFinished();
    void onServiceStateChanged(QLowEnergyService::ServiceState state);
    void onCharacteristicChanged(const QLowEnergyCharacteristic& c, const QByteArray& value);
    void onCharacteristicRead(const QLowEnergyCharacteristic& c, const QByteArray& value);
    void onCharacteristicWritten(const QLowEnergyCharacteristic& c);
    void onDescriptorWritten(const QLowEnergyDescriptor& d, const QByteArray& value);
    void onServiceError(QLowEnergyService::ServiceError err);

private:
    void log(const QString& message);
    void warn(const QString& message);
    QLowEnergyService* getOrCreateService(const QBluetoothUuid& serviceUuid);
    void connectServiceSignals(QLowEnergyService* service);
    // Disconnect; scale auto-reconnect brings this same transport back, and
    // onControllerConnected() then skips HIGH so the link comes up at BALANCED.
    // `triggerKind` is the stable MCP/diagnostic tag for the latch metadata
    // ("de1-fault-cluster" or "scale-feed-stall").
    void triggerScaleBackoff(const char* reason, const QString& triggerKind);
    // Observe-mode counterpart of triggerScaleBackoff(): records the event on the
    // BLEManager observe ring and takes NO action. `stallSec` < 0 means "not
    // applicable" (e.g. DE1-fault-cluster).
    void logWouldBackoff(const QString& reason, const QString& triggerKind,
                         double stallSec);
    int64_t nowMs();
    // Guards write/read/notify so a periodic write (e.g. a scale heartbeat) after
    // the link dropped isn't handed to a torn-down QLowEnergyController — the bug
    // class of the iOS crashes #1400/#1405.
    bool isLinkReady() const;

    QLowEnergyController* m_controller = nullptr;
    QMap<QBluetoothUuid, QLowEnergyService*> m_services;
    QString m_deviceName;
    // Canonical identity from getDeviceIdentifier() (ble/bledeviceid.h), used for
    // duplicate-connect detection. macOS exposes no MAC either: ask the helper,
    // do not restate the rule.
    QString m_deviceId;
    bool m_connected = false;
    // Gates triggerScaleBackoff(): defer the teardown during a shot (#1176).
    bool m_shotActive = false;

    // False for a non-scale link: priority enforcement and feed-stall detection
    // would destabilize a device that never sends weight.
    bool m_connectionPriorityManaged = true;

    // Lives on this transport, which persists across the backoff-induced
    // reconnect, so the latched skip-HIGH state survives the bounce.
    BlePriorityDetector m_priority;
    QElapsedTimer m_clock;
};
