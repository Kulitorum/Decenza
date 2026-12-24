#pragma once

#include <QByteArray>
#include <QString>

#include "usb/usbhotplug.h"

/**
 * JNI bridge to one of the Android USB Host Java classes: AndroidUsbSerial (the DE1)
 * or AndroidUsbScale (the Half Decent Scale). Both share this static interface.
 *
 * On Android, QSerialPort/QSerialPortInfo cannot access USB serial devices:
 * - QSerialPortInfo reports VID=0 (sysfs paths restricted)
 * - QSerialPort can't open /dev/ttyACM0 (owned by radio:radio)
 *
 * On non-Android platforms, all methods are no-ops returning failure.
 */
class AndroidUsbBridge {
public:
    /** @param ids the devices this class may open. */
    template <int N>
    constexpr AndroidUsbBridge(const char* javaClass, const UsbId (&ids)[N])
        : m_javaClass(javaClass), m_ids(ids), m_idCount(N) {}

    bool hasDevice() const;
    bool hasPermission() const;

    /** Shows the system dialog. Non-blocking. */
    void requestPermission() const;

    /** "vendorId:productId:serialNumber"; the serial may be empty on some Android versions. */
    QString deviceInfo() const;

    /** Configures CDC-ACM serial (115200 8N1) and starts a Java read thread. */
    bool open() const;
    void close() const;
    bool isOpen() const;

    /** The other bridge has this same device open. The DE1 and the Half Decent Scale
     *  share USB id 0x1A86:0x55D3, and each side force-claims what it opens. */
    bool peerHasDeviceOpen() const;

    /** Returns bytes written or -1. */
    int write(const QByteArray& data) const;

    /** Everything the read thread accumulated since the last call. Thread-safe. */
    QByteArray readAvailable() const;
    QString lastError() const;

private:
    // Read only by the Android half.
    [[maybe_unused]] const char* m_javaClass;
    [[maybe_unused]] const UsbId* m_ids;
    [[maybe_unused]] int m_idCount;
};

inline constexpr AndroidUsbBridge androidUsbSerial{
    "io/github/kulitorum/decenza_de1/AndroidUsbSerial", MachineModels::kUsbIds};
inline constexpr AndroidUsbBridge androidUsbScale{
    "io/github/kulitorum/decenza_de1/AndroidUsbScale", kUsbScaleIds};
