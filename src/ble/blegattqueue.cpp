#include "blegattqueue.h"

#include "blegattlogging.h"

#include <QTimer>

#include <algorithm>

BleGattQueue& BleGattQueue::instance() {
    static BleGattQueue queue;
    return queue;
}

BleGattQueue::BleGattQueue(QObject* parent)
    : QObject(parent)
{
    m_clock.start();
}


namespace BleGatt {

QString dispatchCollapseKey(const QString& label, qsizetype depth) {
    return depth < 0 ? QString("dispatch %1").arg(label)
                     : QString("dispatch %1 (%2 queued)").arg(label).arg(depth);
}

QString dispatchLine(const QString& label, qsizetype depth, int waitedMs) {
    const QString base = dispatchCollapseKey(label, depth);
    return waitedMs < 0 ? base
                        : base + QString(", waited %1 ms behind another device")
                                     .arg(waitedMs);
}

}  // namespace BleGatt

void BleGattQueue::submit(Operation op) {
    if (!validate(op)) return;
    op.enqueuedAtMs = nowMs();
    op.queuedWhileOperating = m_machineOperating;
    m_queue.enqueue(std::move(op));
    reportDepth();
    scheduleDispatch();
}

void BleGattQueue::submitFront(Operation op) {
    if (!validate(op)) return;
    op.enqueuedAtMs = nowMs();
    op.queuedWhileOperating = m_machineOperating;
    m_queue.prepend(std::move(op));
    reportDepth();
    scheduleDispatch();
}

bool BleGattQueue::validate(const Operation& op) {
    // Rejected at SUBMIT, where the caller can be named. An operation with no
    // requester can never be completed, and one with no issue callback would
    // take the slot and be ended by nothing: the queue stops for every device,
    // permanently, with no error anywhere.
    if (!op.requester) {
        GQ_WARN(QString("An internal BLE operation (%1) was submitted with no owner "
                        "and has been dropped. This is a bug; the operation will "
                        "never run. Nothing else is affected.")
                    .arg(op.label.isEmpty() ? QStringLiteral("unlabelled") : op.label));
        return false;
    }
    if (!op.issue) {
        GQ_WARN(QString("An internal BLE operation (%1) was submitted with nothing to "
                        "do and has been dropped. This is a bug; running it would have "
                        "stalled all Bluetooth traffic until the app restarted.")
                    .arg(op.label.isEmpty() ? QStringLiteral("unlabelled") : op.label));
        return false;
    }
    return true;
}

void BleGattQueue::scheduleDispatch() {
    // An outstanding operation's terminal outcome drives the queue forward.
    if (m_inFlight.has_value() || m_dispatchPosted || m_queue.isEmpty())
        return;

    // Posted, never inline: a terminal-outcome handler re-entering dispatch on
    // the same stack would let a device recurse into its own next operation
    // beneath its own callback (see QML_GOTCHAS.md).
    m_dispatchPosted = true;
    QMetaObject::invokeMethod(this, [this]() { dispatchNext(); }, Qt::QueuedConnection);
}

void BleGattQueue::dispatchNext() {
    m_dispatchPosted = false;
    if (m_inFlight.has_value()) return;
    if (m_queue.isEmpty()) {
        // Emptied between the post and now — the one transition to idle no
        // mutator observes directly.
        emitDrainedIfIdle();
        return;
    }

    m_inFlight = m_queue.dequeue();
    m_retryCount = 0;
    m_retryPending = false;
    m_inFlightSince = nowMs();
    ++m_generation;

    // The per-operation detail under a FOREIGN_WAIT_WARN episode.
    //
    // Queue DEPTH is a payload, not a trigger: the app's own connect sequence
    // peaks the queue at 40 on a healthy connect (see QUEUE_DEPTH_WARN), so a
    // depth trigger fires on every launch. Foreign wait is zero while ONE
    // device holds the queue alone, however deep; on a SIMULTANEOUS two-device
    // connect a slow scale discovery (6.0 s in #1819) charges seconds to the
    // whole DE1 backlog and every operation logs — deliberately, since that is
    // contention.
    //
    // Do not reintroduce a depth trigger without a field log showing what it
    // would have caught: a 4h17m field session (PR Kulitorum/Decenza#1831) had
    // 50 dispatch lines saying nothing the single WARN episode line did not.
    // The wait gate has been live since d5b6bba6.
    if (m_inFlight->foreignWaitMs >= BleGatt::FOREIGN_WAIT_DETAIL_MS) {
        const QString key = BleGatt::dispatchCollapseKey(m_inFlight->label,
                                                         m_queue.size());
        LogCollapse::Collapsed collapsed;
        if (m_dispatchLog.shouldLog(m_inFlight->label, key, nowMs(), &collapsed)) {
            GQ_LOG(BleGatt::dispatchLine(m_inFlight->label, m_queue.size(),
                                         static_cast<int>(m_inFlight->foreignWaitMs))
                   + LogCollapse::suffix(collapsed));
        }
    }

    // Reported once when the queue goes idle — see reportForeignWaitEpisode().
    if (m_inFlight->foreignWaitMs >= BleGatt::FOREIGN_WAIT_WARN_MS) {
        ++m_foreignWaitCount;
        m_foreignWaitWhileOperating = m_foreignWaitWhileOperating
                                      || m_inFlight->queuedWhileOperating || m_machineOperating;
        if (m_inFlight->foreignWaitMs > m_foreignWaitWorstMs) {
            m_foreignWaitWorstMs = m_inFlight->foreignWaitMs;
            m_foreignWaitWorstLabel = m_inFlight->label;
        }
    }

    // Runs with the slot already held, so anything it submits queues behind.
    //
    // Copied out of m_inFlight first: the callback can clear the slot on the
    // same stack (noteFailed() from a guard, forget() from a consumer tearing
    // the link down inside connected()), destroying the std::function whose
    // body is running.
    const std::function<void()> issue = m_inFlight->issue;
    issue();
}

