#pragma once

#include "../blegattqueue.h"

#include <QObject>
#include <QBluetoothUuid>
#include <QBluetoothDeviceInfo>
#include <QBluetoothAddress>
#include <QByteArray>
#include <QString>
#include <QTimer>

#include <functional>

/**
 * Abstract BLE transport for scales: QtScaleBleTransport (QLowEnergyController,
 * Android/desktop) or CoreBluetoothScaleBleTransport (iOS, macOS). Protocol
 * parsing stays in each scale class.
 */
class ScaleBleTransport : public QObject {
    Q_OBJECT

public:
    // Values must match Android BluetoothGattCharacteristic constants.
    enum class WriteType {
        WithResponse = 2,    // WRITE_TYPE_DEFAULT
        WithoutResponse = 1  // WRITE_TYPE_NO_RESPONSE
    };

    // `queue` defaults to the process-wide GATT queue; tests inject their own.
    explicit ScaleBleTransport(QObject* parent = nullptr, BleGattQueue* queue = nullptr);
    ~ScaleBleTransport() override;

    // Android/desktop. Emits connected() on success, error() on failure.
    virtual void connectToDevice(const QString& address, const QString& name) = 0;

    // iOS needs the full device info; the default falls back to the address.
    virtual void connectToDevice(const QBluetoothDeviceInfo& device) {
        connectToDevice(device.address().toString(), device.name());
    }

    // Qt tears down synchronously without emitting disconnected(). Native
    // transports may finish later; isDisconnecting() covers that interval.
    virtual void disconnectFromDevice() = 0;
    virtual bool isDisconnecting() const { return false; }

    /**
     * Stop tracking the last target, so a later adapter power-cycle does not
     * reconnect to it. Only for "forget this device": a routine disconnect
     * (retry ladders, timeouts) must keep the target so a saved device
     * reconnects after Bluetooth toggles off and on. Only
     * CoreBluetoothScaleBleTransport tracks a target.
     */
    virtual void forgetTarget() {}

    // Emits serviceDiscovered() per service, then servicesDiscoveryFinished().
    virtual void discoverServices() = 0;

    virtual void discoverCharacteristics(const QBluetoothUuid& serviceUuid) = 0;

    // Qt: writeDescriptor(CCCD, 0x0100), which fails on some scales.
    // Native Android: setCharacteristicNotification + CCCD write (more robust).
    virtual void enableNotifications(const QBluetoothUuid& serviceUuid,
                                     const QBluetoothUuid& characteristicUuid) = 0;

    // IPS (older Acaia/Lunar) requires WithoutResponse; Pyxis (Lunar 2021)
    // requires WithResponse.
    virtual void writeCharacteristic(const QBluetoothUuid& serviceUuid,
                                     const QBluetoothUuid& characteristicUuid,
                                     const QByteArray& data,
                                     WriteType writeType = WriteType::WithResponse) = 0;

    // Result arrives via characteristicRead().
    virtual void readCharacteristic(const QBluetoothUuid& serviceUuid,
                                    const QBluetoothUuid& characteristicUuid) = 0;

    virtual bool isConnected() const = 0;

    /**
     * True while a connect attempt is unresolved (controller in Connecting).
     * A connect held there occupies the platform's connection slot, so every
     * retry is rejected as a duplicate while isConnected() reports false; a
     * teardown gated on isConnected() alone never fires for that case.
     */
    virtual bool isConnecting() const { return false; }

    // What this link serves: picks the log marker and GATT queue label, and only a
    // scale's link runs the connection-priority + feed-stall machinery. A
    // refractometer forced to CONNECTION_PRIORITY_HIGH is a third HIGH link, and the
    // platform GATT scheduler tears it down mid-discovery. Set before connecting.
    enum class LinkRole { Scale, Refractometer, Portal };
    void setLinkRole(LinkRole role)
    {
        m_linkRole = role;
        setConnectionPriorityManaged(role == LinkRole::Scale);
    }

public slots:
    /**
     * Detection inputs wired in main.cpp from DE1Device and WeightProcessor.
     * QtScaleBleTransport correlates them against its own
     * HIGH-request window and triggers the skip-HIGH + self-reconnect backoff.
     */
    virtual void onDe1LinkFault(const QString& kind) { Q_UNUSED(kind); }
    // SUSPECTED stall (gap > kScaleStaleMs). `gapMs` = silence at detection.
    // Diagnostic only; the latch trigger is onScaleFeedStallConfirmed.
    virtual void onScaleFeedStalled(qint64 gapMs) { Q_UNUSED(gapMs); }
    // CONFIRMED stall: persisted past kScaleStallConfirmMs with no recovery.
    // Enforce latches on this; observe records it as "would back off".
    virtual void onScaleFeedStallConfirmed(qint64 gapMs) { Q_UNUSED(gapMs); }
    // `gapMs` is the silent duration.
    virtual void onScaleFeedResumed(qint64 gapMs) { Q_UNUSED(gapMs); }
    // Espresso-cycle bracket (#1176): true from EspressoPreheating through shot
    // end. A backoff during a shot only latches, applying at the next natural
    // reconnect instead of bouncing the scale mid-shot.
    virtual void setShotActive(bool active) { Q_UNUSED(active); }

signals:
    void connected();

