#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Refractometer], the DiFluid R1/R2. Tiers and suffixes are
// in core/logtags.h.
//
//     [Refractometer][BLE DiFluidR2] measurement 8.42 %TDS
//
// Separate from [Scale] although they share its BLE transports and connections
// view: wrong TDS and wrong weight are diagnosed from different lines. The
// transports keep [Scale], so an investigation reads [Refractometer] for the
// instrument and [Scale] for the link beneath it.

#define REFRACTOMETER_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qDebug)
#define REFRACTOMETER_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qInfo)
#define REFRACTOMETER_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qWarning)

#define REFRACTOMETER_LOG_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qDebug)
#define REFRACTOMETER_INFO_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qInfo)
#define REFRACTOMETER_WARN_STDERR_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qWarning)

#define REFRACTOMETER_LOG_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qDebug)
#define REFRACTOMETER_INFO_STDERR_DYN(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR_DYN(DECENZA_LOG_MARKER_REFRACTOMETER, tag, msg, qInfo)

// BLE-driver shorthand, matching SCALE_LOG's "BLE <x>" tagging.
#define REFRACTOMETER_LOG(prefix, msg)  REFRACTOMETER_LOG_TAGGED("BLE " prefix, msg)
#define REFRACTOMETER_INFO(prefix, msg) REFRACTOMETER_INFO_TAGGED("BLE " prefix, msg)
#define REFRACTOMETER_WARN(prefix, msg) REFRACTOMETER_WARN_TAGGED("BLE " prefix, msg)
