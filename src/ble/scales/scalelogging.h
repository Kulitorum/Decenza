#pragma once

#include "core/logcollapse.h"
#include "core/logtags.h"

#include <QByteArray>

#include <QDebug>
#include <QString>

// Logging helpers for [Scale]: drivers, transports and USB. Tiers and suffixes are
// in core/logtags.h. Refractometers share the transports but have their own marker
// (refractometers/refractometerlogging.h).
//
//     [Scale][BLE AcaiaScale] tare sent
//     [Scale][USB Scale] Probing cu.usbmodem1234
//
// SCALE_LOG/INFO/WARN(prefix, msg) are the BLE-driver shorthand, tagging
// "BLE <prefix>".

#define SCALE_LOG_TAGGED(tag, msg)  DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCALE, tag, msg, qDebug)
#define SCALE_INFO_TAGGED(tag, msg) DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCALE, tag, msg, qInfo)
#define SCALE_WARN_TAGGED(tag, msg) DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SCALE, tag, msg, qWarning)

#define SCALE_LOG_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCALE, tag, msg, qDebug)
#define SCALE_INFO_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCALE, tag, msg, qInfo)
#define SCALE_WARN_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SCALE, tag, msg, qWarning)

#define SCALE_LOG_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_SCALE, tag, msg, qDebug)
#define SCALE_INFO_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_SCALE, tag, msg, qInfo)
#define SCALE_WARN_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_SCALE, tag, msg, qWarning)

#define SCALE_LOG(prefix, msg)  SCALE_LOG_TAGGED("BLE " prefix, msg)
#define SCALE_INFO(prefix, msg) SCALE_INFO_TAGGED("BLE " prefix, msg)
#define SCALE_WARN(prefix, msg) SCALE_WARN_TAGGED("BLE " prefix, msg)

// ---- Undecoded frames --------------------------------------------------

// The line to log for a frame shape the driver did not decode, or a null QString
// when the caller must stay silent. The caller logs it with its own tag.
//
//   - Raw hex on the first sighting of a shape only: a volatile payload in repeat
//     lines defeats a text-keyed suppressor (de1app 3abea2fb: 589 lines of a
//     597-line log, from a once-per-second event).
//   - At most kMaxFrameShapes shapes per run: a corrupted command byte varies the
//     key, so past the cap every new shape folds into one key. Live lines and
//     flushed run summaries are then each bounded by kMaxFrameShapes + 1.
inline constexpr int kMaxFrameShapes = 4;

inline QString scaleFrameShapeLine(LogCollapse& collapse, const QString& shape,
                                   const QByteArray& data, qint64 nowMs) {
    const bool capped = collapse.keyCount() >= kMaxFrameShapes && !collapse.hasKey(shape);
    const QString key = capped ? QStringLiteral("Further undecoded frame shapes") : shape;
    if (!collapse.shouldLog(key, key, nowMs, nullptr))
        return {};
    return QStringLiteral("%1: %2").arg(key, QString::fromLatin1(data.toHex(' ')));
}
