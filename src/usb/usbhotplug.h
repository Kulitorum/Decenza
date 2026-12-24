#pragma once

#include <QObject>

#include "machine/models/machinemodels.h"
#include "usbids.h"

class UsbScaleManager;
class USBManager;

// Which manager(s) a hotplug event belongs to. NOT either/or: the Half Decent
// Scale ships with a CH9102, the same bridge chip the DE1 uses, so that id alone
// cannot tell them apart (observed on hardware: an HDS at vid=0x1a86 pid=0x55d3,
// serial HDS-900910).
//
// So an ambiguous id notifies both, and the protocol probes decide: each manager's
// pass gives up on a device that does not answer its own handshake.
inline constexpr UsbId kUsbScaleIds[] = {UsbIds::kCh340a, UsbIds::kCh340b, UsbIds::kCh9102};

inline bool usbIdMayBeScale(int vendorId, int productId)
{
    return usbIdIn(kUsbScaleIds, vendorId, productId, QString());
}
inline bool usbIdMayBeMachine(int vendorId, int productId, const QString& productName)
{
    return usbIdIn(MachineModels::kUsbIds, vendorId, productId, productName);
}

/**
 * Android USB attach/detach, delivered to the two USB managers.
 *
 * Not gated by the USB scanning setting — see Settings::usbSerialEnabled.
 *
 * A no-op on every other platform: Qt provides no hotplug at all. QSerialPortInfo
 * is not a QObject, and qtserialport contains no udev_monitor,
 * IOServiceAddMatchingNotification or WM_DEVICECHANGE (checked in
 * ~/Qt/6.11.2/Src/qtserialport). Desktop detection remains the poll.
 */
class UsbHotplug : public QObject
{
    Q_OBJECT

public:
    // Either manager may be null; it simply never receives events.
    static void start(UsbScaleManager* scaleManager, USBManager* de1Manager);

    // Safe if start() never ran, and safe to call twice.
    static void stop();
};
