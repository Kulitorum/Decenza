#pragma once

#include <cstdint>

// Qt-free decision logic for the scale connection-priority backoff (dual-HIGH
// BLE contention, #1093/#1176). QtScaleBleTransport supplies the inputs and a
// monotonic millisecond clock, so the detector is deterministic under test.
//
// Per-transport; the AUTHORITATIVE app-run-wide skip-HIGH latch lives on
// BLEManager, which seeds this on connect and is set on backoff. fire()
// triggers at most once per transport and never re-arms (no reconnect loop).
class BlePriorityDetector {
public:
    static constexpr int kDe1FaultThreshold = 2;         // ≥2 DE1 faults in-window (#1176 ConnectionError pattern)
    static constexpr int64_t kDe1FaultWindowMs = 60000;  // covers #1093 ~13s, #1176 ~0.8–15s, and #1238 ~20s (write-failed → AuthorizationError) post scale-HIGH

    // Scale connected and requested HIGH: start watching, unless skip-HIGH is
    // latched. `nowMs` is unused: the window anchors to the FIRST fault.
    // Deliberately does NOT reset the fault count: a weak link that flaps
    // (connect → fault → reconnect → fault → …) must accumulate faults across
    // reconnects. disarm() does the full reset.
    // `observe`: identical trigger conditions, reported via wouldFire() — no
    // latch, no disarm — and the skip-HIGH guard is ignored, since observe
    // forces HIGH at the transport. Re-asserted on every arm.
    void armWindow(int64_t /*nowMs*/, bool observe = false) {
        m_observe = observe;
        // INVARIANT: observe MUST be evaluated before the skip-HIGH guard, or a
        // persisted latch would suppress observe arming.
        if (observe) { m_armed = true; return; }
        if (m_skipHighPriority) { m_armed = false; return; }
        m_armed = true;
    }

    // Scale started at BALANCED or backed off.
    void disarm() { m_armed = false; m_de1FaultCount = 0; m_windowStartMs = 0; }

    // True once ≥ kDe1FaultThreshold faults occur within kDe1FaultWindowMs of
    // the first fault. A fault after the window elapsed starts a fresh window
    // from itself rather than disarming, so isolated faults never accumulate.
    bool onDe1Fault(int64_t nowMs) {
        if (!m_armed || m_backoffTriggered) return false;
        if (m_de1FaultCount == 0 || nowMs - m_windowStartMs > kDe1FaultWindowMs) {
            // In observe mode, expiry with faults below threshold is a
            // "cluster subsided" notice (polled via takeObserveClusterSubsided()).
            if (m_observe && m_de1FaultCount >= 1) m_observeClusterSubsided = true;
            m_windowStartMs = nowMs;
            m_de1FaultCount = 1;
            return false;
        }
        if (++m_de1FaultCount < kDe1FaultThreshold) return false;
        return m_observe ? wouldFire() : fire();
    }

    // Backstop: an in-shot scale-feed stall while armed (covers sessions with
    // no early DE1 cluster — the actual #1176 shot-1151 case).
    bool onScaleStall() {
        if (!m_armed || m_backoffTriggered) return false;
        return m_observe ? wouldFire() : fire();
    }

    // Observe-mode introspection: which path a true return took, and the
    // one-shot "cluster subsided without escalation" notice (cleared on read).
    bool observing() const { return m_observe; }
    bool takeObserveClusterSubsided() {
        const bool v = m_observeClusterSubsided;
        m_observeClusterSubsided = false;
        return v;
    }

    // Set → cleared is an MCP latch reset, which promises detection from
    // scratch: it also clears the fire-once flag and the old cluster.
    // Re-asserting false on a healthy connect must not, or the cross-reconnect
    // fault accumulation would be wiped each time.
    void setSkipHighPriority(bool skip) {
        const bool cleared = m_skipHighPriority && !skip;
        m_skipHighPriority = skip;
        if (skip || cleared) disarm();
        if (cleared) m_backoffTriggered = false;
    }

    bool skipHighPriority() const { return m_skipHighPriority; }
    bool armed() const { return m_armed; }

private:
#ifdef DECENZA_TESTING
    friend class tst_ScaleBlePriority;
#endif
    bool fire() {
        m_backoffTriggered = true;
        m_skipHighPriority = true;
        m_armed = false;
        return true;
    }

    // Observe-mode fire(): resets the window so the next episode is detected
    // cleanly.
    bool wouldFire() {
        m_de1FaultCount = 0;
        m_windowStartMs = 0;
        return true;
    }

    bool m_skipHighPriority = false;
    bool m_backoffTriggered = false;
    bool m_armed = false;
    bool m_observe = false;
    bool m_observeClusterSubsided = false;
    int m_de1FaultCount = 0;
    int64_t m_windowStartMs = 0;
};