void BleGattQueue::chargeForeignWait() {
    if (m_queue.isEmpty()) return;

    const qint64 now = nowMs();
    const Requester holder = m_inFlight.has_value() ? m_inFlight->requester : nullptr;
    for (Operation& op : m_queue) {
        if (op.requester == holder) continue;
        const qint64 from = std::max(op.enqueuedAtMs, m_inFlightSince);
        const qint64 waited = now - from;
        if (waited > 0) op.foreignWaitMs += waited;
    }
}

void BleGattQueue::setMachineOperating(bool operating) {
    m_machineOperating = operating;
    if (operating) {
        for (Operation& op : m_queue)
            op.queuedWhileOperating = true;
    }
}

void BleGattQueue::noteSucceeded(Requester requester) {
    // A late or duplicate completion must not release someone else's slot.
    if (!m_inFlight.has_value() || m_inFlight->requester != requester) return;

    chargeForeignWait();
    m_inFlight.reset();
    m_retryCount = 0;
    m_retryPending = false;
    ++m_generation;

    scheduleDispatch();
    emitDrainedIfIdle();
}

void BleGattQueue::noteFailed(Requester requester) {
    if (!m_inFlight.has_value() || m_inFlight->requester != requester) return;

    // A second failure report INSIDE the retry delay must not arm a second
    // timer. A link dropping mid-retry fires both the service errorOccurred arm
    // and onServiceStateChanged(InvalidService), with the same generation; two
    // issues write the payload twice, and the duplicate's late ACK can release
    // a LATER operation on the same characteristic.
    if (m_retryPending) return;

    if (m_retryCount < m_inFlight->policy.maxRetries) {
        ++m_retryCount;
        m_retryPending = true;
        GQ_LOG(QString("retry %1/%2 for %3")
                   .arg(m_retryCount)
                   .arg(m_inFlight->policy.maxRetries)
                   .arg(m_inFlight->label));
        // Keeps the slot across the delay, so another device's operation
        // cannot land between a retry and its predecessor.
        //
        // Generation-guarded: forget() can clear the slot during the delay, and
        // a bare `if (m_inFlight)` would re-issue whatever had since taken it.
        const quint64 generation = m_generation;
        QTimer::singleShot(m_inFlight->policy.retryDelayMs, this, [this, generation]() {
            if (m_generation != generation || !m_inFlight.has_value()) return;
            m_retryPending = false;
            // Copied for the same reason as in dispatchNext().
            const std::function<void()> issue = m_inFlight->issue;
            issue();
        });
        return;
    }

    chargeForeignWait();

    Operation done = *m_inFlight;
    m_inFlight.reset();
    m_retryCount = 0;
    m_retryPending = false;
    ++m_generation;

    if (done.onAbandoned) done.onAbandoned();

    scheduleDispatch();
    emitDrainedIfIdle();
}

qsizetype BleGattQueue::forget(Requester requester) {
    return dropFor(requester, /*keepConnectSetup=*/false);
}

qsizetype BleGattQueue::clearCommands(Requester requester) {
    return dropFor(requester, /*keepConnectSetup=*/true);
}

qsizetype BleGattQueue::dropFor(Requester requester, bool keepConnectSetup) {
    const auto drops = [&](const Operation& op) {
        return op.requester == requester && !(keepConnectSetup && op.connectSetup);
    };
    qsizetype dropped = 0;

    QQueue<Operation> kept;
    for (const Operation& op : std::as_const(m_queue)) {
        if (drops(op))
            ++dropped;
        else
            kept.enqueue(op);
    }
    m_queue.swap(kept);

    if (m_inFlight.has_value() && drops(*m_inFlight)) {
        chargeForeignWait();
        ++dropped;
        m_inFlight.reset();
        m_retryCount = 0;
        m_retryPending = false;
        ++m_generation;
    }

    if (dropped > 0) {
        GQ_LOG(keepConnectSetup
                   ? QString("cleared %1 queued command(s), connect setup kept").arg(dropped)
                   : QString("dropped %1 operation(s) for a torn-down transport").arg(dropped));
    }

    scheduleDispatch();
    emitDrainedIfIdle();
    return dropped;
}

