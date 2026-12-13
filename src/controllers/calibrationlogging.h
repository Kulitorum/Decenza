#pragma once

#include "../core/logtags.h"

// Logging helpers for [Calibration]. Tiers are in core/logtags.h.
//
// Two subsystems share the marker and are told apart by tag: auto flow calibration
// ("AutoFlow", …) and sensor calibration ("Sensor" for the A012 path, "Wizard" for
// the capture controller). A user asking "why did my calibration change" does not
// know which one they mean, and one marker returns both.
//
// Outcomes are CAL_INFO, not only faults: the multiplier changing and from what to
// what, a batch landing inside the deadband, a profile's windows being rejected.
// They answer "why does it never change". Which window was picked and one shot's
// ideal are CAL_DETAIL. Stream forms only: these sites interleave five or six
// values apiece.
#define CAL_DETAIL(tag) DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_CALIBRATION, tag, qDebug)
#define CAL_INFO(tag)   DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_CALIBRATION, tag, qInfo)
#define CAL_WARN(tag)   DECENZA_SUBSYS_STREAM(DECENZA_LOG_MARKER_CALIBRATION, tag, qWarning)
