#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Screensaver]. Tiers and suffixes are in core/logtags.h.
//
//     [Screensaver][Brightness] Saved original brightness 0.72
//     [Screensaver][Video] Playlist exhausted, restarting from first item
//
// The screensaver is three mechanisms that fail independently (the idle timer,
// brightness save and restore, video playback), and "the screen went dark
// mid-shot" does not say which. Brightness is saved on the first dim, restored on
// wake, and persisted to NSUserDefaults so a crash while dimmed recovers on the
// next launch; "stuck dim" turns on which of those three happened.

#define SCREENSAVER_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qDebug)
#define SCREENSAVER_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qInfo)
#define SCREENSAVER_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qWarning)

#define SCREENSAVER_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qDebug)
#define SCREENSAVER_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qInfo)
#define SCREENSAVER_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCREENSAVER, tag, msg, qWarning)
