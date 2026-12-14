#pragma once

#include <QByteArray>
#include <QString>

/**
 * JNI bridge to the AndroidUsbScale Java class: AndroidUsbHelper for the Half
 * Decent Scale. On non-Android platforms, all methods are no-ops returning failure.
 */
class AndroidUsbScaleHelper {
public:
    static bool hasDevice();
    static bool hasPermission();

    /** Shows the system dialog. Non-blocking. */
    static void requestPermission();

    /** "vendorId:productId:serialNumber". */
    static QString deviceInfo();

    /** Configures CDC-ACM serial (115200 8N1). */
    static bool open();
    static void close();
    static bool isOpen();

    /** Returns bytes written or -1. */
    static int write(const QByteArray& data);

    /** Everything accumulated since the last call. */
    static QByteArray readAvailable();
    static QString lastError();
};
