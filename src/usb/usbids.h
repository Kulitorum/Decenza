#pragma once

// The USB-serial chips Decent hardware enumerates with, each written once. Which
// device uses which is MachineModels::kUsbIds and kUsbScaleIds.
struct UsbId {
    int vendorId;
    int productId;

    friend constexpr bool operator==(const UsbId& a, const UsbId& b)
    {
        return a.vendorId == b.vendorId && a.productId == b.productId;
    }
};

namespace UsbIds {
inline constexpr UsbId kCh340a{0x1A86, 0x7522};
inline constexpr UsbId kCh340b{0x1A86, 0x7523};
inline constexpr UsbId kCh9102{0x1A86, 0x55D3};
}  // namespace UsbIds

template <int N>
constexpr bool usbIdIn(const UsbId& id, const UsbId (&ids)[N])
{
    for (const UsbId& candidate : ids) {
        if (candidate == id) return true;
    }
    return false;
}
