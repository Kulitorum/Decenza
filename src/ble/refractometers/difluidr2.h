#pragma once

#include "difluidframe.h"
#include "difluidupdatelink.h"
#include "refractometerdevice.h"

#include <QBluetoothDeviceInfo>
#include <QBluetoothUuid>
#include <QByteArray>
#include <QElapsedTimer>
#include <QTimer>

class ScaleBleTransport;

/**
 * Protocol: on service 0x00FF, the encrypted DA DA frames of difluidframe.h on
 * FF01 when the R2 has it, else DF DF (header, func, cmd, datalen, data, additive
 * checksum) on AA01.
 *
 * Emits tdsChanged on every completed measurement, including device-initiated
 * ones (the physical button). The out-of-range sentinel (above MAX_PLAUSIBLE_TDS)
 * is dropped here so it can never be persisted; the sub-3% lower-bound filter and
 * shot gating remain the consumer's.
 */
class DiFluidR2 : public RefractometerDevice {
    Q_OBJECT

public:
    explicit DiFluidR2(ScaleBleTransport* transport, QObject* parent = nullptr);
    ~DiFluidR2() override;

    bool isConnected() const override { return m_connected; }
    double tds() const override { return m_tds; }
    double temperature() const override { return m_temperature; }
    bool isMeasuring() const override { return m_measuring; }
    QString name() const override { return m_name; }
    bool autoTest() const override { return m_autoTest; }
    int batteryLevel() const override { return m_batteryLevel; }
    void setAutoTest(bool enabled) override;
    bool supportsAutoTest() const override { return true; }
    void setDeviceTestCount(int count) override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;
    void disconnectFromDevice() override;
    void requestMeasurement() override;
    DiFluidUpdateLink* difluidUpdateLink() override { return &m_updateLink; }
    void requestAveragedMeasurement(int testCount) override;

    // Device-supported range for the averaged test count (protocolR2.md).
    static constexpr int MIN_TEST_COUNT = 1;
    static constexpr int MAX_TEST_COUNT = 10;

private slots:
    void onTransportConnected();
    void onTransportDisconnected();
    void onTransportError(const QString& message);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServicesDiscoveryFinished();
    void onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);
    void onCharacteristicChanged(const QBluetoothUuid& characteristicUuid, const QByteArray& value);

private:
    // Enables notifications once characteristics are discovered; the GATT queue orders the writes.
    void initLink();
    // The one teardown for every way the link ends: user disconnect, drop, transport error.
    void resetLinkState();
    void handlePacket(const QByteArray& packet);
    void handleEncryptedNotification(const QByteArray& value);
    void handleEncryptedMessage(const DiFluidFrame::Message& message);
    void handleEncryptedResult(const QByteArray& payload);
    void requestHeartbeat();
    // FF01 when the device has it: the R2 reports runs on the channel that last spoke
    // to it, so once FF01 is in use every command goes there.
    bool sendEncrypted(const DiFluidFrame::Command& command, const QByteArray& payload = {},
                       quint8 keyLevel = DiFluidFrame::KEY_LEVEL);
    void applyAutoTestEcho(bool enabled);
    // Writes Decenza's Auto Test setting only once the R2's own value is known and differs.
    void applyWantedAutoTest();
    // One already-delimited, checksum-valid frame (header, func, cmd, dataLen, its
    // declared data bytes, checksum — exactly). Split from handlePacket() because one
    // BLE delivery can hold more than one frame back-to-back.
    void processFrame(const QByteArray& frame);
    // The serial arrives as SERIAL_PART_COUNT packets, in any order: a part index in
    // Data0, then SERIAL_PART_BYTES bytes.
    void handleSerialNumberPart(const QByteArray& data);
    // Pack 2 (single test) and pack 3 (average) share this so every consumer-bound TDS
    // passes the same out-of-range gate. An averaged run emits a converging average once
    // per test, so those deliveries are non-`terminal`; only the device's terminal status
    // ends the run.
    void emitTdsResult(quint16 tdsRaw, bool isAverage, bool terminal);
    void beginDeviceRun();
    // Safe to call when no run is outstanding.
    void finishMeasurement(bool complete);
    // "The device just spoke" — the single chokepoint for restarting the liveness
    // watchdog, and therefore the only place the absolute run ceiling can be
    // enforced. Returns false if the run was abandoned, so callers stop processing.
    [[nodiscard]] bool noteDeviceProgress();
    // RI (Data3-6 of pack 2/3) is the device's ground-truth optical reading and the
    // cross-check for whether the concentration field is coffee TDS or raw Brix.
    void logRefractiveIndex(const QByteArray& packet, quint8 dataLen);
    bool validateChecksum(const QByteArray& packet) const;
    void sendCommand(const QByteArray& cmd);

#ifdef DECENZA_TESTING
    friend class tst_DiFluidR2;
#endif

    ScaleBleTransport* m_transport = nullptr;
    QString m_name = "DiFluid R2";
    QString m_deviceModel;  // From DEVICE_PROPS or Get-Device-Model; "DFT-R102" == genuine R2 Extract
    // Tells a genuine R2 Extract from a Brix-reporting variant, where the model string
    // alone has proven insufficient. Empty until every part arrives.
    static constexpr int SERIAL_PART_COUNT = 3;
    static constexpr int SERIAL_PART_BYTES = 5;
    QString m_serialNumber;
    QByteArray m_serialParts;
    quint8 m_serialPartsSeen = 0;  // bit N set once part N has arrived
    bool m_connected = false;
    // Unlike m_connected, not cleared by a transport error, so the disconnect that
    // follows is labelled right.
    bool m_linkReachedReady = false;
    bool m_serviceFound = false;
    bool m_characteristicsReady = false;
    double m_tds = 0.0;
    double m_temperature = 0.0;
    bool m_measuring = false;
    int m_batteryLevel = -1;
    bool m_encrypted = false;  // this R2 exposes FF01
    DiFluidFrame::Channel m_ff01;
    // Ready only on FF01: the DF DF channel has no update registers.
    DiFluidUpdateLink m_updateLink;
    // Mirrors the device's own Auto Test setting, read back from it on connect and
    // after every write. Never assumed — if the query goes unanswered this stays
    // false, which matches the device's factory default and errs toward "off".
    bool m_autoTest = false;
    // What we last asked the device for, -1 if we have not asked. Without it a
    // dropped Auto Test write is indistinguishable from a device that is simply
    // off: Settings says On, the echo says off, and the log reads as normal.
    int m_autoTestRequested = -1;
    bool m_autoTestKnown = false;
    int m_autoTestWanted = -1;  // Decenza's setting, -1 until main.cpp applies it
    QTimer m_measurementTimer;
    // Absolute ceiling on a run, alongside the liveness watchdog. A loop test on a
    // prism that never settles emits progress every ~3s, restarting the watchdog
    // forever, and PostShotReviewPage disables Read TDS while measuring. Generous: a
    // measured 3-test averaged run took 22s.
    static constexpr int MAX_RUN_MS = 180000;
    // A member so a test can exercise the ceiling without waiting three minutes.
    int m_maxRunMs = MAX_RUN_MS;
    QElapsedTimer m_runElapsed;
    // Whether the run in flight has delivered a usable reading. A run whose every
    // result was rejected mid-run would otherwise end reporting success.
    bool m_runDeliveredReading = false;
    // Whether a run is actually under way. Distinct from m_measuring, which is a
    // REQUEST-side flag and stays false for device-initiated runs (Auto Test, the
    // physical button) — those need the empty-run check just as much.
    bool m_runInFlight = false;
};
