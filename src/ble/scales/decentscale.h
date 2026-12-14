#pragma once

#include "../scaledevice.h"
#include "../transport/scalebletransport.h"
#include "core/logcollapse.h"
#include <QTimer>

class DecentScale : public ScaleDevice {
    Q_OBJECT

public:
    explicit DecentScale(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~DecentScale() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    QString name() const override { return m_name; }
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::DecentScale); }
    QString firmwareVersion() const override { return m_firmwareVersion; }
    bool firmwareVersionIsLedPacked() const override { return true; }

public slots:
    void tare() override;
    void sendKeepAlive() override;
    bool supportsTimer() const override { return true; }
    void startTimer() override;
    void stopTimer() override;
    void resetTimer() override;
    void sleep() override;
    void wake() override;
    void disableLcd() override;
    void startFirmwareUpdate(const QString& targetVersion) override;
private slots:
    void onTransportConnected();
    void onTransportDisconnected();
    void onTransportError(const QString& message);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServicesDiscoveryFinished();
    void onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);
    void onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value);

private:
#ifdef DECENZA_TESTING
    friend class tst_ScaleProtocol;
#endif
    bool parseWeightData(const QByteArray& data);
    // See scaleFrameShapeLine() for the once-per-shape, capped policy.
    void logFrameShapeOnce(const QString& shape, const QByteArray& data);
    void sendCommand(const QByteArray& command);
    void sendHeartbeat();
    void enableWeightNotifications(const QString& reason);
    void startHeartbeat();
    void stopHeartbeat();
    void startWatchdog();
    // Fallback arm for an enable that fails or is dropped before it reaches
    // the radio, which onNotificationsIssued() can never see.
    void armWatchdogIfEnableNeverIssues();
    // Times the watchdog from when the weight-notify enable reaches the radio.
    void onNotificationsIssued(const QBluetoothUuid& characteristicUuid);
    void stopWatchdog();
    void tickleWatchdog();
    void onWatchdogFired();

    // de1app watchdog constants
    static constexpr int kWatchdogFirstTimeoutMs = 1000;   // Until the first update
    static constexpr int kWatchdogTickleTimeoutMs = 2000;   // After each update
    static constexpr int kWatchdogMaxRetries = 10;          // Notification re-enables
    // ScaleBleTransport::OPERATION_TIMEOUT_MS (5 s) plus margin: past this, an
    // un-issued enable is abandoned or wedged, never merely queued.
    static constexpr int kEnableIssueBudgetMs = 8000;
    static constexpr int kChecksumFailureThreshold = 5;     // Disable checksum on the Nth consecutive failure (Nth packet is accepted)
    // The BT scale reports battery only in the LED-response packet, its reply
    // to display-on, so every Nth 1 s heartbeat tick re-sends display-on:
    // ~4 minutes, mid of the requested 3-5 min range. Pauses while asleep, and
    // gated on m_lcdOn so disableLcd() (DE1 sleep + keepScaleOn=true) isn't
    // relit every ~4 min (#1279).
    static constexpr int kBatteryPollHeartbeatTicks = 240;

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "Decent Scale";
    bool m_serviceFound = false;
    bool m_characteristicsReady = false;
    bool m_watchdogUpdatesSeen = false;
    int m_watchdogRetries = 0;
    int m_consecutiveChecksumFailures = 0;
    bool m_checksumDisabled = false;
    // From LED-response bytes [5-6] (cmd=0x0A, header=0x03), per connect.
    QString m_firmwareVersion;
    // d[4] of the same packet, per connect; -1 = not yet captured.
    int m_lastBatteryByte = -1;
    int m_ticksSinceBatteryPoll = 0;
    QTimer* m_heartbeatTimer = nullptr;
    // A wake sequence has requested its weight-notify enable and is waiting for
    // it to reach the radio before the watchdog starts counting.
    bool m_watchdogArmPending = false;
    QTimer* m_watchdogTimer = nullptr;
    // See kBatteryPollHeartbeatTicks.
    bool m_lcdOn = true;

    // The battery poll's log line, byte-identical every ~4 min (342 in one
    // submitted log); the battery VALUE has its own line. EPISODIC: flushed in
    // onTransportDisconnected(), or the tally would date this connection's
    // polls to the next one.
    LogCollapse m_pollLog{LogCollapse::kChangesOnly};

    // Frame shapes the parser did not decode. EPISODIC, and keyed by shapes the
    // driver does not enumerate, so onTransportDisconnected() ends the run with
    // flushAll() (logcollapse.h).
    LogCollapse m_frameShapeLog{LogCollapse::kChangesOnly};
};
