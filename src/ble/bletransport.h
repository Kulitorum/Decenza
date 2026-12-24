#pragma once

#include "blegattqueue.h"
#include "de1transport.h"
#include "firmwarewritetiming.h"

#include <QBluetoothDeviceInfo>
#include <QElapsedTimer>
#include <QLowEnergyController>
#include <QLowEnergyDescriptor>
#include <QLowEnergyService>
#include <QStringList>
#include <QTimer>
#include <functional>

/**
 * Every GATT operation this class issues — writes, reads, and CCCD writes —
 * goes through BleGattQueue, shared with the scale and refractometer
 * transports. See blegattqueue.h for why that is process-wide (#1819).
 *
 * connected() is emitted, and isConnected() turns true, only once
 * characteristic discovery completes, even if the BLE link is already up.
 */
class BleTransport : public DE1Transport {
    Q_OBJECT

public:
    /**
     * @param queue  Defaults to the process-wide instance. Tests inject their
     *               own so state is not shared between test functions.
     */
    explicit BleTransport(QObject* parent = nullptr, BleGattQueue* queue = nullptr);
    ~BleTransport() override;

    // -- DE1Transport interface --
    void write(const QBluetoothUuid& uuid, const QByteArray& data) override;
    void writeUrgent(const QBluetoothUuid& uuid, const QByteArray& data) override;
    void read(const QBluetoothUuid& uuid) override;
    void subscribe(const QBluetoothUuid& uuid) override;
    void subscribeRequired(const QBluetoothUuid& uuid) override;
    void subscribeAll() override;
    void disconnect() override;
    qsizetype clearQueue() override;
    qsizetype discardQueued(const QList<QBluetoothUuid>& uuids) override;
    bool isConnected() const override;
    QString transportName() const override { return QStringLiteral("BLE"); }

    // -- BLE-specific API (not part of DE1Transport) --

    void connectToDevice(const QBluetoothDeviceInfo& device);

#ifdef DECENZA_TESTING
    // #1658: a controller error raises no user-facing errorOccurred, and the
    // link-teardown family still fires de1LinkFault.
    friend class tst_BleTransportError;
    friend class tst_BleCommandQueue;
#endif

private slots:
    void onControllerConnected();
    void onControllerDisconnected();
    void onControllerError(QLowEnergyController::Error error);
    void onServiceDiscovered(const QBluetoothUuid& uuid);
    void onServiceDiscoveryFinished();
    void onServiceStateChanged(QLowEnergyService::ServiceState state);
    void onCharacteristicChanged(const QLowEnergyCharacteristic& c, const QByteArray& value);
    // Separate from onCharacteristicChanged: a read RESPONSE ends the operation
    // holding the queue slot; an unsolicited notification does not, and
    // releasing the slot on one would free a write still in the air.
    void onCharacteristicRead(const QLowEnergyCharacteristic& c, const QByteArray& value);
    void onCharacteristicWritten(const QLowEnergyCharacteristic& c, const QByteArray& value,
                                 qint64 signalAtNs = 0);
    void onDescriptorWritten(const QLowEnergyDescriptor& descriptor, const QByteArray& value);

private:
    // The three audience tiers — see src/ble/de1logging.h.
    void log(const QString& message);
    void info(const QString& message);
    void warn(const QString& message);
    bool setupController(const QBluetoothDeviceInfo& device);
    void setupService();
    void writeCharacteristic(const QBluetoothUuid& uuid, const QByteArray& data);
    /**
     * Checked at DISPATCH by every issue callback, not at submission: the link
     * can go down in between, and the teardown that would have dropped the
     * operation arrives on a queued connection.
     */
    bool linkAcceptsGattOperations(const QBluetoothUuid& uuid, const QString& verb);

    // -- The DE1's half of the shared GATT queue --------------------------

    /**
     * The caller fills in onAbandoned and submits.
     *
     * @param timeoutMs  How long this operation may hold the slot with no
     *                   platform answer at all. Armed on dispatch and on every
     *                   retry; stopped by the first terminal outcome.
     */
    BleGattQueue::Operation operationFor(const QBluetoothUuid& key,
                                         const QString& verb,
                                         std::function<void()> issue,
                                         int timeoutMs = WRITE_TIMEOUT_MS);
    void submitWrite(const QBluetoothUuid& uuid, const QByteArray& data, bool toFront);
    void submitRead(const QBluetoothUuid& uuid);
    /**
     * @param required  A stream the machine is unusable without: STATE_INFO and
     *                  the shot samples. With either missing there is no phase
     *                  detection, chart or stop-at-weight — the state #1819
     *                  reported as CONNECTED. Failing one fails the connection.
     * @return False when the stream is permanently unavailable on this connection.
     */
    bool submitSubscribe(const QBluetoothUuid& uuid, bool required);
    void failRequiredStream(const QBluetoothUuid& uuid);

