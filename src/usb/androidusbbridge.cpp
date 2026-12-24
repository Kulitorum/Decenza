#include "usb/androidusbbridge.h"

#ifdef Q_OS_ANDROID

#include <QJniObject>
#include <QJniEnvironment>
#include <QList>

// A missing class or a Java exception yields false/empty: QJniObject clears any pending
// exception before returning (qjniobject.h:146-149, Qt 6.12.1).

namespace {
QJniObject getContext()
{
    return QJniObject::callStaticObjectMethod(
        "org/qtproject/qt/android/QtNative",
        "getContext",
        "()Landroid/content/Context;");
}

// vendor id, product id, vendor id, product id, ... (UsbDeviceFinder.java)
QJniObject toJavaIds(const UsbId* ids, int count)
{
    QList<jint> flat;
    for (int i = 0; i < count; ++i) flat << ids[i].vendorId << ids[i].productId;

    QJniEnvironment env;
    const jsize size = static_cast<jsize>(flat.size());
    jintArray array = env->NewIntArray(size);
    env->SetIntArrayRegion(array, 0, size, flat.constData());
    return QJniObject::fromLocalRef(array);
}
} // anonymous namespace

bool AndroidUsbBridge::hasDevice() const
{
    QJniObject ctx = getContext();
    if (!ctx.isValid()) return false;

    return QJniObject::callStaticMethod<jboolean>(
        m_javaClass, "hasDevice",
        "(Landroid/content/Context;[I)Z",
        ctx.object(), toJavaIds(m_ids, m_idCount).object());
}

bool AndroidUsbBridge::hasPermission() const
{
    QJniObject ctx = getContext();
    if (!ctx.isValid()) return false;

    return QJniObject::callStaticMethod<jboolean>(
        m_javaClass, "hasPermission",
        "(Landroid/content/Context;[I)Z",
        ctx.object(), toJavaIds(m_ids, m_idCount).object());
}

void AndroidUsbBridge::requestPermission() const
{
    QJniObject ctx = getContext();
    if (!ctx.isValid()) return;

    QJniObject::callStaticMethod<void>(
        m_javaClass, "requestPermission",
        "(Landroid/content/Context;[I)V",
        ctx.object(), toJavaIds(m_ids, m_idCount).object());
}

QString AndroidUsbBridge::deviceInfo() const
{
    QJniObject ctx = getContext();
    if (!ctx.isValid()) return {};

    QJniObject result = QJniObject::callStaticObjectMethod(
        m_javaClass, "getDeviceInfo",
        "(Landroid/content/Context;[I)Ljava/lang/String;",
        ctx.object(), toJavaIds(m_ids, m_idCount).object());

    return result.isValid() ? result.toString() : QString();
}

bool AndroidUsbBridge::open() const
{
    QJniObject ctx = getContext();
    if (!ctx.isValid()) return false;

    return QJniObject::callStaticMethod<jboolean>(
        m_javaClass, "open",
        "(Landroid/content/Context;[I)Z",
        ctx.object(), toJavaIds(m_ids, m_idCount).object());
}

void AndroidUsbBridge::close() const
{
    QJniObject::callStaticMethod<void>(m_javaClass, "close", "()V");
}

bool AndroidUsbBridge::isOpen() const
{
    return QJniObject::callStaticMethod<jboolean>(m_javaClass, "isOpen", "()Z");
}

bool AndroidUsbBridge::peerHasDeviceOpen() const
{
    const AndroidUsbBridge& peer = (this == &androidUsbSerial) ? androidUsbScale : androidUsbSerial;
    return peer.isOpen() && peer.deviceInfo() == deviceInfo();
}

int AndroidUsbBridge::write(const QByteArray& data) const
{
    QJniEnvironment env;

    jbyteArray jarray = env->NewByteArray(static_cast<jsize>(data.size()));
    if (!jarray) return -1;

    env->SetByteArrayRegion(jarray, 0, static_cast<jsize>(data.size()),
                            reinterpret_cast<const jbyte*>(data.constData()));

    jint result = QJniObject::callStaticMethod<jint>(
        m_javaClass, "write", "([B)I", jarray);

    env->DeleteLocalRef(jarray);
    return static_cast<int>(result);
}

QByteArray AndroidUsbBridge::readAvailable() const
{
    QJniEnvironment env;

    QJniObject result = QJniObject::callStaticObjectMethod(
        m_javaClass, "readAvailable", "()[B");
    if (!result.isValid()) return {};

    jbyteArray jarray = result.object<jbyteArray>();
    if (!jarray) return {};

    jsize len = env->GetArrayLength(jarray);
    if (len <= 0) return {};

    QByteArray data(len, Qt::Uninitialized);
    env->GetByteArrayRegion(jarray, 0, len,
                            reinterpret_cast<jbyte*>(data.data()));
    return data;
}

QString AndroidUsbBridge::lastError() const
{
    QJniObject result = QJniObject::callStaticObjectMethod(
        m_javaClass, "getLastError", "()Ljava/lang/String;");

    return result.isValid() ? result.toString() : QStringLiteral("JNI error");
}

#else // !Q_OS_ANDROID — stub implementations

bool AndroidUsbBridge::hasDevice() const       { return false; }
bool AndroidUsbBridge::hasPermission() const   { return false; }
void AndroidUsbBridge::requestPermission() const {}
QString AndroidUsbBridge::deviceInfo() const   { return {}; }
bool AndroidUsbBridge::open() const            { return false; }
void AndroidUsbBridge::close() const           {}
bool AndroidUsbBridge::isOpen() const          { return false; }
bool AndroidUsbBridge::peerHasDeviceOpen() const { return false; }
int AndroidUsbBridge::write(const QByteArray&) const { return -1; }
QByteArray AndroidUsbBridge::readAvailable() const   { return {}; }
QString AndroidUsbBridge::lastError() const    { return QStringLiteral("Not Android"); }

#endif // Q_OS_ANDROID
