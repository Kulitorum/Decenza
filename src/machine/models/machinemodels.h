#pragma once

#include <QList>
#include <QString>

#include "machinemodel.h"
#include "usb/usbids.h"

// The one list of Decent's machines: the number register 0x80000C reports, the
// names that go with it, and how a machine is found over Bluetooth and USB.
namespace MachineModels {

inline constexpr int kDe1Pro = 3;

// The model for a reported number. 0 (not read yet) is a DE1.
const MachineModel& forNumber(int number);

// Shown in the version text and sent with shots uploaded to Decent. Empty for a
// number not in the list.
QString name(int number);

// One number for every machine with a name, for choosing what to simulate.
QList<int> numbers();

bool isMachineBluetoothName(const QString& name);

// The DE1's chip is SHARED with the Half Decent Scale (see usbhotplug.h). The Bengle's ids are
// those of any board built with the Raspberry Pi Pico SDK (Decaid usb_ids.dart), hence the name.
inline constexpr UsbId kUsbIds[] = {UsbIds::kCh9102, {0x2E8A, 0x000A, "Bengle"}};

}  // namespace MachineModels
