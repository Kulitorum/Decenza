#include "corebluetoothscalebletransport.h"

#include "ble/scales/scalelogging.h"

#include <QDebug>
#include <QMetaObject>

#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
#import <Foundation/Foundation.h>
#import <CoreBluetooth/CoreBluetooth.h>

// ARC compatibility macros
#if __has_feature(objc_arc)
  #define CB_RETAIN(x) (x)
  #define CB_RELEASE(x) do {} while(0)
#else
  #define CB_RETAIN(x) [(x) retain]
  #define CB_RELEASE(x) do { if(x) [(x) release]; } while(0)
#endif

#endif

// ---------- helpers ----------
static inline QString uuidKey(const QBluetoothUuid& s, const QBluetoothUuid& c) {
    return s.toString() + "|" + c.toString();
}

#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
static inline NSString* qsToNs(const QString& s) {
    QByteArray u8 = s.toUtf8();
    return [NSString stringWithUTF8String:u8.constData()];
}

static inline QString nsToQs(NSString* s) {
    return s ? QString::fromUtf8([s UTF8String]) : QString();
}

// CoreBluetooth often gives 16-bit UUID strings like "FF11"
static inline QBluetoothUuid cbUuidToQt(CBUUID* uuid) {
    QString s = nsToQs(uuid.UUIDString).trimmed();
    s.remove('{').remove('}');

    if (s.size() == 4) {
        bool ok = false;
        quint16 v = s.toUShort(&ok, 16);
        if (ok) return QBluetoothUuid(v);
    }
    return QBluetoothUuid(s);
}

// For queued lambdas, which must not hold ObjC objects.
static inline QBluetoothUuid uuidFromString(const QString& str) {
    QString s = str.trimmed();
    s.remove('{').remove('}');

    if (s.size() == 4) {
        bool ok = false;
        quint16 v = s.toUShort(&ok, 16);
        if (ok) return QBluetoothUuid(v);
    }
    return QBluetoothUuid(s);
}

static inline int cbPropsToQtProps(CBCharacteristicProperties p) {
    int out = 0;
    if (p & CBCharacteristicPropertyBroadcast) out |= 0x01;
    if (p & CBCharacteristicPropertyRead) out |= 0x02;
    if (p & CBCharacteristicPropertyWriteWithoutResponse) out |= 0x04;
    if (p & CBCharacteristicPropertyWrite) out |= 0x08;
    if (p & CBCharacteristicPropertyNotify) out |= 0x10;
    if (p & CBCharacteristicPropertyIndicate) out |= 0x20;
    if (p & CBCharacteristicPropertyAuthenticatedSignedWrites) out |= 0x40;
    if (p & CBCharacteristicPropertyExtendedProperties) out |= 0x80;
    return out;
}

@class CBDelegateProxy;

struct CoreBluetoothScaleBleTransport::Impl {
    CoreBluetoothScaleBleTransport* q = nullptr;

    CBCentralManager* mgr = nullptr;
    CBDelegateProxy*  del = nullptr;
    CBPeripheral*     periph = nullptr;

    bool connected = false;
    // Between connectPeripheral: and didConnectPeripheral: the platform holds the
    // connection slot with NO timeout. See isConnecting().
    bool pendingConnect = false;
    QString disconnectingUuid;
    bool servicesDiscovered = false;  // Prevent re-discovery loops
    // The characteristic a queued READ is outstanding for, so a notification on
    // it can be told from its response.
    QBluetoothUuid readKeyInFlight;
    bool isValid = true;  // Set to false when transport is being destroyed

    QString targetName;
    QString targetUuidString;

    QHash<QBluetoothUuid, CBService*> services;
    QHash<QString, CBCharacteristic*> chars;
    QSet<QBluetoothUuid> charsDiscoveredForService;

    void log(const QString& m) { if (q && isValid) q->log(m); }

