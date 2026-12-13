#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [SAW], stop-at-weight: the stop decision, the settling pass
// after it, the per-(profile, scale) learning store, and the weight worker. Tiers
// and suffixes are in core/logtags.h.
//
//     [SAW][Timing] Stop triggered: weight=35.8 flow=1.21 target=36.0
//     [SAW][Worker] Scale oscillation detected (weight=-12.97 g)
//     [SAW][Learning] Outlier rejected: drip=8.2 g
//
// Separate from [Scale], which answers whether the readings arrived and were
// right. [SAW] answers whether, given those readings, the shot stopped in the
// right place and learning applies the right correction: a different fault, in
// different code. The stop and what the shot settled at are INFO, once per shot;
// per-sample settling and model inputs are DEBUG.

#define SAW_LOG_TAGGED(tag, msg)  DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SAW, tag, msg, qDebug)
#define SAW_INFO_TAGGED(tag, msg) DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SAW, tag, msg, qInfo)
#define SAW_WARN_TAGGED(tag, msg) DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_SAW, tag, msg, qWarning)

#define SAW_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SAW, tag, msg, qDebug)
#define SAW_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SAW, tag, msg, qInfo)
#define SAW_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_SAW, tag, msg, qWarning)
