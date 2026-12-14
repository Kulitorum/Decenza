#pragma once

#include <QtGlobal>

// Split out from SerialTransport so it can be tested at all: open() needs a real
// port, write() early-returns unless m_connected, and the threshold is a minute.
//
// A class rather than a free function: four mutually convertible parameters
// compile with the two durations swapped, and then warn on the FIRST write.
//
// serialtransport.h (INBOUND_STALE_MS) says why the threshold is what it is.
namespace SerialStall {

class Detector {
public:
    explicit Detector(qint64 thresholdMs) : m_thresholdMs(thresholdMs) {}

    // Arms from THIS moment, not the last inbound line, so a machine that NEVER
    // starts notifying is caught, not just one that stops.
    void arm(qint64 nowMs) {
        m_lastInboundMs = nowMs;
        m_armed = true;
        m_warned = false;
    }

    // Without this, a timestamp from before a close reads as a stall on reopen.
    void disarm() {
        m_armed = false;
        m_warned = false;
    }

    // True only on the line that ends a stall already warned about.
    bool noteInbound(qint64 nowMs) {
        m_lastInboundMs = nowMs;
        if (m_warned) {
            m_warned = false;
            return true;
        }
        return false;
    }

    // Call on every write; warns once per stall episode.
    bool shouldWarn(qint64 nowMs) {
        if (!m_armed || m_warned) return false;
        if (nowMs - m_lastInboundMs > m_thresholdMs) {
            m_warned = true;
            return true;
        }
        return false;
    }

    qint64 staleForMs(qint64 nowMs) const { return nowMs - m_lastInboundMs; }

private:
    qint64 m_thresholdMs;
    qint64 m_lastInboundMs = 0;
    bool m_armed = false;
    bool m_warned = false;
};

} // namespace SerialStall