    // Shared-GATT-queue forwarders: the ObjC delegate cannot reach
    // ScaleBleTransport's protected members; nested Impl can.
    // CoreBluetooth cannot tell a read response from a notification, so the
    // transport records which kind it asked for.
    bool readInFlight(const QBluetoothUuid& key) const {
        return q && isValid && q->heldGattKey() == key && readKeyInFlight == key;
    }
    // readKeyInFlight is cleared by onGattSlotReleased(), not here.
    void queueSucceeded() { if (q && isValid) q->completeGattOperation(); }
    void queueSucceeded(const QBluetoothUuid& key) { if (q && isValid) q->completeGattOperation(key); }
    void queueFailed() { if (q && isValid) q->failGattOperation(); }
    void queueReleased() { if (q && isValid) q->releaseGattQueue(); }

    void clearCaches() {
        services.clear();
        chars.clear();
        charsDiscoveredForService.clear();
        servicesDiscovered = false;
    }

    void cacheServices() {
        services.clear();
        if (!periph) return;

        for (CBService* s in periph.services) {
            QBluetoothUuid qs = cbUuidToQt(s.UUID);
            services.insert(qs, s);
        }
        servicesDiscovered = true;
    }

    void cache() {
        services.clear();
        chars.clear();
        if (!periph) return;

        for (CBService* s in periph.services) {
            QBluetoothUuid qs = cbUuidToQt(s.UUID);
            services.insert(qs, s);

            for (CBCharacteristic* c in s.characteristics) {
                QBluetoothUuid qc = cbUuidToQt(c.UUID);
                chars.insert(uuidKey(qs, qc), c);
            }
        }
        servicesDiscovered = true;
    }

    CBService* findService(const QBluetoothUuid& su) const {
        return services.value(su, nullptr);
    }

    CBCharacteristic* findChar(const QBluetoothUuid& su, const QBluetoothUuid& cu) const {
        return chars.value(uuidKey(su, cu), nullptr);
    }

    // A write/read to a stale CBPeripheral during a Resetting/PoweredOff
    // transition crashes inside CoreBluetooth (#1405: the scale heartbeat kept
    // firing through an adapter reset). CB may NOT deliver didDisconnectPeripheral
    // for an adapter-state change, so `connected` can stay stale; guard on the
    // live CB state.
    bool readyForIO() const {
        return isValid && mgr && periph
            && mgr.state == CBManagerStatePoweredOn
            && periph.state == CBPeripheralStateConnected;
    }
};

@interface CBDelegateProxy : NSObject<CBCentralManagerDelegate, CBPeripheralDelegate>
@property (nonatomic, assign) CoreBluetoothScaleBleTransport::Impl* impl;
@end

@implementation CBDelegateProxy

- (void)centralManagerDidUpdateState:(CBCentralManager *)central {
    Q_UNUSED(central);

    auto* d = self.impl;
    if (!d) return;

    // Copy state value NOW, before queuing (don't capture ObjC pointer)
    int state = (int)central.state;
    QMetaObject::invokeMethod(d->q, [d, state]{
        if (!d->isValid) return;
        d->log(QString("Central state=%1").arg(state));

        if (state == CBManagerStatePoweredOn) {
            if ((!d->targetName.isEmpty() || !d->targetUuidString.isEmpty()) && !d->periph) {
                d->log("PoweredOn: attempting connect now");
                d->q->connectToDevice(d->targetUuidString, d->targetName);
            }
        } else if ((d->connected || d->pendingConnect || !d->disconnectingUuid.isEmpty()) &&
                   (state == CBManagerStatePoweredOff ||
                    state == CBManagerStateUnsupported ||
                    state == CBManagerStateUnauthorized)) {
            // Terminal adapter loss: CB does NOT deliver didDisconnectPeripheral
            // for an adapter-state change, so synthesize the disconnect, or the
            // scale never reconnects after Bluetooth is toggled back on.
            //
            // Not for the transient Resetting/Unknown states: that would bounce
            // the scale mid-shot (#1176). readyForIO() is what prevents the #1405
            // crash there; an escalation to PoweredOff lands here.
            d->connected = false;
            d->pendingConnect = false;
            d->disconnectingUuid.clear();
            d->clearCaches();
            d->queueReleased();
            d->log(QString("Central state=%1 (terminal) — treating as disconnect").arg(state));
            emit d->q->disconnected();
        }
    }, Qt::QueuedConnection);
}

