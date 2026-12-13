#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Equipment]: the grinder, basket and puck prep a shot was
// pulled on. Tiers and suffixes are in core/logtags.h.
//
//     [Equipment][Identity] package 4 edit applied in place (enrichment - filled in a component that was empty)
//     [Equipment][Merge] package 7 folded into 4 and deleted - 213 shots, 1 recipes moved
//     [Equipment][Census] 1124 shot(s), 1102 attributed to a grinder package, 22 not
//
// (Copied from the format strings, so a grep finds the real line.)
//
// "The app thinks I have a new grinder" and "my grind history vanished" are one
// event. Identity is copy-on-write: an edit applies in place, forks a new package,
// or merges into an existing one, and a fork detaches shot history because grinder
// calibration matches on model AND burrs while dial-in grouping keys on
// equipment_id (#1713). The INFO line naming which branch ran is the point of the
// marker. Not under a device marker: no package owns a transport.

#define EQUIP_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qDebug)
#define EQUIP_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qInfo)
#define EQUIP_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qWarning)

#define EQUIP_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qDebug)
#define EQUIP_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qInfo)
#define EQUIP_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_EQUIPMENT, tag, msg, qWarning)
