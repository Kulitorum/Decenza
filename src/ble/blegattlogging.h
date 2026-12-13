#pragma once

#include "bluetoothlogging.h"

// The GATT queue's log helpers: [Bluetooth][GattQueue], not [DE1] or [Scale],
// because the queue sits beneath every device. A DE1 write delayed because a
// refractometer held the slot is neither device's fault. In a header because both
// the queue and the transport base that submits to it log these lines.
#define GQ_LOG(msg)  BT_LOG_TAGGED("GattQueue", msg)
#define GQ_INFO(msg) BT_INFO_TAGGED("GattQueue", msg)
#define GQ_WARN(msg) BT_WARN_TAGGED("GattQueue", msg)