- (void)centralManager:(CBCentralManager *)central
 didDiscoverPeripheral:(CBPeripheral *)peripheral
     advertisementData:(NSDictionary<NSString *,id> *)advertisementData
                  RSSI:(NSNumber *)RSSI
{
    Q_UNUSED(advertisementData);
    Q_UNUSED(RSSI);

    auto* d = self.impl;
    if (!d) return;

    QString pname = nsToQs(peripheral.name);
    QString pid   = nsToQs(peripheral.identifier.UUIDString);

    bool match = false;
    if (!d->targetUuidString.isEmpty())
        match = (pid.compare(d->targetUuidString, Qt::CaseInsensitive) == 0);

    if (!match && !d->targetName.isEmpty())
        match = (pname == d->targetName) || pname.startsWith(d->targetName);

    if (!match) return;

    // Already on the main queue (the manager's dispatch queue), so CB calls go inline.
    d->log(QString("Found target peripheral: %1 (%2)").arg(pname, pid));

    if (central.isScanning) [central stopScan];

    CB_RELEASE(d->periph);
    d->periph = CB_RETAIN(peripheral);
    d->periph.delegate = d->del;

    d->pendingConnect = true;
    [central connectPeripheral:d->periph options:nil];
}

- (void)centralManager:(CBCentralManager *)central didConnectPeripheral:(CBPeripheral *)peripheral {
    Q_UNUSED(central);
    Q_UNUSED(peripheral);

    auto* d = self.impl;
    if (!d) return;

    // No auto-discovery: the scale calls discoverServices() when ready, which
    // avoids duplicate discoveries.
    const QString identifier = nsToQs(peripheral.identifier.UUIDString);
    QMetaObject::invokeMethod(d->q, [d, identifier]{
        if (!d->isValid || !d->periph || !d->disconnectingUuid.isEmpty()
            || identifier != nsToQs(d->periph.identifier.UUIDString)) return;
        d->pendingConnect = false;
        d->connected = true;
        d->log("Connected!");
        emit d->q->connected();
    }, Qt::QueuedConnection);
}

- (void)centralManager:(CBCentralManager *)central
didDisconnectPeripheral:(CBPeripheral *)peripheral
                 error:(NSError *)error
{
    Q_UNUSED(central);
    Q_UNUSED(peripheral);

    auto* d = self.impl;
    if (!d) return;

    QString reason = error ? nsToQs(error.localizedDescription) : QString("disconnected");
    const QString identifier = nsToQs(peripheral.identifier.UUIDString);
    QMetaObject::invokeMethod(d->q, [d, reason, identifier]{
        if (!d->isValid) return;
        if (d->periph && identifier != nsToQs(d->periph.identifier.UUIDString)) return;
        if (!d->periph && identifier != d->disconnectingUuid) return;
        d->disconnectingUuid.clear();
        d->pendingConnect = false;
        d->connected = false;
        d->clearCaches();
        // A dead link must not hold the radio for every other device, and this
        // transport's queued work must not reach the next connection.
        d->queueReleased();
        d->log(QString("Disconnected: %1").arg(reason));
        emit d->q->disconnected();
    }, Qt::QueuedConnection);
}

- (void)centralManager:(CBCentralManager *)central
 didFailToConnectPeripheral:(CBPeripheral *)peripheral
                 error:(NSError *)error
{
    Q_UNUSED(central);
    auto* d = self.impl;
    if (!d) return;
    const QString identifier = nsToQs(peripheral.identifier.UUIDString);
    const QString reason = error ? nsToQs(error.localizedDescription) : QStringLiteral("Connection failed");
    QMetaObject::invokeMethod(d->q, [d, identifier, reason] {
        if (!d->isValid) return;
        if (d->periph && identifier != nsToQs(d->periph.identifier.UUIDString)) return;
        if (!d->periph && identifier != d->disconnectingUuid) return;
        d->disconnectingUuid.clear();
        d->pendingConnect = false;
        d->connected = false;
        d->queueReleased();
        emit d->q->error(reason);
        emit d->q->disconnected();
    }, Qt::QueuedConnection);
}