    // Streams whose CCCD write was abandoned this connection attempt, so the
    // ready marker can say which telemetry is NOT live rather than leave a
    // reader to infer it from absent warnings (#1819). Only optional ones can
    // appear: a required failure drops the ready marker.
    QStringList m_streamsNotEnabled;
    void submitDiscovery();
    /**
     * A queue entry that issues nothing and completes itself. FIFO ordering
     * puts it after the subscribes, and a required-stream failure calls
     * forget(), which drops it — so reaching it IS the confirmation that every
     * subscription was confirmed.
     */
    void submitReadyMarker();
    // Set while a connect's own operations are submitted, so operationFor()
    // tags their operations connectSetup and clearQueue() keeps them.
    bool m_submittingConnectSetup = false;

    bool ownsInFlight(const QBluetoothUuid& uuid) const;
    /** No-op if the in-flight operation isn't ours. */
    void completeOperation(const QBluetoothUuid& uuid);
    void emitQueueDrainedIfIdle();
    /** Android: also clears the shutdown service's DE1 address. */
    void stopAndroidKeepalive();
    /** An invalid descriptor if `uuid` has no CCCD. */
    QLowEnergyDescriptor cccdFor(const QBluetoothUuid& uuid) const;

    // Never null after construction. Not owned.
    BleGattQueue* m_gattQueue = nullptr;

    QLowEnergyController* m_controller = nullptr;
    QLowEnergyService* m_service = nullptr;
    QMap<QBluetoothUuid, QLowEnergyCharacteristic> m_characteristics;
    bool m_characteristicsReady = false;
#ifdef Q_OS_ANDROID
    // The keepalive service is running and the shutdown service holds the address.
    bool m_androidKeepalive = false;
#endif
    // True once disconnected() has been emitted for the current connection
    // attempt, whether from Qt's signal or synthesized for an attempt that
    // went Connecting→Unconnected. Reset wherever a fresh BLE-level connect
    // starts: connectToDevice(), the service-discovery retry timer, and the
    // tail of disconnect().
    bool m_disconnectedEmittedForAttempt = false;
    // The current attempt reached Connected, so a teardown error is a dropped
    // link rather than a machine that was never reached. Reset with the flag
    // above at each fresh BLE-level connect.
    bool m_linkEstablishedForAttempt = false;

    // -- Retry policy, carried by every operation this transport submits ---
    //
    // The budget belongs to the LINK, not to the operation type: reads, writes
    // and CCCD writes fail for the same reasons on the same radio.
    //
    // Measured at a budget of 10, across 283 retry cycles in the 26-log
    // user-submitted corpus (#1176 … #1810), by the highest retry each reached:
    //
    //     retries needed   1   2   3   4   5   6   7   8   9   ran out
    //     cycles          10   2   3   1   1   2   1   2   1       260
    //
    // 92% of retry activity ran the full budget and failed. The budget is also
    // a TIME bound: at 10 a timing-out write holds the link for
    //   11 × WRITE_TIMEOUT_MS + 10 × WRITE_RETRY_DELAY_MS = 60.0 s
    // — not shorter than the 60 s MMR keepalive, so on a degraded link the link
    // never goes idle (#1691: dispatch→abandonment 60.06 s, exhaustions 60.0 s
    // apart). At 5 the worst case is 6 × 5000 + 5 × 500 = 32.5 s. 5 keeps 17 of
    // the 23 recoveries against 15 at 3, for 11 s more worst-case latency.
    // Flat rather than graduated: the failing-link case already dominates.
    //
    // To re-derive over the corpus: count "retrying 1/10" lines for cycles
    // started, per-N "retrying N/10" for the distribution (recoveries at N =
    // count(N) - count(N+1)), and "FAILED after 10 retries" for exhaustions.
    // In logs since the shared queue, grep "[Bluetooth][GattQueue] retry N/5
    // for <verb> <uuid>" and "Write FAILED after 5 retries" instead.
    //
    // Changing this REQUIRES re-deriving the DE1-fault-cluster weighting in
    // QtScaleBleTransport::onDe1LinkFault — see its COUPLED TO
    // MAX_WRITE_RETRIES block.
    static constexpr int MAX_WRITE_RETRIES = 5;
    static constexpr int WRITE_TIMEOUT_MS = 5000;
    static constexpr int WRITE_RETRY_DELAY_MS = 500;

