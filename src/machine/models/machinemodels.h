#pragma once

#include <QString>

#include "machinemodel.h"
#include "usb/usbids.h"

// The one list of Decent's machines: the number register 0x80000C reports, the
// names that go with it, and how a machine is found over Bluetooth and USB.
namespace MachineModels {

// The model for a reported number. 0 (not read yet) is a DE1.
const MachineModel& forNumber(int number);

// Empty for a number not in the list.
QString name(int number);
// The model string Decent's shot upload carries, "" where it carries none.
QString uploadName(int number);

bool isMachineBluetoothName(const QString& name);

// The DE1's chip is SHARED with the Half Decent Scale (see usbhotplug.h).
inline constexpr UsbId kUsbIds[] = {UsbIds::kCh9102};

}  // namespace MachineModels