qsizetype BleGattQueue::discard(Requester requester, const QList<QBluetoothUuid>& keys) {
    if (keys.isEmpty() || m_queue.isEmpty()) return 0;

    const qsizetype before = m_queue.size();
    QQueue<Operation> kept;
    for (const Operation& op : std::as_const(m_queue)) {
        if (op.requester == requester && keys.contains(op.key))
            continue;
        kept.enqueue(op);
    }
    m_queue.swap(kept);

    const qsizetype dropped = before - m_queue.size();
    if (dropped > 0) {
        GQ_LOG(QString("discarded %1 queued operation(s) for %2 characteristic(s)")
                   .arg(dropped)
                   .arg(keys.size()));
    }
    // dispatchNext() notices an emptied queue only if a dispatch was posted.
    emitDrainedIfIdle();
    return dropped;
}

qsizetype BleGattQueue::pendingCount(Requester requester) const {
    qsizetype n = 0;
    for (const Operation& op : std::as_const(m_queue))
        if (op.requester == requester) ++n;
    return n;
}

BleGattQueue::Requester BleGattQueue::inFlightRequester() const {
    return m_inFlight.has_value() ? m_inFlight->requester : nullptr;
}

QBluetoothUuid BleGattQueue::inFlightKey() const {
    return m_inFlight.has_value() ? m_inFlight->key : QBluetoothUuid();
}

QString BleGattQueue::inFlightLabel() const {
    return m_inFlight.has_value() ? m_inFlight->label : QString();
}

void BleGattQueue::reportForeignWaitEpisode() {
    if (m_foreignWaitCount == 0) return;

    // Self-contained, for users and their AI assistants. WARN only when the
    // machine was operating: every app start has a connect episode.
    const QString line = QString("%1 Bluetooth operation(s) were delayed because another device "
                                 "was using the radio; the worst (%2) waited %3 ms. One operation "
                                 "runs at a time across the machine, the scale and the "
                                 "refractometer, so a device that is slow to answer delays the "
                                 "others.")
                             .arg(m_foreignWaitCount)
                             .arg(m_foreignWaitWorstLabel)
                             .arg(m_foreignWaitWorstMs);
    if (m_foreignWaitWhileOperating)
        GQ_WARN(line + QStringLiteral(" This happened while the machine was operating, so it may "
                                      "have delayed a stop."));
    else
        GQ_INFO(line + QStringLiteral(" The machine was not operating, so no stop was delayed."));

    m_foreignWaitWhileOperating = false;
    m_foreignWaitCount = 0;
    m_foreignWaitWorstMs = 0;
    m_foreignWaitWorstLabel.clear();

}

void BleGattQueue::emitDrainedIfIdle() {
    if (m_inFlight.has_value() || !m_queue.isEmpty()) return;

    // Before the drained() post, not inside it: drained() is suppressed when one
    // is already pending, and the episode must be reported either way.
    reportForeignWaitEpisode();

    // Idle is ALSO the dispatch line's run end, flushed separately because
    // reportForeignWaitEpisode() returns early unless something crossed
    // FOREIGN_WAIT_WARN_MS, while the dispatch line logs at half that. No set
    // of touched labels is kept, hence flushAll().
    for (const auto& [label, collapsed] : m_dispatchLog.flushAll(nowMs()))
        GQ_LOG(BleGatt::dispatchLine(label, -1) + LogCollapse::suffix(collapsed));
    // One emission per idle transition: discard() and the dispatch it had
    // already posted can both observe the same one, and BLEManager starts a
    // scale connect on drained().
    if (m_drainedPosted) return;
    m_drainedPosted = true;

    // Posted: forget() is reached from transport DESTRUCTORS, and a drained()
    // consumer connects a scale. Re-checked at delivery, since anything may
    // have been submitted in between.
    QMetaObject::invokeMethod(this, [this]() {
        m_drainedPosted = false;
        if (m_inFlight.has_value() || !m_queue.isEmpty()) return;
        emit drained();
    }, Qt::QueuedConnection);
}

void BleGattQueue::reportDepth() {
    if (m_queue.size() >= QUEUE_DEPTH_WARN) {
        if (!m_depthReported) {
            m_depthReported = true;
            // Self-contained, for users and their AI assistants.
            GQ_WARN(QString("%1 Bluetooth operations are queued at once across the "
                            "machine, the scale and the refractometer. They run one "
                            "at a time, so the ones at the back will wait. This is "
                            "more than a normal connect queues, which means work is "
                            "being submitted faster than the radio can retire it.")
                        .arg(m_queue.size()));
        }
    } else if (m_queue.size() <= QUEUE_DEPTH_WARN / 2) {
        m_depthReported = false;
    }
}