    // The only thing that can end an operation the platform never answers.
    // Deliberately NOT a second bound on one it does answer: every terminal
    // outcome stops it. Racing Qt's own 3 s RUNNABLE_TIMEOUT on a CCCD write
    // turned a DescriptorWriteError at +45 ms into a 3 s stall (#1819).
    QTimer m_operationTimeoutTimer;

    FirmwareWriteTiming m_firmwareWriteTiming;
    void flushFirmwareWriteTiming(const QString& reason);

    // Consecutive writes abandoned after exhausting their retries, reset by any
    // successful write and by a disconnect. Recognises a link that has stopped
    // accepting writes while the controller says ConnectedState and
    // notifications keep arriving, which the wedge detector (gated on
    // !m_de1Connected in evaluateBleWedge, blemanager.cpp:406) cannot see.
    //
    // In the corpus nine logs peak at 1 abandoned write, #1713 at 2, and the
    // pathological ones at 7, 8, 11 and 89; the bound sits just above the
    // benign side. Those figures are a PROXY that overestimates (no per-write
    // success marker, so runs reset only at disconnects), which favours the
    // low end.
    //
    // The count alone tears nothing down: a link that discards writes while
    // still pushing notifications is reported and left in service.
    // evaluateLinkLiveness() tears down only when the DE1 is ALSO silent.
    // (decaid's _maxConsecutiveOpTimeouts = 3, universal_ble_transport.dart:42,
    // compared at :426, teardown at :491, does not transfer: it counts
    // operations with no per-write retries, one unit here is an exhausted write.)
    int m_consecutiveWriteFailures = 0;
    bool m_writeDeadLinkReported = false;
    static constexpr int WRITE_DEAD_LINK_THRESHOLD = 3;
    // The PEAK run is what separates benign from pathological, not the
    // threshold, so the run is restated every RESTATE writes past it and the
    // episode is closed out with its peak on recovery or disconnect.
    static constexpr int WRITE_DEAD_LINK_RESTATE = 10;

    void noteWriteAbandoned();
    // Closes out a reported episode with its peak at INFO, so the resolution is
    // visible beside the WARN (LOGGING.md).
    void noteWriteSucceeded();
    // On disconnect: the link went away rather than recovering, so it must not
    // report "accepting writes again".
    void forgetWriteFailureState();

    // Connect watchdog: on Android the GATT stack can leave a connect attempt
    // wedged in Connecting forever — no Connected, no error — so the reconnect
    // loop stalls until the app is restarted (#1303). Started whenever the
    // controller enters Connecting; if it fires still Connecting it aborts the
    // attempt and synthesizes disconnected(). The deadline exceeds the slowest
    // legitimate connect observed (~26s) and Android's ~30s supervision timeout.
    QTimer m_connectWatchdogTimer;
    static constexpr int CONNECT_WATCHDOG_MS = 35000;

    // Zombie-link detection: a link that stays GATT-connected but has silently
    // stopped delivering notifications (Decaid PR #246/#431, same DE1
    // protocol). connectToDevice() tears down an already-"connected" link whose
    // last inbound traffic is older than NOTIFICATION_STALE_MS. Checked only at
    // a reconnect attempt, so a false positive costs one extra reconnect.
    //
    // Restarted by notifications and read responses alike, so "silent" means
    // the DE1 answered nothing at all.
    //
    // PROVISIONAL: the DE1's real minimum push cadence still needs on-device
    // measurement of RAW (pre-throttle) arrivals; the app's WaterLevel/StateInfo
    // logging is post-dedup. See tasks 5.2 / 8.5 in harden-de1-ble-reliability.
    QElapsedTimer m_notificationLiveness;
    static constexpr int NOTIFICATION_STALE_MS = 30000;
    // Silence measured when a write has just exhausted its retries.
    //
    // Not silence alone: the cadence is unmeasured, and it would be evaluated
    // on every keepalive, ~5850 times across the 97.6 h source log, each able
    // to tear down a healthy link. Both episodes in that log began with an
    // abandoned write, so the corroborated path catches both.
    //
    // It has to be short: the only guaranteed periodic write is the 60 s MMR
    // keepalive, and the platform reported the drop on its own after 22.5 s in
    // both logged episodes. PROVISIONAL for the same reason as above.
    static constexpr int NOTIFICATION_STALE_CORROBORATED_MS = 5000;
    // One teardown per episode rather than one per failing write. Cleared when
    // the link is established again.
    bool m_livenessTeardownStarted = false;
    void evaluateLinkLiveness();
    void tearDownForReconnect();
    // The decision alone, with no link state, because isConnected() needs a
    // real connected QLowEnergyController a unit test cannot produce.
    static bool shouldRecoverAfterAbandonedWrite(qint64 silentMs);
};
