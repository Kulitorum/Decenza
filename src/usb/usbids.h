#pragma once

#include <QLatin1String>
#include <QString>

// The USB-serial chips Decent hardware enumerates with, each written once. Which
// device uses which is MachineModels::kUsbIds and kUsbScaleIds.
struct UsbId {
    int vendorId;
    int productId;
    // Set only where other makers' products share the numbers: the device must have this name too.
    const char* productName = nullptr;
};

namespace UsbIds {
inline constexpr UsbId kCh340a{0x1A86, 0x7522};
inline constexpr UsbId kCh340b{0x1A86, 0x7523};
inline constexpr UsbId kCh9102{0x1A86, 0x55D3};
}  // namespace UsbIds

// Without a name, or with a generic one, the numbers alone decide and the caller's probe tells:
// Windows can give the driver's text, "USB Serial Device", and de1app says a Bengle reports
// "USB Serial" (usb/usb.tcl). Decaid accepts the same names (serialProbeAllowsProductName).
template <int N>
bool usbIdIn(const UsbId (&ids)[N], int vendorId, int productId, const QString& productName)
{
    for (const UsbId& id : ids) {
        if (id.vendorId == vendorId && id.productId == productId
            && (!id.productName || productName.isEmpty()
                || productName.contains(QLatin1String("Serial"))
                || productName == QLatin1String(id.productName)))
            return true;
    }
    return false;
}
