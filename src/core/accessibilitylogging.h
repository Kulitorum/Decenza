#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Accessibility]: where a screen-reader announcement went,
// and TTS setup. Tiers and suffixes are in core/logtags.h.
//
//     [Accessibility][Route] path=platform isActive=true len=42
//     [Accessibility][Tts] engine ready, locale en_US
//
// "TalkBack says nothing here" and "it speaks twice" are answered only by these
// lines: an announcement reached the platform, went to the app's own TTS, or was
// dropped. The route is INFO so it shows in the view a user screenshots. Trust the
// route over any assumption about the reader: #1300's reporter ran TalkMan under
// TalkBack's class name.

#define A11Y_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qDebug)
#define A11Y_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qInfo)
#define A11Y_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qWarning)

#define A11Y_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qDebug)
#define A11Y_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qInfo)
#define A11Y_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_ACCESSIBILITY, tag, msg, qWarning)
