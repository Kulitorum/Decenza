#pragma once

#include <QByteArray>
#include <QString>

/**
 * JNI bridge to the AndroidUsbSerial Java class (Android USB Host API).
 *
 * On Android, QSerialPort/QSerialPortInfo cannot access USB serial devices:
 * - QSerialPortInfo reports VID=0 (sysfs paths restricted)
 * - QSerialPort can't open /dev/ttyACM0 (owned by radio:radio)
 *
 * On non-Android platforms, all methods are no-ops returning failure.
 */
class AndroidUsbHelper {
public:
    static bool hasDevice();
    static bool hasPermission();

    /** Shows the system dialog. Non-blocking. */
    static void requestPermission();

    /** "vendorId:productId:serialNumber"; the serial may be empty on some Android versions. */
    static QString deviceInfo();

    /** Configures CDC-ACM serial (115200 8N1) and starts a Java read thread. */
    static bool open();
    static void close();
    static bool isOpen();

    /** Returns bytes written or -1. */
    static int write(const QByteArray& data);

    /** Everything accumulated since the last call. Thread-safe. */
    static QByteArray readAvailable();
    static QString lastError();
};
