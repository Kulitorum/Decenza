#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Font]: which bundled families registered and which text
// fell back to a platform font. Tiers are in core/logtags.h.
//
//     [Font][Bundled] Registered Decenza Sans (4 faces)
//     [Font][Fallback] "Profile" fell back to a platform family
//
// Rendering bugs arrive as "the buttons are clipped in Japanese" or a missing
// ligature (#1537), and the first question is which family resolved. The bundled
// family covers Latin, Greek and Cyrillic only, so in CJK, Arabic, Hebrew,
// Devanagari and Thai every glyph is a platform fallback. Stderr only: font setup
// runs before any object with a logMessage signal exists.

#define FONT_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_FONT, tag, msg, qDebug)
#define FONT_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_FONT, tag, msg, qInfo)
#define FONT_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_FONT, tag, msg, qWarning)
