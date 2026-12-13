#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [DE1]: the machine, its BLE and serial transports, and USB
// discovery. Tiers and suffixes are in core/logtags.h.
//
//     [DE1][BLE] Connecting to DE1 at 1C:9D:C2:...
//     [DE1][USB] Probing port cu.usbmodem1234 VID:1a86 PID:55d3 sysLoc:...
//     [DE1][Serial] Port opened: cu.usbmodem1234 (115200 8N1)
//
// The machine talks constantly (per-frame telemetry, per-write acks), so almost
// everything here is DEBUG. INFO is the story: found, connecting, connected,
// dropped, service discovery, firmware and serial identity, permissions, transport.

#define DE1_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_DE1, tag, msg, qDebug)
#define DE1_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_DE1, tag, msg, qInfo)
#define DE1_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_DE1, tag, msg, qWarning)

#define DE1_LOG_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_DE1, tag, msg, qDebug)
#define DE1_INFO_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_DE1, tag, msg, qInfo)
#define DE1_WARN_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_DE1, tag, msg, qWarning)