- (void)peripheral:(CBPeripheral *)peripheral didDiscoverServices:(NSError *)error {
    auto* d = self.impl;
    if (!d) return;

    // Already processed: still terminal for the operation, or it holds the
    // shared radio for the full 20 s discovery timeout.
    if (d->servicesDiscovered) {
        QMetaObject::invokeMethod(d->q, [d]{
            if (d->isValid) d->queueSucceeded();
        }, Qt::QueuedConnection);
        return;
    }

    QString errorMsg = error ? nsToQs(error.localizedDescription) : QString();

    if (!error) {
        d->cacheServices();  // This also sets servicesDiscovered = true
    }

    QList<QString> serviceUuids;
    if (!error && peripheral.services) {
        for (CBService* s in peripheral.services) {
            serviceUuids.append(nsToQs(s.UUID.UUIDString));
        }
    }

    // No characteristic discovery here: drivers call discoverCharacteristics()
    // from servicesDiscoveryFinished(), inside the shared queue (#1819).

    QMetaObject::invokeMethod(d->q, [d, errorMsg, serviceUuids]{
        if (!d->isValid) return;
        if (!errorMsg.isEmpty()) {
            d->queueFailed();
            emit d->q->error(QString("Service discovery error: %1").arg(errorMsg));
            return;
        }

        d->queueSucceeded();

        d->log(QString("Discovered %1 services").arg(serviceUuids.size()));

        for (const QString& uuidStr : serviceUuids) {
            QBluetoothUuid su = uuidFromString(uuidStr);
            emit d->q->serviceDiscovered(su);
        }

        emit d->q->servicesDiscoveryFinished();
    }, Qt::QueuedConnection);
}

- (void)peripheral:(CBPeripheral *)peripheral
didDiscoverCharacteristicsForService:(CBService *)service
             error:(NSError *)error
{
    auto* d = self.impl;
    if (!d) return;

    QBluetoothUuid serviceUuid = cbUuidToQt(service.UUID);

    // Already processed: terminal for the operation, as above.
    if (d->charsDiscoveredForService.contains(serviceUuid)) {
        QMetaObject::invokeMethod(d->q, [d, serviceUuid]{
            if (d->isValid) d->queueSucceeded(serviceUuid);
        }, Qt::QueuedConnection);
        return;
    }

    if (!error) {
        d->charsDiscoveredForService.insert(serviceUuid);
    }

    QString errorMsg = error ? nsToQs(error.localizedDescription) : QString();
    QString serviceUuidStr = nsToQs(service.UUID.UUIDString);

    struct CharInfo {
        QString uuidStr;
        int props;
    };
    QList<CharInfo> charInfos;

    if (!error && service.characteristics) {
        for (CBCharacteristic* c in service.characteristics) {
            CharInfo info;
            info.uuidStr = nsToQs(c.UUID.UUIDString);
            info.props = cbPropsToQtProps(c.properties);
            charInfos.append(info);
        }
    }

    QMetaObject::invokeMethod(d->q, [d, errorMsg, serviceUuidStr, charInfos]{
        if (!d->isValid) return;
        QBluetoothUuid su = uuidFromString(serviceUuidStr);
        if (!errorMsg.isEmpty()) {
            d->queueFailed();
            emit d->q->error(QString("Char discovery error: %1").arg(errorMsg));
            return;
        }

        d->queueSucceeded(su);

        d->log(QString("Service %1: %2 characteristics")
               .arg(su.toString()).arg(charInfos.size()));

        for (const auto& info : charInfos) {
            QBluetoothUuid cu = uuidFromString(info.uuidStr);

            d->log(QString("  Char %1 props=0x%2").arg(cu.toString()).arg(info.props, 2, 16, QChar('0')));
            emit d->q->characteristicDiscovered(su, cu, info.props);
        }

        // No auto-enable: each scale calls enableNotifications() when ready (like
        // de1app's "after 200 xxx_enable_weight_notifications"). Enabling too early
        // or twice confuses some scales (Bookoo).

        d->cache();
        emit d->q->characteristicsDiscoveryFinished(su);
    }, Qt::QueuedConnection);
}

