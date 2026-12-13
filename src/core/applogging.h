#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [App]: what Decenza does for itself rather than to the
// machine. Tiers and suffixes are in core/logtags.h.
//
//     [App][Update]  current= 2.0.4 build= 3566 latest= 2.0.4 newer= false
//     [App][Weather] Fetching weather for 39.6 -104.9 using NWS
//
// Add a tag here rather than a new marker for anything of this kind. Promote one
// to its own marker only when its lines are retrieved as a group often enough that
// filtering [App] by tag stops being good enough.

#define APP_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_APP, tag, msg, qDebug)
#define APP_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_APP, tag, msg, qInfo)
#define APP_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_APP, tag, msg, qWarning)

#define APP_DBG_STREAM(tag) \
    DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_APP, tag, qDebug)
#define APP_INFO_STREAM(tag) \
    DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_APP, tag, qInfo)
#define APP_WARN_STREAM(tag) \
    DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_APP, tag, qWarning)