    void disconnected();

    void serviceDiscovered(const QBluetoothUuid& serviceUuid);

    void servicesDiscoveryFinished();

    // `properties` is a bitmask of QLowEnergyCharacteristic::PropertyType.
    void characteristicDiscovered(const QBluetoothUuid& serviceUuid,
                                  const QBluetoothUuid& characteristicUuid,
                                  int properties);

    void characteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid);

    void characteristicChanged(const QBluetoothUuid& characteristicUuid,
                               const QByteArray& value);

    void characteristicRead(const QBluetoothUuid& characteristicUuid,
                            const QByteArray& value);

    void characteristicWritten(const QBluetoothUuid& characteristicUuid);

    // Terminal failure (including the shared operation timeout), after releasing the slot.
    void gattOperationFailed(const QBluetoothUuid& key);

    // The Qt transport fires this at SUBMIT, without waiting for the CCCD ACK.
    void notificationsEnabled(const QBluetoothUuid& characteristicUuid);

    /**
     * The notify-enable left the shared queue and reached the radio. Can lag
     * notificationsEnabled by over a second behind the DE1's connect burst
     * (tablet: enableNotifications at 7.221 s, dispatched at 8.483 s), so a
     * driver timing "data after enable" must count from here.
     */
    void notificationsIssued(const QBluetoothUuid& characteristicUuid);

    void error(const QString& message);

protected:
    // Only QtScaleBleTransport requests connection priority. Reached via setLinkRole().
    virtual void setConnectionPriorityManaged(bool managed) { Q_UNUSED(managed); }

    // Shared-queue label for an operation on this link ("refractometer write"), so a
    // radio-contention report names the device that actually waited.
    QString gattLabel(const char* op) const;
    enum class LineLevel { Debug, Info, Warn };
    void logLine(const char* platformTag, const QString& message, LineLevel level = LineLevel::Debug);

    LinkRole m_linkRole = LinkRole::Scale;

    // -- This transport's half of the shared GATT queue (#1819) ------------
    //
    // Shared by both implementations: Qt and CoreBluetooth must order
    // operations identically.

    /**
     * @param key        Discard key and completion matcher — the characteristic
     *                   for reads/writes/CCCD, the service for characteristic
     *                   discovery, null for service discovery.
     * @param timeoutMs  Bound for an operation the platform never answers.
     *                   Discovery takes seconds (6.0 s in the #1819 capture).
     *
     * No retries: the DE1's budget would let a dead scale hold the shared slot
     * through a ~32 s retry sequence, starving the machine.
     */
    void submitGattOperation(const QBluetoothUuid& key,
                             const QString& label,
                             std::function<void()> issue,
                             int timeoutMs = OPERATION_TIMEOUT_MS);

    /** No-op if the held operation is not on `key`. */
    void completeGattOperation(const QBluetoothUuid& key);

    /**
     * Terminal success for whatever operation we hold, without matching a key:
     * for service discovery finishing and a descriptor write ACK
     * (QLowEnergyDescriptor names no characteristic). Never releases another
     * device's slot, but a late ACK for our own timed-out operation can release
     * our next one early.
     */
    void completeGattOperation();

    void failGattOperation();

    /** Release the slot and drop our queued work. Call on disconnect and teardown. */
    void releaseGattQueue();

    /**
     * Called on EVERY path that gives up the slot — success, failure, timeout,
     * abandonment and teardown. Override to drop per-operation state (e.g. an
     * outstanding-read key) that would otherwise complete a later operation.
     */
    virtual void onGattSlotReleased() {}

    bool holdsGattSlot() const;

    /** Null when we hold no operation. */
    QBluetoothUuid heldGattKey() const;

    // Connect-time operations: notify-enable, and anything else without its own
    // budget. Nothing time-critical is running while these are outstanding.
    static constexpr int OPERATION_TIMEOUT_MS = 5000;

    // Reads and writes, which can be outstanding DURING a shot (the Decent
    // Scale's 1 Hz heartbeat). This bounds the worst case for a stop-at-weight:
    // an accepted operation cannot be preempted, so the DE1's stop write waits
    // out this interval behind a scale that stopped answering.
    //
    // 3000 is Qt's per-job timeout on Android (RUNNABLE_TIMEOUT,
    // QtBluetoothLE.java:69), after which Qt DISCARDS any late reply
    // (:580-589), so holding the radio longer buys nothing. 3 s is still a
    // ruined shot; removing it is a per-driver change (task 9.7).
    static constexpr int RW_TIMEOUT_MS = 3000;

private:
    BleGattQueue* m_gattQueue = nullptr;
    QTimer m_operationTimeoutTimer;
};