- (void)peripheral:(CBPeripheral *)peripheral
didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)characteristic
             error:(NSError *)error
{
    Q_UNUSED(peripheral);

    auto* d = self.impl;
    if (!d) return;

    QString uuidStr = nsToQs(characteristic.UUID.UUIDString);
    QString errorMsg = error ? nsToQs(error.localizedDescription) : QString();
    bool isNotifying = characteristic.isNotifying;

    QMetaObject::invokeMethod(d->q, [d, uuidStr, errorMsg, isNotifying]{
        if (!d->isValid) return;
        QBluetoothUuid cu = uuidFromString(uuidStr);

        if (!errorMsg.isEmpty()) {
            d->queueFailed();
            emit d->q->error(QString("Notify enable failed for %1: %2")
                             .arg(cu.toString(), errorMsg));
            return;
        }

        d->queueSucceeded(cu);

        d->log(QString("Notifications enabled for %1 (isNotifying=%2)")
               .arg(cu.toString())
               .arg(isNotifying ? "true" : "false"));

        emit d->q->notificationsEnabled(cu);
    }, Qt::QueuedConnection);
}

- (void)peripheral:(CBPeripheral *)peripheral
didUpdateValueForCharacteristic:(CBCharacteristic *)characteristic
             error:(NSError *)error
{
    Q_UNUSED(peripheral);

    auto* d = self.impl;
    if (!d) return;

    if (error) {
        QString errorMsg = nsToQs(error.localizedDescription);
        QString uuidStr = nsToQs(characteristic.UUID.UUIDString);
        QMetaObject::invokeMethod(d->q, [d, uuidStr, errorMsg]{
            if (!d->isValid) return;
            // Read-scoped like the success arm: NOTIFICATION errors arrive here
            // too, and a keyless release could fail a write still on the wire.
            if (d->readInFlight(uuidFromString(uuidStr))) d->queueFailed();
            emit d->q->error(QString("Read failed for %1: %2")
                                 .arg(uuidFromString(uuidStr).toString(), errorMsg));
        }, Qt::QueuedConnection);
        return;
    }

    // Copy ALL ObjC data to Qt types NOW, before queuing
    // (ObjC pointers become dangling when lambda executes later)
    NSData* data = characteristic.value;
    QByteArray bytes;
    if (data && data.length > 0)
        bytes = QByteArray((const char*)data.bytes, (int)data.length);

    QString uuidStr = nsToQs(characteristic.UUID.UUIDString);

    QMetaObject::invokeMethod(d->q, [d, uuidStr, bytes]{
        if (!d->isValid) return;
        QBluetoothUuid cu = uuidFromString(uuidStr);
        // A read RESPONSE and an unsolicited notification arrive here
        // indistinguishably, so release only a READ: a notification mid-write
        // must not free the slot while the write is still on the wire.
        if (d->readInFlight(cu)) d->queueSucceeded(cu);
        // Don't log every notification - too verbose at high rates (10/sec for Bookoo)
        emit d->q->characteristicChanged(cu, bytes);
    }, Qt::QueuedConnection);
}

- (void)peripheral:(CBPeripheral *)peripheral
didWriteValueForCharacteristic:(CBCharacteristic *)characteristic
             error:(NSError *)error
{
    Q_UNUSED(peripheral);

    auto* d = self.impl;
    if (!d) return;

    QString uuidStr = nsToQs(characteristic.UUID.UUIDString);
    QString errorMsg = error ? nsToQs(error.localizedDescription) : QString();

    QMetaObject::invokeMethod(d->q, [d, uuidStr, errorMsg]{
        if (!d->isValid) return;
        QBluetoothUuid cu = uuidFromString(uuidStr);

        if (!errorMsg.isEmpty()) {
            d->queueFailed();
            d->log(QString("Write failed for %1: %2").arg(cu.toString(), errorMsg));
            emit d->q->error(QString("Write failed for %1: %2")
                             .arg(cu.toString(), errorMsg));
            return;
        }

        // Write success — don't log (heartbeat writes flood the log at 1/sec)
        d->queueSucceeded(cu);
        emit d->q->characteristicWritten(cu);
    }, Qt::QueuedConnection);
}

@end

#endif // Q_OS_IOS || Q_OS_MACOS

// ---------- C++ class ----------
CoreBluetoothScaleBleTransport::CoreBluetoothScaleBleTransport(QObject* parent,
                                                               BleGattQueue* queue)
    : ScaleBleTransport(parent, queue)
{
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    m_impl = new Impl;
    m_impl->q = this;
    m_impl->periph = nullptr;

    // alloc/init already returns +1 retain count, no need to retain again
    m_impl->del = [[CBDelegateProxy alloc] init];
    m_impl->del.impl = m_impl;

    m_impl->mgr = [[CBCentralManager alloc] initWithDelegate:m_impl->del queue:dispatch_get_main_queue()];
#else
    m_impl = nullptr;
#endif
}

