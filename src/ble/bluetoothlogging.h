#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Bluetooth], the local radio as distinct from the devices on
// it. Tiers are in core/logtags.h.
//
//     [Bluetooth][BLEManager] adapter recovered — re-arming DE1 + scale reconnect
//     [Bluetooth][Capability] CAP_NET_ADMIN missing — BLE connects to ...
//
// Separate from [Scale] and [DE1] because the adapter is beneath both: a radio
// that is off or wedged is not a scale fault, and filing it there sends a reader
// to the wrong file. These _TAGGED names write stderr only: nothing here has a
// logMessage signal.
#define BT_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_BLUETOOTH, tag, msg, qDebug)
#define BT_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_BLUETOOTH, tag, msg, qInfo)
#define BT_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_BLUETOOTH, tag, msg, qWarning)
