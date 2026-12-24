package io.github.kulitorum.decenza_de1;

import android.content.Context;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;

/**
 * Finds an attached USB device by the ids C++ passes in (src/usb/androidusbbridge.h), among
 * those device_filter.xml declares. Only that file has the product names.
 */
final class UsbDeviceFinder {

    private UsbDeviceFinder() {}

    /** @param ids vendor id, product id, vendor id, product id, ... */
    static UsbDevice find(Context context, int[] ids) {
        UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
        if (manager == null) return null;

        for (UsbDevice device : manager.getDeviceList().values()) {
            if (!UsbHotplugReceiver.isSupported(context, device)) continue;
            for (int i = 0; i + 1 < ids.length; i += 2) {
                if (device.getVendorId() == ids[i] && device.getProductId() == ids[i + 1]) {
                    return device;
                }
            }
        }
        return null;
    }
}