CoreBluetoothScaleBleTransport::~CoreBluetoothScaleBleTransport() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    if (m_impl) {
        // Mark as invalid FIRST - this makes pending dispatch_async blocks no-op
        m_impl->isValid = false;

        if (m_impl->del) {
            m_impl->del.impl = nullptr;
        }

        // Disconnect cleanly (this handles main thread dispatch internally)
        disconnectFromDevice();

        if (m_impl->mgr) {
            m_impl->mgr.delegate = nil;
            CB_RELEASE(m_impl->mgr);
            m_impl->mgr = nullptr;
        }

        if (m_impl->del) {
            CB_RELEASE(m_impl->del);
            m_impl->del = nullptr;
        }

        delete m_impl;
        m_impl = nullptr;
    }
#endif
}

void CoreBluetoothScaleBleTransport::log(const QString& msg) {
    logLine("BLE CoreBluetooth", msg);
}

bool CoreBluetoothScaleBleTransport::isConnected() const {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    return m_impl && m_impl->connected;
#else
    return false;
#endif
}

bool CoreBluetoothScaleBleTransport::isConnecting() const {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    // The connection-timeout teardown gates on isConnected() || isConnecting()
    // (blemanager.cpp), and connectPeripheral: has no timeout of its own, so an
    // unresolved attempt is held indefinitely rather than for ~30 s.
    return m_impl && m_impl->pendingConnect;
#else
    return false;
#endif
}

void CoreBluetoothScaleBleTransport::connectToDevice(const QString& address, const QString& name) {
#if !defined(Q_OS_IOS) && !defined(Q_OS_MACOS)
    Q_UNUSED(address); Q_UNUSED(name);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#else
    if (!m_impl) return;

    m_impl->targetName = name;
    m_impl->targetUuidString = address;
    m_impl->targetUuidString.remove('{').remove('}');
    m_impl->targetUuidString = m_impl->targetUuidString.trimmed();

    log(QString("connectToDevice(name=%1 uuid=%2)").arg(m_impl->targetName, m_impl->targetUuidString));

    if (m_impl->mgr.state != CBManagerStatePoweredOn) {
        log("Bluetooth not powered on yet; will retry on state update");
        return;
    }

    if (!m_impl->targetUuidString.isEmpty()) {
        NSUUID* nsuuid = [[NSUUID alloc] initWithUUIDString:qsToNs(m_impl->targetUuidString)];
        if (nsuuid) {
            NSArray<CBPeripheral*>* arr = [m_impl->mgr retrievePeripheralsWithIdentifiers:@[nsuuid]];
            if (arr.count > 0) {
                CBPeripheral* p = arr.firstObject;
                CB_RELEASE(m_impl->periph);
                m_impl->periph = CB_RETAIN(p);
                m_impl->periph.delegate = m_impl->del;
                log(QString("Connecting via retrievePeripheralsWithIdentifiers"));
                m_impl->pendingConnect = true;
                [m_impl->mgr connectPeripheral:m_impl->periph options:nil];
                return;
            }
        }
    }

    // Fallback: scan and match by name/uuid in didDiscover
    log("Starting scan for peripheral");
    [m_impl->mgr scanForPeripheralsWithServices:nil
                                   options:@{ CBCentralManagerScanOptionAllowDuplicatesKey:@NO }];
#endif
}

void CoreBluetoothScaleBleTransport::connectToDevice(const QBluetoothDeviceInfo& device) {
#if !defined(Q_OS_IOS) && !defined(Q_OS_MACOS)
    Q_UNUSED(device);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#else
    QString uuid = device.deviceUuid().toString();
    QString name = device.name();
    connectToDevice(uuid, name);
#endif
}

void CoreBluetoothScaleBleTransport::onGattSlotReleased() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    if (m_impl) m_impl->readKeyInFlight = QBluetoothUuid();
#endif
}

