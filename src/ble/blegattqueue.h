#pragma once

#include <QBluetoothUuid>
#include <QObject>
#include "../core/logcollapse.h"

#include <QElapsedTimer>
#include <QQueue>
#include <QString>

#include <functional>
#include <optional>

/**
 * The one GATT operation queue, shared by every BLE peripheral in the process.
 *
 * ---- Why this exists ----------------------------------------------------
 *
 * Qt serializes GATT work PER CONTROLLER: `readWriteQueue` and `pendingJob` are
 * instance fields of QtBluetoothLE, one instance per QLowEnergyController
 * (qtconnectivity/src/android/bluetooth/.../QtBluetoothLE.java:949-950), and the
 * darwin backend has no cross-peripheral queue either. Nothing in the framework
 * orders one peripheral's operations against another's, on any platform.
 *
 * That is #1819: a scale's connect and discovery ran across the DE1's CCCD
 * writes, all three were rejected with DescriptorWriteError, and the machine
 * was reported CONNECTED with STATE_INFO, SHOT_SAMPLE and WATER_LEVELS never
 * enabled — no chart, no shot detection, no stop-at-weight.
 *
 * de1app has one queue for the DE1 and the scale together — `::de1(cmdstack)`
 * with a single `::de1(wrote)` in-flight flag (`machine.tcl:132-133`,
 * `de1_comms.tcl:43,56-59`). That is the precedent this follows. decaid went
 * the other way on purpose: `QueueType.perDevice`
 * (`universal_ble_discovery_service.dart:403`), so DE1 operations never block
 * scale heartbeats.
 *
 * **No timer decides an operation has finished.** Dispatch is driven by
 * noteSucceeded()/noteFailed() and by teardown. Where a platform delivers
 * neither (Android's handleOnDescriptorWrite discards a reply after Qt's own
 * 3 s RUNNABLE_TIMEOUT; QTBUG-152556), the requesting transport's own timeout
 * releases it. A second bound here raced Qt's 3000 ms with another 3000 ms
 * and turned a DescriptorWriteError at +45 ms into a 3 s stall.
 *
 * Retry budget and delay are per Operation. Everything but the DE1 defaults to
 * zero retries: a dead scale link on the DE1's budget would hold the shared
 * slot through its ~32 s worst-case retry sequence.
 */
namespace BleGatt {
/**
 * The outer bound for service and characteristic DISCOVERY, shared by every
 * transport because it is a property of the radio. Characteristic discovery
 * took 6.0 s in the #1819 capture (23.13 s to 29.14 s), so a write-sized
 * budget would guarantee failure.
 */
inline constexpr int DISCOVERY_TIMEOUT_MS = 20000;

// Report an operation that waited this long behind OTHER devices' work.
// A healthy scale or refractometer operation completes in far less (the
// common in-shot case is a 1 Hz Decent Scale heartbeat), and it fires well
// before the 3 s read/write clock ends the operation holding things up.
inline constexpr int FOREIGN_WAIT_WARN_MS = 500;

// Foreign wait at which a dispatch earns its per-operation DEBUG line: half
// the warning, so the near-misses around an episode show too. Named so the
// difference from the warning stays visible — a flush once gated on the WARN
// while the line it flushed logs at half that.
inline constexpr int FOREIGN_WAIT_DETAIL_MS = FOREIGN_WAIT_WARN_MS / 2;

// Built by the live dispatch and the run-end flush, and matched by
// tst_blegattqueue.cpp. `depth < 0` means "not known here" (the flush's case).
// waitedMs is the value the gate fired on.
QString dispatchLine(const QString& label, qsizetype depth, int waitedMs = -1);

// The dispatch line without the wait, for LogCollapse: a millisecond figure
// would make every dispatch unique, so nothing would collapse.
QString dispatchCollapseKey(const QString& label, qsizetype depth);

}  // namespace BleGatt

