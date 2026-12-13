#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Network]: LAN reachability, the servers and relays, and the
// remote-access listener and tunnel. Tiers and suffixes are in core/logtags.h.
//
//     [Network][Reachability] LAN unreachable — no route to 192.168.10.0/24
//
// Separate from [Scale] and [DE1] because it sits beside them: a routing or
// permission failure filed under [Scale] sends a reader to the scale driver. The
// recurring case is macOS dropping an ad-hoc-signed build's LAN traffic while the
// internet still works, which presents as a WiFi scale that will not connect; the
// evidence is network-level (no local port ever bound).

#define NETWORK_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_NETWORK, tag, msg, qDebug)
#define NETWORK_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_NETWORK, tag, msg, qInfo)
#define NETWORK_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_NETWORK, tag, msg, qWarning)

#define NETWORK_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_NETWORK, tag, msg, qDebug)
#define NETWORK_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_NETWORK, tag, msg, qInfo)
#define NETWORK_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_NETWORK, tag, msg, qWarning)

#define NETWORK_DBG_STREAM(tag) \
    DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_NETWORK, tag, qDebug)
#define NETWORK_WARN_STREAM(tag) \
    DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_NETWORK, tag, qWarning)