bool CoreBluetoothScaleBleTransport::isDisconnecting() const {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    return m_impl && !m_impl->disconnectingUuid.isEmpty();
#else
    return false;
#endif
}

void CoreBluetoothScaleBleTransport::disconnectFromDevice() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    if (!m_impl) return;

    // CoreBluetooth calls must be on main thread
    if (![NSThread isMainThread]) {
        dispatch_sync(dispatch_get_main_queue(), ^{
            disconnectFromDevice();
        });
        return;
    }

    if (!m_impl->mgr) return;

    if (m_impl->mgr.isScanning) {
        [m_impl->mgr stopScan];
    }

    // targetName/targetUuidString stay set so the PoweredOn branch reconnects a
    // saved device after Bluetooth toggles; Forget calls forgetTarget().
    if (m_impl->periph) {
        // Only a live or pending link is an app-driven disconnect; after a remote
        // drop the periph is still set, and the receipt would make the loss look intentional.
        if (m_impl->connected || m_impl->pendingConnect
            || m_impl->periph.state != CBPeripheralStateDisconnected) {
            m_impl->disconnectingUuid = nsToQs(m_impl->periph.identifier.UUIDString);
            logLine("BLE CoreBluetooth", DECENZA_BLE_MSG_APP_DISCONNECT
                        + QStringLiteral(" periph=%1").arg((quintptr)m_impl->periph, 0, 16),
                    LineLevel::Info);
        }
        [m_impl->mgr cancelPeripheralConnection:m_impl->periph];
        CB_RELEASE(m_impl->periph);
        m_impl->periph = nullptr;
    }

    m_impl->pendingConnect = false;
    m_impl->connected = false;
    m_impl->clearCaches();
    releaseGattQueue();
#endif
}

void CoreBluetoothScaleBleTransport::forgetTarget() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    if (!m_impl) return;
    m_impl->targetName.clear();
    m_impl->targetUuidString.clear();
#endif
}

void CoreBluetoothScaleBleTransport::discoverServices() {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    // Null key, as in the Qt transport.
    submitGattOperation(QBluetoothUuid(), gattLabel("discover services"), [this]() {
        if (!m_impl || !m_impl->isValid || !m_impl->periph) {
            emit error("No peripheral");
            failGattOperation();
            return;
        }
        log("Discovering services");
        // On iOS, Qt main thread = dispatch main queue, so just call directly
        [m_impl->periph discoverServices:nil];
    }, BleGatt::DISCOVERY_TIMEOUT_MS);
#else
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#endif
}

void CoreBluetoothScaleBleTransport::discoverCharacteristics(const QBluetoothUuid& serviceUuid) {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    if (!m_impl || !m_impl->isValid || !m_impl->periph) { emit error("No peripheral"); return; }

    submitGattOperation(serviceUuid, gattLabel("discover characteristics"),
                        [this, serviceUuid]() {
        if (!m_impl || !m_impl->isValid || !m_impl->periph) {
            emit error("No peripheral");
            failGattOperation();
            return;
        }
        CBService* svc = m_impl->findService(serviceUuid);
        if (svc) {
            log(QString("Discovering characteristics for %1").arg(serviceUuid.toString()));
            [m_impl->periph discoverCharacteristics:nil forService:svc];
        } else if (!m_impl->servicesDiscovered) {
            // Completes through didDiscoverServices, which releases keylessly.
            log(QString("Service %1 not cached, discovering all services").arg(serviceUuid.toString()));
            [m_impl->periph discoverServices:nil];
        } else {
            // Normal: the device lacks this service. Nothing was issued.
            log(QString("Service %1 not found on device").arg(serviceUuid.toString()));
            failGattOperation();
        }
    }, BleGatt::DISCOVERY_TIMEOUT_MS);
#else
    Q_UNUSED(serviceUuid);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#endif
}