class BleGattQueue : public QObject {
    Q_OBJECT

public:
    /**
     * Opaque per-transport identity: the transport's own address, only ever
     * compared. A transport must call forget(this) before it dies; the address
     * could otherwise be reused by a later allocation.
     */
    using Requester = const void*;

    struct Policy {
        // 0, the default, means "do not retry": what every non-DE1 caller wants.
        int maxRetries = 0;
        // A backoff, not a guard: it decides when to try again, never whether
        // something finished.
        int retryDelayMs = 0;
    };

    struct Operation {
        Requester requester = nullptr;
        // Discard key: lets a requester withdraw its own work for one
        // characteristic (dead profile frames). Null when not discardable.
        QBluetoothUuid key;
        // For the log — "write a00e", "connect", "discover". Not parsed.
        QString label;
        // Called on dispatch, and again on each retry.
        std::function<void()> issue;
        // Milliseconds queued while ANOTHER device held the slot. Set by the
        // queue only. Waiting behind your own work is expected (a ~20-write
        // profile upload); waiting behind a different device is the cost this
        // shared queue introduced, and decides whether a stop-at-weight was held up.
        qint64 foreignWaitMs = 0;
        // Latched, not sampled at dispatch: a stop queued during a shot can go
        // out after the machine reaches Idle, and the wait still overlapped it.
        bool queuedWhileOperating = false;
        // Set by submit()/submitFront(). Without it the charge would be the AGE
        // of the in-flight operation: one queued 50 ms before a 6 s discovery
        // ends would be reported as waiting 6 s.
        qint64 enqueuedAtMs = 0;
        // Called once when retries are exhausted, or on a failure with no retry
        // budget. Not called on teardown discard.
        std::function<void()> onAbandoned;
        Policy policy;
        // Part of a connect's setup (discovery, subscriptions, ready marker,
        // initial reads). Kept by clearCommands(), dropped only by forget().
        bool connectSetup = false;
    };

    /** Tests construct their own. */
    static BleGattQueue& instance();

    // Whether the machine is pouring, steaming or otherwise operating. A delay
    // then could have held back a stop, so its episode is reported at WARN;
    // the same delay while devices connect is reported at INFO.
    void setMachineOperating(bool operating);

    explicit BleGattQueue(QObject* parent = nullptr);

    void submit(Operation op);

    /**
     * Enqueue ahead of everything already waiting: the DE1's urgent path (the
     * app-suspend charger write). It still waits for the in-flight operation —
     * urgency is position, never a bypass.
     */
    void submitFront(Operation op);

    void noteSucceeded(Requester requester);

    /**
     * The in-flight operation failed. Retried if its policy allows, otherwise
     * abandoned (onAbandoned) and the slot released.
     */
    void noteFailed(Requester requester);


    /**
     * Drop every queued operation for this requester and release the slot if it
     * holds it. Called when a transport disconnects or is destroyed. The count
     * includes the in-flight operation when it was this requester's.
     */
    qsizetype forget(Requester requester);

    /**
     * forget(), but keeps connectSetup operations, queued or in flight. For a
     * requester clearing its pending COMMANDS on a live link (sleep, stop):
     * dropping the setup there leaves the link up and never ready — SM-X210,
     * 2026-09-18, stuck 16 h. Returns the number dropped.
     */
    qsizetype clearCommands(Requester requester);

    /**
     * Drop this requester's queued operations whose key is in `keys`. Does NOT
     * touch or count the in-flight operation: one already dispatched has landed
     * or is being retried, so counting it would report a cancellation that did
     * not happen.
     */
    qsizetype discard(Requester requester, const QList<QBluetoothUuid>& keys);

    bool isBusy() const { return m_inFlight.has_value(); }

    qsizetype pendingCount() const { return m_queue.size(); }

    qsizetype pendingCount(Requester requester) const;

    Requester inFlightRequester() const;

    /** For logging only. */
    QString inFlightLabel() const;

