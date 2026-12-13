#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Theme]: themes, colours, backgrounds and per-role font
// sizes. Tiers and suffixes are in core/logtags.h.
//
//     [Theme][Background] Preset "Espresso" applied
//     [Theme][Overrides] Clamped timerSize 100000 -> 120
//
// Separate from [Font]: text that looks wrong is either a SIZE the user chose (an
// override stored, clamped or rejected, in settings_theme.cpp) or a FAMILY the
// platform substituted ([Font], registered in main.cpp).

#define THEME_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_THEME, tag, msg, qDebug)
#define THEME_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_THEME, tag, msg, qInfo)
#define THEME_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_THEME, tag, msg, qWarning)

#define THEME_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_THEME, tag, msg, qDebug)
#define THEME_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_THEME, tag, msg, qInfo)
#define THEME_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_THEME, tag, msg, qWarning)