void CoreBluetoothScaleBleTransport::enableNotifications(const QBluetoothUuid& serviceUuid,
                                                        const QBluetoothUuid& characteristicUuid) {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    submitGattOperation(characteristicUuid, gattLabel("enable notifications"),
                        [this, serviceUuid, characteristicUuid]() {
        if (!m_impl || !m_impl->periph) {
            emit error("No peripheral");
            failGattOperation();
            return;
        }
        if (!m_impl->readyForIO()) {
            log("Skipping notify-enable — link not ready (adapter/peripheral not connected)");
            failGattOperation();
            return;
        }

        CBCharacteristic* ch = m_impl->findChar(serviceUuid, characteristicUuid);
        if (!ch) {
            log(QString("Characteristic %1 not found for notifications").arg(characteristicUuid.toString()));
            emit error("Characteristic not found for notifications");
            failGattOperation();
            return;
        }

        if (!(ch.properties & (CBCharacteristicPropertyNotify | CBCharacteristicPropertyIndicate))) {
            emit error("Characteristic does not support notify/indicate");
            failGattOperation();
            return;
        }

        log(QString("Enabling notifications for %1").arg(characteristicUuid.toString()));
        [m_impl->periph setNotifyValue:YES forCharacteristic:ch];
        emit notificationsIssued(characteristicUuid);
    });
#else
    Q_UNUSED(serviceUuid); Q_UNUSED(characteristicUuid);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#endif
}

void CoreBluetoothScaleBleTransport::writeCharacteristic(const QBluetoothUuid& serviceUuid,
                                                        const QBluetoothUuid& characteristicUuid,
                                                        const QByteArray& data,
                                                        WriteType writeType) {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    submitGattOperation(characteristicUuid, gattLabel("write"),
                        [this, serviceUuid, characteristicUuid, data, writeType]() {
        if (!m_impl || !m_impl->periph) {
            emit error("No peripheral");
            failGattOperation();
            return;
        }
        if (!m_impl->readyForIO()) {
            // Writing to a stale CBPeripheral crashes CoreBluetooth (#1405).
            log("Skipping write — link not ready (adapter/peripheral not connected)");
            failGattOperation();
            return;
        }

        CBCharacteristic* ch = m_impl->findChar(serviceUuid, characteristicUuid);
        if (!ch) {
            log(QString("Characteristic %1 not found for write").arg(characteristicUuid.toString()));
            emit error("Characteristic not found for write");
            failGattOperation();
            return;
        }

        const bool withoutResponse = (writeType == WriteType::WithoutResponse);

        // Don't log routine writes — failures are logged in the callback

        NSData* ns = [NSData dataWithBytes:data.constData() length:data.size()];
        [m_impl->periph writeValue:ns forCharacteristic:ch
                              type:withoutResponse ? CBCharacteristicWriteWithoutResponse
                                                   : CBCharacteristicWriteWithResponse];

        if (withoutResponse) {
            // didWriteValueForCharacteristic fires only for writes WITH response.
            completeGattOperation(characteristicUuid);
        }
    }, RW_TIMEOUT_MS);
#else
    Q_UNUSED(serviceUuid); Q_UNUSED(characteristicUuid); Q_UNUSED(data); Q_UNUSED(writeType);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#endif
}

void CoreBluetoothScaleBleTransport::readCharacteristic(const QBluetoothUuid& serviceUuid,
                                                       const QBluetoothUuid& characteristicUuid) {
#if defined(Q_OS_IOS) || defined(Q_OS_MACOS)
    submitGattOperation(characteristicUuid, gattLabel("read"),
                        [this, serviceUuid, characteristicUuid]() {
        if (!m_impl || !m_impl->periph) {
            emit error("No peripheral");
            failGattOperation();
            return;
        }
        if (!m_impl->readyForIO()) {
            log("Skipping read — link not ready (adapter/peripheral not connected)");
            failGattOperation();
            return;
        }

        CBCharacteristic* ch = m_impl->findChar(serviceUuid, characteristicUuid);
        if (!ch) {
            log(QString("Characteristic %1 not found for read").arg(characteristicUuid.toString()));
            emit error("Characteristic not found for read");
            failGattOperation();
            return;
        }

        log(QString("Reading characteristic %1").arg(characteristicUuid.toString()));
        m_impl->readKeyInFlight = characteristicUuid;
        [m_impl->periph readValueForCharacteristic:ch];
    }, RW_TIMEOUT_MS);
#else
    Q_UNUSED(serviceUuid); Q_UNUSED(characteristicUuid);
    emit error("CoreBluetoothScaleBleTransport is only available on iOS");
#endif
}