    /**
     * Lets a requester tell a reply for the operation it holds from a late reply for
     * one already abandoned, which would otherwise release whatever holds the
     * slot now.
     */
    QBluetoothUuid inFlightKey() const;

signals:
    /**
     * Nothing is in flight and nothing is queued, for any device. Lets work
     * that must not compete for the radio — a BLE connect, which is not a
     * queued operation — wait for it without polling.
     */
    void drained();

#ifdef DECENZA_TESTING
    friend class tst_BleGattQueue;
    friend class tst_BleCommandQueue;
    // Walking BleTransport's retry exhaustion in real time is 2.5 s of retry delay.
    friend class tst_BleTransportError;
#endif

private:
    qsizetype dropFor(Requester requester, bool keepConnectSetup);
    void dispatchNext();
    static bool validate(const Operation& op);
    void scheduleDispatch();
    void reportDepth();
    // Sums up one contention episode when the queue goes idle.
    void reportForeignWaitEpisode();
    // Charges the time the just-released operation held the slot to every queued
    // operation belonging to a DIFFERENT requester.
    void chargeForeignWait();
    // Called from every release path, and from discard() and a dispatch that
    // finds the queue already emptied. Re-checks at delivery, so a spurious
    // call is harmless.
    void emitDrainedIfIdle();

    QQueue<Operation> m_queue;
    std::optional<Operation> m_inFlight;
    int m_retryCount = 0;
    // Measurement only: it decides and gates nothing.
    QElapsedTimer m_clock;

    // Every clock read goes through here so a test can advance time instead of
    // sleeping (as LogCollapse::shouldLog takes `nowMs`).
#ifdef DECENZA_TESTING
    qint64 m_testClockSkewMs = 0;
    qint64 nowMs() const { return m_clock.elapsed() + m_testClockSkewMs; }
#else
    qint64 nowMs() const { return m_clock.elapsed(); }
#endif
    qint64 m_inFlightSince = 0;

    // A retry timer is armed and has not fired. Suppresses a second
    // failure report for the same attempt; see noteFailed().
    bool m_retryPending = false;
    // Bumped on EVERY slot transition. A delayed retry reissues only if it
    // still matches, so a retry whose operation was dropped mid-delay cannot
    // fire against whatever took the slot next.
    quint64 m_generation = 0;

    bool m_dispatchPosted = false;
    // Collapses a repeated dispatch line inside one contention episode — a
    // stalled DE1 delaying successive 1 Hz scale heartbeats produces identical
    // text. Keyed by label so one device's repeats cannot swallow another's.
    // (The idle line is gated out entirely: ungated it was 25,992 of 26,565
    // lines in a 7-hour tablet session, 97.8%.)
    //
    // EPISODIC, so it must flush at its run end or a suppressed tally is
    // stapled onto the next episode's first line hours later.
    // reportForeignWaitEpisode() is that flush.
    LogCollapse m_dispatchLog{60 * 1000};

    // One line per CONTENTION EPISODE rather than per delayed operation (a
    // connect with a scale produced six identical ones in 900 ms), summarised
    // when the queue next goes idle.
    qsizetype m_foreignWaitCount = 0;
    qint64 m_foreignWaitWorstMs = 0;
    QString m_foreignWaitWorstLabel;
    bool m_machineOperating = false;
    bool m_foreignWaitWhileOperating = false;   // in the current episode

    // One drained() per idle transition; see emitDrainedIfIdle().
    bool m_drainedPosted = false;

    // Edge-triggered: a depth report is a diagnosis, not a policy, and sheds
    // nothing (as in de1app). Re-arms only once well clear of the boundary.
    bool m_depthReported = false;
    // Above a NORMAL connect burst. On a Samsung SM-X210 with a DE1 and a
    // Decent Scale connecting together, the DE1's startup sequence peaks the
    // queue at 35, drained in ~1.5 s; with the profile upload on top it peaked
    // at 40 on two of three connects (builds 3612 and 3613, 2026-10-05),
    // drained in ~4.5 s.
    static constexpr qsizetype QUEUE_DEPTH_WARN = 50;
};
