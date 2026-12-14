#include "core/applogging.h"
#include "blemanager.h"
#include "belkaportaldevice.h"
#include "blegattqueue.h"

#include "bluetoothlogging.h"
#include "../network/localnetworkaccess.h"
#include "core/deviceinfo.h"
#include "core/logfields.h"
#include "core/permissionrequests.h"
#include "refractometers/refractometerlogging.h"
#include "de1logging.h"
#include "scales/scalelogging.h"
#include "blecapability.h"
#include "scaledevice.h"
#include "transport/scalebletransport.h"
#include "protocol/de1characteristics.h"
#include "scales/decentscale.h"
#include "scales/scalefactory.h"
#include "scales/scaletypeids.h"
#include "refractometers/refractometerdevice.h"
#include "refractometers/refractometermodel.h"
#include "../core/settings_hardware.h"
#include "../core/translationmanager.h"
#include "../network/wifiscalediscovery.h"

namespace {
// How long the reconnect browse runs. Here, not in blemanager.h, because that
// header only forward-declares WifiScaleDiscovery. An order of magnitude above
// the 362 ms in which a browse resolved this scale in the field.
constexpr int kReconnectBrowseTimeoutMs = WifiScaleDiscovery::kHdsResolveTimeoutMs;

// Each text is written at TWO sites (the cycle and the flush that closes its
// run), and LogCollapse decides "repeat" by comparing text — so they must be
// byte-identical.
inline QString scanningText()      { return QStringLiteral("Scanning for devices..."); }
inline QString scanDoneText()      { return QStringLiteral("Scan complete"); }
inline QString huntChainText()     { return QStringLiteral("Hunt active — chaining another scan"); }

// Keys identify the RUN, texts what it reports: keying on the text would merge two
// runs that share wording, as scanDoneText() and the user-scan "Scan complete" do.
constexpr auto kKeyScanning      = "bt.scanning";
constexpr auto kKeyScanDone      = "bt.scanDone";
constexpr auto kKeyHuntChain     = "hunt.chain";
}  // namespace
#include "../network/mdnsresolver.h"
#include "bleepochgate.h"
#include "version.h"
#include <QBluetoothLocalDevice>
#include <QMetaEnum>
#include <QBluetoothUuid>
#include <QCoreApplication>
#include <QDebug>
#include <QBluetoothPermission>
#include <QLocationPermission>
#include <QStandardPaths>
#include <optional>
#include <QDir>
#include <QTextStream>
#include <algorithm>
#include <QDateTime>
#include <QWebSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

#ifdef Q_OS_IOS
#include <UIKit/UIKit.h>
#endif

#ifdef Q_OS_MACOS
#include <QDesktopServices>
#include <QUrl>
#endif

#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
#include "applebtstate.h"
#endif

BLEManager* BLEManager::s_instance = nullptr;

#ifdef Q_OS_ANDROID
namespace {
// Called by DecenzaActivity's uncaught-exception handler on Qt's dying BLE
// handler thread (QTBUG-152552); everything else happens on the Qt thread.
void nativeOnBleBinderDied(JNIEnv*, jclass)
{
    QMetaObject::invokeMethod(qApp, []() {
        if (BLEManager* manager = BLEManager::instance())
            manager->onBleBinderDied();
    }, Qt::QueuedConnection);
}
}  // namespace
#endif

BLEManager::BLEManager(QObject* parent)
    : QObject(parent)
{
    s_instance = this;
    m_appStartTime = QDateTime::currentDateTime();

    // Discovery agent is created lazily in ensureDiscoveryAgent() to avoid
    // initializing CoreBluetooth (and triggering TCC privacy checks) when
    // BLE is disabled (e.g. simulation mode on Mac debug builds).

    // QBluetoothLocalDevice is not available on iOS — CoreBluetooth manages state there.
#ifndef Q_OS_IOS
    m_localDevice = new QBluetoothLocalDevice(this);
    connect(m_localDevice, &QBluetoothLocalDevice::hostModeStateChanged,
            this, &BLEManager::onHostModeStateChanged);
#endif

#ifdef Q_OS_ANDROID
    {
        QJniEnvironment env;
        const JNINativeMethod methods[] = {
            {"nativeOnBleBinderDied", "()V", reinterpret_cast<void*>(nativeOnBleBinderDied)},
        };
        if (!env.registerNativeMethods("io/github/kulitorum/decenza_de1/DecenzaActivity", methods, 1))
            BT_WARN_TAGGED("BLEManager", QStringLiteral(
                "could not register the dead-binder callback — a BLE binder death will not force a reconnect"));
    }
#endif

    m_scaleConnectionTimer = new QTimer(this);
    m_scaleConnectionTimer->setSingleShot(true);
    m_scaleConnectionTimer->setInterval(20000);
    connect(m_scaleConnectionTimer, &QTimer::timeout, this, &BLEManager::onScaleConnectionTimeout);

    // Falls back to the scan if a direct connect stalls (issue #1303).
    m_scaleDirectAbortTimer = new QTimer(this);
    m_scaleDirectAbortTimer->setSingleShot(true);
    m_scaleDirectAbortTimer->setInterval(kScaleDirectConnectAbortMs);
    connect(m_scaleDirectAbortTimer, &QTimer::timeout, this, [this]() {
        abortScaleDirectConnectIfPending(QStringLiteral("~4s elapsed"));
    });

    // The release event for a scale connect deferred behind GATT traffic.
    connect(&BleGattQueue::instance(), &BleGattQueue::drained,
            this, &BLEManager::onGattQueueDrained);

    // Wedge power-cycle watchdog (#1309): the cycle is event-driven, and the OS
    // may never deliver a transition.
    m_adapterRecoverySafetyTimer = new QTimer(this);
    m_adapterRecoverySafetyTimer->setSingleShot(true);
    m_adapterRecoverySafetyTimer->setInterval(kAdapterRecoverySafetyMs);
    // On iOS the timer is never started (both start() calls are non-iOS).
#ifndef Q_OS_IOS
    connect(m_adapterRecoverySafetyTimer, &QTimer::timeout, this, [this]() {
        if (!m_adapterRecoveryInFlight || !m_localDevice) return;
        const bool adapterOff = m_localDevice->hostMode() == QBluetoothLocalDevice::HostPoweredOff;
        if (adapterOff) {
            // Never leave BT off.
            BT_WARN_TAGGED("BLEManager", QStringLiteral("adapter still powered off %1 s into recovery — forcing power-on")
                                             .arg(kAdapterRecoverySafetyMs / 1000));
            setAdapterPower(true);
            finishAdapterRecovery(false);
        } else {
            BT_WARN_TAGGED("BLEManager", QStringLiteral("recovery watchdog — adapter is on without an explicit "
                          "HostConnectable event; treating as recovered"));
            finishAdapterRecovery(true);
        }
    });
#endif

    // So its warning lands early in the startup log.
    (void) BleCapability::linuxMissing();
}

void BLEManager::setFirmwareUpdateActive(bool active)
{
    if (m_firmwareUpdateActive == active) return;
    m_firmwareUpdateActive = active;
    if (active) {
        BT_INFO_TAGGED("BLEManager", QStringLiteral("DE1 firmware update: pausing BLE scales, refractometers and peripheral discovery"));
        // Set the gate BEFORE teardown: disconnect handlers can request a retry.
        stopScan();
        clearScanRequestFlags();
        m_scaleConnectDeferred = false;
        const bool bleScale = m_scaleDevice && m_scaleDevice->bleTransport();
        const bool savedBleScale = !m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)
            && !m_savedScaleAddress.startsWith(QStringLiteral("usb:"), Qt::CaseInsensitive);
        if (bleScale || (!m_scaleDevice && savedBleScale)) {
            resetScaleConnectionState();
            // Destruction releases the transport's queued work as well as its
            // heartbeat timer, so stale heartbeats cannot pile up behind chunks.
            emit disconnectScaleRequested();
        }
        emit disconnectRefractometerRequested();
    } else {
        BT_INFO_TAGGED("BLEManager", QStringLiteral("DE1 firmware update: resuming BLE peripherals"));
        if (!m_scaleDevice || !m_scaleDevice->isConnected())
            tryDirectConnectToScale();
        if (m_refractometerHunt)
            tryDirectConnectToRefractometer();
    }
    emit firmwareUpdateActiveChanged();
}

bool BLEManager::isBluetoothAvailable() const
{
    if (m_disabled) return true;  // simulator mode

#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    // AppleBtState (CBCentralManager) is the one source on both Apple platforms
    // (see applebtstate.h). Lazy so simulator-mode launches skip the
    // CoreBluetooth permission prompt (m_disabled is set before QML's first
    // binding evaluation).
    if (!m_appleBtState) {
        auto* self = const_cast<BLEManager*>(this);
        self->m_appleBtState = new AppleBtState(self);
        connect(self->m_appleBtState, &AppleBtState::stateChanged,
                self, &BLEManager::bluetoothAvailableChanged);
    }
    return !m_appleBtState->isUnavailable();
#else
#ifdef Q_OS_ANDROID
    // hostMode() returns HostPoweredOff until BLUETOOTH_CONNECT is granted
    // (Android 12+). While the permission is Undetermined, report available so
    // the scan proceeds and prompts; once denied, fall through to hostMode().
    QBluetoothPermission perm;
    perm.setCommunicationModes(QBluetoothPermission::Access);
    if (qApp->checkPermission(perm) == Qt::PermissionStatus::Undetermined) {
        return true;
    }
#endif
    return m_localDevice->hostMode() != QBluetoothLocalDevice::HostPoweredOff;
#endif
}

void BLEManager::onHostModeStateChanged(QBluetoothLocalDevice::HostMode mode)
{
    // Name the mode, don't number it: `QString::arg(mode)` picks arg(int) and
    // prints a bare "0". HostMode is Q_ENUM-registered
    // (qtconnectivity/src/bluetooth/qbluetoothlocaldevice.h:37).
    const char* modeName =
        QMetaEnum::fromType<QBluetoothLocalDevice::HostMode>().valueToKey(mode);
    btDebug(QStringLiteral("Bluetooth host mode changed to %1")
                                    .arg(modeName ? QLatin1String(modeName)
                                                  : QLatin1String("unknown")));

#ifndef Q_OS_IOS
    // Drive the wedge-recovery power-cycle off observed adapter transitions,
    // not a fixed delay (power-down takes a variable time). (#1309)
    if (m_adapterRecoveryInFlight && m_localDevice) {
        if (mode == QBluetoothLocalDevice::HostPoweredOff) {
            // Re-arm the watchdog so the power-ON leg is covered too.
            btDebug(QStringLiteral("adapter powered off during recovery — powering back on"));
            setAdapterPower(true);
            m_adapterRecoverySafetyTimer->start();
        } else {
            finishAdapterRecovery(true);
        }
    }
#endif

    if (m_rearmWhenBluetoothOn && isBluetoothAvailable()) {
        BT_INFO_TAGGED("BLEManager", QStringLiteral("Bluetooth back on — reconnecting after the BLE thread death"));
        rearmAfterBinderDeath();
    }

    emit bluetoothAvailableChanged();
}

void BLEManager::onBleBinderDied()
{
    BT_WARN_TAGGED("BLEManager", QStringLiteral(
        "Qt's BLE thread died with the Bluetooth binder — forcing DE1 and scale reconnect"));
    emit bleBinderDied();
    resetScaleConnectionState();
    // Each Qt controller has its own handler thread (QtBluetoothLE.java:827-829),
    // so if the scale's died it still reports connected, and the reconnect below
    // would skip it as "already connected".
    if (m_scaleDevice && m_scaleDevice->bleTransport())
        emit disconnectScaleRequested();
    if (isBluetoothAvailable()) {
        rearmAfterBinderDeath();
    } else {
        m_rearmWhenBluetoothOn = true;
        BT_INFO_TAGGED("BLEManager", QStringLiteral("Bluetooth is off — reconnecting once it is back on"));
    }
}

void BLEManager::rearmAfterBinderDeath()
{
    m_rearmWhenBluetoothOn = false;
    emit bleStackRecovered();
    // Scan-only: a parked direct connect to a scale that may be gone is the
    // contention #1303 avoids; the scan reconnects it when it advertises.
    if (!m_savedScaleAddress.isEmpty())
        tryDirectConnectToScale(/*allowDirectConnect=*/false);
}

int BLEManager::androidSdkInt()
{
#ifdef Q_OS_ANDROID
    // Not cached here: DeviceInfo caches a good read and retries a failed one.
    const DeviceInfo::AndroidBuild b = DeviceInfo::androidBuild();
    if (b.sdkInt < 0) {
        BT_WARN_TAGGED("BLEManager", QStringLiteral(
            "could not read Android SDK_INT (value=%1) — "
            "callers that gate on the API level will treat it as unknown")
                .arg(b.sdkIntRaw));
    }
    return b.sdkInt;
#else
    return -1;
#endif
}

void BLEManager::setAdapterPower(bool on)
{
#if defined(Q_OS_ANDROID)
    // See the declaration. disable()/enable() are silent on API ≤ 32 and
    // no-ops on 33+; BLUETOOTH_ADMIN/BLUETOOTH_CONNECT are in the manifest.
    // Qt still observes the change and emits hostModeStateChanged.
    QJniObject adapter = QJniObject::callStaticObjectMethod(
        "android/bluetooth/BluetoothAdapter", "getDefaultAdapter",
        "()Landroid/bluetooth/BluetoothAdapter;");
    if (!adapter.isValid()) {
        BT_WARN_TAGGED("BLEManager", QStringLiteral("no BluetoothAdapter — cannot %1")
                                         .arg(on ? QStringLiteral("enable") : QStringLiteral("disable")));
        return;
    }
    adapter.callMethod<jboolean>(on ? "enable" : "disable");
#else
    // Wedge recovery is Android-only (maybeRecoverWedgedStack returns early).
    Q_UNUSED(on);
#endif
}

void BLEManager::finishAdapterRecovery(bool adapterOn)
{
#ifndef Q_OS_IOS
    m_adapterRecoverySafetyTimer->stop();
    m_adapterRecoveryInFlight = false;
    m_wedgeSince = QDateTime();

    if (adapterOn) {
        m_recoveryLeftAdapterOff = false;
        m_lastDe1FaultTime = QDateTime();  // stale faults shouldn't re-trip immediately
        BT_INFO_TAGGED("BLEManager", QStringLiteral("adapter recovered — re-arming DE1 + scale reconnect"));
        emit bleStackRecovered();          // main.cpp resets the DE1 reconnect budget + retries
        if (!m_savedScaleAddress.isEmpty())
            tryDirectConnectToScale();
    } else {
        m_recoveryLeftAdapterOff = true;
        BT_WARN_TAGGED("BLEManager", QStringLiteral("automatic Bluetooth restart did not bring the adapter "
                      "back up — asking the user to toggle it manually"));
        scaleWarn(QStringLiteral("Auto Bluetooth restart failed — adapter still off"));
        emit errorOccurred(translateUiString(
            QStringLiteral("ble.error.bluetoothRestartFailed"),
            QStringLiteral("Decenza tried to restart Bluetooth but it's still off. "
                           "Please turn Bluetooth off and on in your device settings.")));
    }
#else
    Q_UNUSED(adapterOn);
#endif
}

void BLEManager::noteDe1Connected(bool connected)
{
    m_de1Connected = connected;
    if (connected) {
        // A working DE1 link means the stack is healthy.
        m_anyBleSuccessThisSession = true;
        m_wedgeSince = QDateTime();
        m_lastDe1FaultTime = QDateTime();
        m_lastDe1ErrorShown.clear();
        resetDe1RepeatFailureBudget();
    }
}

void BLEManager::onDe1Error(const QString& error)
{
    // What lands here is the service-discovery and USB-transport kind, e.g.
    // "DE1 service not found … try toggling Bluetooth off/on" (#1658).
    if (error.isEmpty() || error == m_lastDe1ErrorShown) return;
    m_lastDe1ErrorShown = error;
    emit errorOccurred(error);
}

void BLEManager::onDe1LinkFault(const QString& kind)
{
    // Every kind counts, "connect-failed" included (see the declaration).
    m_lastDe1FaultTime = QDateTime::currentDateTime();
    evaluateBleWedge(QStringLiteral("de1-fault:%1").arg(kind));
}

void BLEManager::evaluateBleWedge(const QString& reason)
{
    // The wedge fingerprint (#1309): a saved DE1 that won't connect, throwing
    // controller faults, WHILE the physical scale also can't connect. A single
    // absent device never satisfies all three — only a stack that's failing
    // every link does. m_scaleDevice is always the physical scale (FlowScale is
    // never assigned here), so its disconnected state is real, not a fallback.
    const bool scaleConnected = m_scaleDevice && m_scaleDevice->isConnected();
    const bool de1FaultFresh = m_lastDe1FaultTime.isValid()
        && m_lastDe1FaultTime.msecsTo(QDateTime::currentDateTime()) <= kWedgeFaultFreshnessMs;

    const bool wedgeSuspected = hasSavedDE1() && !m_de1Connected
                                && de1FaultFresh && !scaleConnected;

    if (!wedgeSuspected) {
        m_wedgeSince = QDateTime();
        return;
    }

    const QDateTime now = QDateTime::currentDateTime();
    if (!m_wedgeSince.isValid()) {
        m_wedgeSince = now;
        return;
    }
    if (m_wedgeSince.msecsTo(now) >= kWedgeConfirmMs) {
        maybeRecoverWedgedStack(reason);
    }
}

void BLEManager::maybeRecoverWedgedStack(const QString& reason)
{
#ifndef Q_OS_ANDROID
    Q_UNUSED(reason);
    return;
#else
    if (m_disabled || !m_localDevice) return;
    if (m_adapterRecoveryInFlight) return;
    if (m_localDevice->hostMode() == QBluetoothLocalDevice::HostPoweredOff) {
        // If a PRIOR recovery of ours left it off, keep retrying power-on
        // (with backoff); if the user turned it off, leave it.
        if (m_recoveryLeftAdapterOff) {
            const QDateTime t = QDateTime::currentDateTime();
            if (!m_lastAdapterRecovery.isValid()
                || m_lastAdapterRecovery.msecsTo(t) >= kAdapterRecoveryBackoffMs) {
                m_lastAdapterRecovery = t;
                BT_WARN_TAGGED("BLEManager", QStringLiteral("adapter still off from a prior failed recovery — "
                              "retrying power-on"));
                setAdapterPower(true);
            }
        }
        return;
    }

    // API 33+ (Android 13): disable()/enable() are no-ops for a non-privileged
    // app, so ~10 s later the watchdog finds the adapter on and logs "adapter
    // recovered" having changed nothing — 100 of 100 recoveries in #1810. The
    // only real effect is the reconnect re-arm, so that is reached directly.
    // A failed SDK read (-1) counts as unavailable: we do not manipulate the
    // radio on an unknown API level, and the re-arm still runs.
    const bool adapterRemedyAvailable = androidSdkInt() > 0 && androidSdkInt() < 33;

    const QDateTime now = QDateTime::currentDateTime();
    if (m_lastAdapterRecovery.isValid()
        && m_lastAdapterRecovery.msecsTo(now) < kAdapterRecoveryBackoffMs) {
        btDebug(QStringLiteral("BLE stack still appears wedged (") + reason + QStringLiteral(
            ") but within recovery backoff — ") + (adapterRemedyAvailable
                ? QStringLiteral("not cycling adapter yet")
                : QStringLiteral("not re-arming reconnect yet")));
        return;
    }

    if (!adapterRemedyAvailable) {
        m_lastAdapterRecovery = now;   // the backoff still paces the re-arm
        m_adapterRecoveryCount++;
        m_wedgeSince = QDateTime();
        m_lastDe1FaultTime = QDateTime();
        // Two reasons reach here and must not share a sentence: on SDK >= 33
        // the remedy is a no-op; on an unreadable SDK we know nothing, and must
        // not print "-1" as a claim about the user's Android version.
        const QString why = androidSdkInt() > 0
            ? QStringLiteral("this Android version (SDK %1) ignores an app's request "
                             "to turn the radio off and on, so the attempt would "
                             "change nothing and then report success")
                  .arg(androidSdkInt())
            : QStringLiteral("this device's Android API level could not be read, so "
                             "the power-cycle is skipped as a precaution rather than "
                             "manipulating the radio on an unknown platform");
        BT_WARN_TAGGED("BLEManager", QStringLiteral(
            "BLE stack appears wedged (") + reason + QStringLiteral(
            ") — not power-cycling the adapter: ") + why + QStringLiteral(
            ". Re-arming the DE1 and scale reconnect instead; toggling Bluetooth in "
            "system settings is the manual equivalent."));
        emit bleStackRecovered();      // the re-arm main.cpp listens for
        if (!m_savedScaleAddress.isEmpty())
            tryDirectConnectToScale();
        return;
    }

    m_adapterRecoveryInFlight = true;
    m_lastAdapterRecovery = now;
    m_adapterRecoveryCount++;
    m_wedgeSince = QDateTime();
    BT_WARN_TAGGED("BLEManager", QStringLiteral("BLE stack appears wedged (%1) — power-cycling Bluetooth adapter, "
                                                "recovery #%2 this session")
                                     .arg(reason).arg(m_adapterRecoveryCount));
    scaleWarn(QStringLiteral("BLE stack wedged — auto power-cycling Bluetooth adapter"));
    emit bleStackRecoveryStarted();

    // The power-off is async; the host-mode handler powers it back on once it sees
    // HostPoweredOff, and the safety timer re-enables it if that event never lands.
    m_adapterRecoverySafetyTimer->start();
    setAdapterPower(false);
#endif
}

void BLEManager::ensureDiscoveryAgent() {
    if (m_discoveryAgent) return;

    m_discoveryAgent = new QBluetoothDeviceDiscoveryAgent(this);
    m_discoveryAgent->setLowEnergyDiscoveryTimeout(15000);  // ms per scan cycle

    connect(m_discoveryAgent, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered,
            this, &BLEManager::onDeviceDiscovered);
    connect(m_discoveryAgent, &QBluetoothDeviceDiscoveryAgent::finished,
            this, &BLEManager::onScanFinished);
    connect(m_discoveryAgent, &QBluetoothDeviceDiscoveryAgent::errorOccurred,
            this, &BLEManager::onScanError);
}

BLEManager::~BLEManager() {
    if (m_scanning) {
        stopScan();
    }
    cancelWifiProbe();
    if (s_instance == this) s_instance = nullptr;
}

void BLEManager::setSettings(SettingsHardware* settings)
{
    m_settings = settings;
    if (!m_settings) return;

    // Loaded UNCONDITIONALLY, independent of the latch and the epoch gate
    // below. Absent/unrecognized ⇒ Enforce.
    m_backoffMode.store(backoffModeFromString(m_settings->cpMode()),
                        std::memory_order_relaxed);
    const bool observeNow = observeMode();
    if (observeNow != m_loggedObserveMode) {
        m_loggedObserveMode = observeNow;
        if (observeNow) {
            // INFO, not WARN: a deliberately persisted setting reporting itself
            // is not a fault.
            BT_INFO_TAGGED("ConnectionPriority",
                QStringLiteral("Backoff policy mode = OBSERVE (persisted) — "
                    "connection-priority detection runs but takes NO action and "
                    "the scale link is forced HIGH (any latch is overridden, not "
                    "erased). Set enforce via MCP to restore the dual-HIGH "
                    "backoff."));
        } else {
            BT_INFO_TAGGED("ConnectionPriority",
                QStringLiteral("Backoff policy mode = ENFORCE"));
        }
    }

    if (!m_settings->cpLatched()) {
#ifdef Q_OS_ANDROID
        // First-launch seed for the dual-HIGH-incapable cohort (#1238). The
        // runtime detector (PR Kulitorum/Decenza#1185) catches these devices
        // only after one full DE1-outage window (~minutes of broken scale
        // discovery on the P80X chipset, then a ~70s DE1 GATT collapse), so
        // Android < 11 is latched up front. A SEED, not a gate: the detector
        // still handles SDK≥30 devices on weak chipsets (#1176, Galaxy Tab A8 /
        // T618).
        //
        // Re-applies on every launch where the latch is absent (e.g. after an
        // MCP clear); there is no in-app way to restore HIGH on SDK<30.
        constexpr int kSeedSdkBelow = 30;  // PR Kulitorum/Decenza#1097's predicate, now reused as a seed
        const int sdkInt = androidSdkInt();
        if (sdkInt <= 0) {
            BT_WARN_TAGGED("ConnectionPriority",
                QStringLiteral("First-launch seed: failed to read "
                      "Android SDK_INT via JNI (sdkInt=%1) "
                      "— seed skipped, runtime detector will arm normally.")
                       .arg(sdkInt));
        } else if (sdkInt < kSeedSdkBelow) {
            const QString kind = QStringLiteral("seed:sdk<%1").arg(kSeedSdkBelow);
            latchScaleSkipHighPriority(kind);
            // INFO, not WARN: the seed firing is the feature working as designed.
            BT_INFO_TAGGED("ConnectionPriority",
                QStringLiteral("First-launch seed: Android SDK %1 < "
                      "%2 (dual-HIGH-incapable cohort, the former Android < 11 rule) — skip-HIGH "
                      "latch SET without running the detection window. "
                      "Persisted under epoch %3; both BLE links start at "
                      "BALANCED. Seed re-applies on every launch where the "
                      "latch is absent (SDK_INT is permanent — no in-app "
                      "escape hatch on this SDK cohort).")
                       .arg(sdkInt).arg(kSeedSdkBelow).arg(kBleDetectionEpoch));
        }
#endif
        return;
    }

    const int storedEpoch = m_settings->cpEpoch();   // -1 ⇒ legacy (no key)
    const int storedBuild = m_settings->cpBuildCode(); // diagnostic only

    const BleEpochDecision decision =
        decideBleEpochGate(true, storedEpoch, kBleDetectionEpoch);

    if (decision == BleEpochDecision::Discard) {
        // A deliberate epoch bump (INFO — the release working as intended) or a
        // corrupt persisted epoch (WARN). The ONLY auto-wipe path.
        m_settings->clearConnectionPriorityLatch();
        if (storedEpoch >= 0) {
            BT_INFO_TAGGED("ConnectionPriority",
                QStringLiteral("Persisted connection-priority "
                      "classification was set under detection epoch %1 but "
                      "this build is epoch %2 — discarding and re-detecting "
                      "from scratch (deliberate epoch reset)")
                       .arg(storedEpoch).arg(kBleDetectionEpoch));
        } else {
            // Negative but not the -1 "no key" sentinel ⇒ corrupt record.
            BT_WARN_TAGGED("ConnectionPriority",
                QStringLiteral("Persisted connection-priority "
                      "detection epoch is corrupt/unrecognized (stored=%1, "
                      "expected %2 or absent) — discarding and re-detecting "
                      "from scratch rather than honoring a damaged record")
                       .arg(storedEpoch).arg(kBleDetectionEpoch));
        }
        return;
    }

    // Rehydrate, or MigrateForward (legacy record, epoch key absent → honor +
    // stamp forward, no re-detection).
    const bool legacy = (decision == BleEpochDecision::MigrateForward);

    const QString isoIn = m_settings->cpSetTimeIso();
    const QString kindIn = m_settings->cpTriggerKind();
    const bool timeOk = m_scaleSkipHigh.rehydrate(
        kindIn, QDateTime::fromString(isoIn, Qt::ISODate));
    m_scaleSkipHighBuildCode = storedBuild;  // diagnostic ("classified by N")
    if (kindIn.isEmpty()) {
        // Corruption, like !timeOk below. Surfaced so the MCP's "unknown" kind
        // has a trail.
        BT_WARN_TAGGED("ConnectionPriority",
            QStringLiteral("Persisted connection-priority trigger "
                  "kind was missing/empty — salvaged to \"%1\"; classification "
                  "kept (it is the load-bearing fact)")
                   .arg(m_scaleSkipHigh.triggerKind));
    }
    // INFO: a successful rehydrate runs on every launch of a latched device and
    // is the mechanism working; the anomalies around it stay WARN.
    BT_INFO_TAGGED("ConnectionPriority",
        QStringLiteral("Loaded persisted dual-HIGH-incapable "
              "classification (epoch %1, build %2 [diagnostic], trigger=%3) — "
              "BOTH BLE links will start at BALANCED this run (no detection "
              "window)")
               .arg(legacy ? kBleDetectionEpoch : storedEpoch)
               .arg(storedBuild).arg(m_scaleSkipHigh.triggerKind));
    if (!timeOk) {
        BT_WARN_TAGGED("ConnectionPriority",
            QStringLiteral("Persisted connection-priority set-time "
                  "was invalid/missing (stored=\"%1\") — substituted current "
                  "time; classification kept (it is the load-bearing fact)")
                   .arg(isoIn));
    }

    if (legacy) {
        // From the sanitised in-memory latch.
        m_settings->setConnectionPriorityLatch(
            m_scaleSkipHigh.triggerKind,
            m_scaleSkipHigh.setTime.toString(Qt::ISODate),
            storedBuild, kBleDetectionEpoch);
        // "Failed to PERSIST" is the WARN, in settings_hardware.cpp under the
        // same [Bluetooth][ConnectionPriority] tag.
        BT_INFO_TAGGED("ConnectionPriority",
            QStringLiteral("Legacy (pre-epoch) connection-priority "
                  "record honored; stamping detection epoch %1. NO re-detection "
                  "is incurred regardless (the in-memory latch is already live "
                  "— BALANCED this run). If a 'Failed to PERSIST' warning "
                  "follows, the stamp did not stick and this line will repeat "
                  "next launch (still no re-detection — cosmetic only)")
                   .arg(kBleDetectionEpoch));
    }
}

void BLEManager::latchScaleSkipHighPriority(const QString& triggerKind)
{
    m_scaleSkipHigh.set(triggerKind);
    m_scaleSkipHighBuildCode = versionCode();  // diagnostic ("classified by N")
    // Write through; EPOCH-scoped, versionCode() is only a diagnostic.
    if (m_settings) {
        m_settings->setConnectionPriorityLatch(
            m_scaleSkipHigh.triggerKind,
            m_scaleSkipHigh.setTime.toString(Qt::ISODate),
            versionCode(), kBleDetectionEpoch);
    }
}

void BLEManager::clearScaleSkipHighPriority()
{
    const bool wasLatched = m_scaleSkipHigh.latched;
    m_scaleSkipHigh.clear();
    m_scaleSkipHighBuildCode = 0;
    // D9: clear the persisted record too (idempotent).
    if (m_settings) m_settings->clearConnectionPriorityLatch();
    if (wasLatched) {
        BT_INFO_TAGGED("ConnectionPriority",
            QStringLiteral("Scale connection-priority skip-HIGH latch CLEARED via "
               "MCP reset — next (re)connect will request HIGH on both links "
               "and re-enter detection from scratch"));
    }
}

void BLEManager::setBackoffMode(BackoffMode mode)
{
    const bool changed =
        m_backoffMode.exchange(mode, std::memory_order_relaxed) != mode;
    // Does NOT touch the latch (see the declaration).
    if (m_settings) m_settings->setCpMode(backoffModeToString(mode));
    if (changed) {
        BT_INFO_TAGGED("ConnectionPriority",
            QStringLiteral("Backoff policy mode set to %1 — applies on the next "
               "scale (re)connect (eventually-consistent; the current connection "
               "is not torn down)").arg(backoffModeToString(mode).toUpper()));
    }
}

void BLEManager::requestBluezCacheHint()
{
    if (m_disabled) return;  // don't burn the one-shot token in simulator mode
    if (BleCapability::takeBluezCacheHintToken()) {
        emit linuxBlueZCacheHintNeeded();
    }
}

void BLEManager::setDisabled(bool disabled) {
    if (m_disabled != disabled) {
        m_disabled = disabled;
        if (m_disabled) {
            if (m_scanning) {
                stopScan();
            }
            // The physical scale is left alone — that teardown is
            // setScaleSimulated's job.
        }
        de1Debug(QStringLiteral("DE1 BLE operations") + QStringLiteral(" ") + QString("%1").arg((disabled ? "disabled (simulator mode)" : "enabled")));
        emit disabledChanged();
    }
}

void BLEManager::setScaleSimulated(bool simulated) {
    if (m_scaleSimulated == simulated) return;
    m_scaleSimulated = simulated;
    if (m_scaleSimulated) {
        cancelManualWifiValidation();
        // Stand the real scale down so the two don't both drive weight.
        stopScaleConnectionTimer();
        emit disconnectScaleRequested();
    }
    scaleDebug(QStringLiteral("real-scale connects") + QStringLiteral(" ") + QString("%1").arg((simulated ? "blocked (simulated scale active)" : "allowed")));
    // MUST be emitted on BOTH edges: nothing else restarts what the rising edge
    // stopped, so main.cpp re-arms the real scale on the falling edge.
    emit scaleSimulatedChanged();
}

bool BLEManager::isScanning() const {
    // Composite on purpose: "Scan for Devices" searches BLE, WiFi AND USB.
    // This is the PROPERTY only; internal control flow reads m_scanning, which
    // means "the BLE agent is busy".
    return m_scanning
        || (m_wifiDiscovery && (m_wifiDiscovery->isBrowsing() || m_wifiDiscovery->isProbing()))
        || m_usbProbeInFlight;
}

QVariantList BLEManager::discoveredDevices() const {
    QVariantList result;
    for (const auto& device : m_de1Devices) {
        QVariantMap map;
        map["name"] = device.name();
        map["address"] = getDeviceIdentifier(device);
        result.append(map);
    }
    return result;
}

QVariantList BLEManager::discoveredScales() const {
    QVariantList result;
    for (const auto& entry : m_scales) {
        QVariantMap map;
        map["name"] = entry.name;
        map["address"] = entry.address;
        map["type"] = entry.type;
        map["transport"] = entry.transport;
        result.append(map);
    }
    return result;
}

QString BLEManager::getScaleType(const QString& address) const {
    for (const auto& entry : m_scales) {
        if (entry.address.compare(address, Qt::CaseInsensitive) == 0) {
            return entry.type;
        }
    }
    return QString();
}

void BLEManager::connectToScale(const QString& address) {
    for (const auto& entry : m_scales) {
        if (entry.address.compare(address, Qt::CaseInsensitive) != 0) continue;
        if (m_firmwareUpdateActive && entry.transport == QStringLiteral("ble")) return;

        scaleInfo(QString("Connecting to %1...").arg(entry.name));
        cancelManualWifiValidation();
        // So the scaleDiscovered/wifiScaleSelected handler can connect the new one.
        if (m_scaleDevice && m_scaleDevice->isConnected()
                && address.compare(m_savedScaleAddress, Qt::CaseInsensitive) != 0) {
            emit disconnectScaleRequested();
        }

        if (entry.transport == QStringLiteral("usb")) {
            emit usbConnectRequested();
        } else if (entry.transport == QStringLiteral("wifi")) {
            // The ONLY backstop on this path: the WiFi driver does not retry an
            // unreachable host, and the app-level ladder starts from
            // onScaleConnectionTimeout. Without it a scale that went into
            // power-save between scan and tap fails with no trace at all.
            startScaleConnectionTimer();
            setPendingWifiConnect(address.mid(QStringLiteral("wifi:").size()),
                                  entry.resolvedIp, entry.wsPort, entry.wsPath);
            emit scaleDiscovered(QBluetoothDeviceInfo{}, entry.type);
        } else {
            // A first BLE connection can fail before connectedChanged fires, so
            // arm the timeout. Marked manual so a timeout reports failure for
            // THIS pick rather than entering the saved-WiFi-primary fallback.
            m_manualBleConnect = true;
            if (!m_scaleDevice || !m_scaleDevice->isConnected())
                startScaleConnectionTimer();
            emit scaleDiscovered(entry.device, entry.type);
        }
        return;
    }
    scaleWarn(QStringLiteral("Scale not found in discovered list: %1").arg(address));
}

void BLEManager::setUsbScaleAvailable(bool available, const QString& name) {
    // Stable address so it can be the saved primary across plug/unplug and
    // app restarts.
    const QString kUsbAddress = QStringLiteral("usb:decent");

    qsizetype existing = -1;
    for (qsizetype i = 0; i < m_scales.size(); ++i) {
        if (m_scales[i].transport == QStringLiteral("usb")) {
            existing = i;
            break;
        }
    }

    if (available) {
        if (existing >= 0) {
            if (m_scales[existing].name != name) {
                m_scales[existing].name = name;
                emit scalesChanged();
            }
            return;
        }
        ScaleEntry entry;
        entry.type = QStringLiteral("decent-usb");
        entry.transport = QStringLiteral("usb");
        entry.name = name;
        entry.address = kUsbAddress;
        m_scales.append(entry);
        scaleInfo(QString("Found %1 (%2)").arg(entry.name, entry.address));
        emit scalesChanged();
    } else {
        if (existing < 0) return;
        m_scales.removeAt(existing);
        scaleInfo(QStringLiteral("USB scale unplugged"));
        emit scalesChanged();
    }
}

void BLEManager::probeMdnsForManualEntry() {
    // Separate from m_wifiDiscovery, whose resultFound handler auto-connects a
    // match for the saved primary. Here the user is told and connects only by
    // tapping Use.
    if (!m_manualEntryDiscovery) {
        m_manualEntryDiscovery = new WifiScaleDiscovery(this);
        connect(m_manualEntryDiscovery, &WifiScaleDiscovery::resultFound, this,
                [this](const WifiScaleResult& result) {
            scaleInfo(QString("Manual-entry mDNS found %1 at %2")
                               .arg(result.hostname, result.address));
            m_manualEntryFoundThisProbe = true;
            emit manualWifiMdnsDiscovered(result.hostname, result.address);
        });
        connect(m_manualEntryDiscovery, &WifiScaleDiscovery::probeFinished, this,
                [this](bool /*ran*/) {
            if (!m_manualEntryFoundThisProbe) {
                scaleWarn(QStringLiteral(
                    "Manual-entry mDNS: no HDS scale responded — user can still type an address"));
            }
            emit manualWifiMdnsProbeFinished();
        });
    }
    m_manualEntryFoundThisProbe = false;
    // Deliberately the single default name, not the scan's fallback list: the
    // dialog shows ONE shortcut, so several names would make which one appears
    // depend on resolution order.
    scaleInfo(QStringLiteral("Probing mDNS for hds.local (manual entry)..."));
    m_manualEntryDiscovery->probe(QStringLiteral("hds.local"));
}

void BLEManager::connectToWifiScale(const QString& hostnameOrIp, const QString& resolvedIp) {
    QString host = hostnameOrIp.trimmed();
    if (host.isEmpty()) return;
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::WifiScale);

    if (!host.contains(QLatin1Char('.')))
        host += QStringLiteral(".local");

    scaleInfo(QString("Adding WiFi scale at %1...").arg(host));

    // Drop any currently-connected scale first: main.cpp's scaleDiscovered
    // handler early-returns while a scale is connected. Its disconnectScaleRequested
    // handler runs synchronously and clears m_scaleDevice before we emit below.
    if (m_scaleDevice && m_scaleDevice->isConnected())
        emit disconnectScaleRequested();

    // The timer catches a wrong host (WiFi socket errors are otherwise log-only,
    // PR Kulitorum/Decenza#1253); m_manualWifiConnect makes its timeout report
    // "Not found" instead of falling back to BLE.
    m_manualWifiConnect = true;
    m_wifiFallbackToBleActive = false;
    startScaleConnectionTimer();
    setPendingWifiConnect(host, resolvedIp);
    emit scaleDiscovered(QBluetoothDeviceInfo{}, ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi));
}

void BLEManager::connectToSavedScale() {
    if (m_savedScaleAddress.isEmpty() || m_savedScaleType.isEmpty()) return;
    if (m_firmwareUpdateActive &&
        !m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive) &&
        !m_savedScaleAddress.startsWith(QStringLiteral("usb:"), Qt::CaseInsensitive)) return;

    // USB needs neither Bluetooth nor a direct-wake.
    if (m_savedScaleAddress.startsWith(QStringLiteral("usb:"), Qt::CaseInsensitive)) {
        // Bail BEFORE dropping the live scale if the USB scale isn't plugged in
        // (UsbScaleManager would no-op). The USB entry is in m_scales only
        // while probe-confirmed.
        const bool usbPresent = std::any_of(m_scales.cbegin(), m_scales.cend(),
            [](const ScaleEntry& e) { return e.transport == QStringLiteral("usb"); });
        if (!usbPresent) {
            scaleWarn(QStringLiteral("USB scale switch ignored — scale not plugged in"));
            return;
        }
        if (m_scaleDevice && m_scaleDevice->isConnected())
            emit disconnectScaleRequested();
        emit usbConnectRequested();
        return;
    }

    // Bail BEFORE dropping the working scale if the new connect can't proceed —
    // otherwise tryDirectConnectToScale() would silently early-return and leave
    // the user on FlowScale. (These mirror its own guards.) Gated on the SCALE
    // simulator, not the DE1 one.
    if (m_scaleSimulated) {
        scaleWarn("Scale switch ignored — simulated scale is active");
        return;
    }
    // The simulator's synthetic entry is selectable in the picker but not
    // dialable.
    if (savedScaleIsSimulated()) {
        scaleWarn("Scale switch ignored — that entry is the simulator's "
                       "synthetic scale, not a real device");
        return;
    }
    // BLE only: a WiFi scale needs no Bluetooth adapter.
    if (!m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)
        && !isBluetoothAvailable()) {
        scaleWarn("Cannot switch scale — Bluetooth is powered off");
        emit errorOccurred(translateUiString("ble.error.bluetoothPoweredOff",
                                             "Bluetooth is powered off"));
        return;
    }

    // Fresh user-initiated attempt: clear stale failure state so the status line
    // doesn't flash "Not found" during the new connect (mirrors scanForDevices()).
    m_scaleConnectionFailed = false;
    m_flowScaleFallbackEmitted = false;
    resetRepeatFailureBudget();
    emit scaleConnectionFailedChanged();

    // main.cpp's disconnectScaleRequested handler runs synchronously and clears
    // m_scaleDevice, so tryDirectConnectToScale()'s "already connected" guard
    // won't block the new dial.
    if (m_scaleDevice && m_scaleDevice->isConnected()) {
        scaleInfo(QString("Switching scale to %1")
                           .arg(m_savedScaleName.isEmpty() ? m_savedScaleAddress : m_savedScaleName));
        emit disconnectScaleRequested();
    }
    m_wifiFallbackToBleActive = false;  // user explicitly chose this scale
    resetScaleConnectionState();
    tryDirectConnectToScale();
}

void BLEManager::startScan() {
    if (m_firmwareUpdateActive && m_scanningForScales) {
        clearScanRequestFlags();
        return;
    }
    if (m_disabled && !m_scanningForScales) {
        // In simulator mode, suppress DE1 scanning but allow scale/refractometer scans
        // (m_scanningForScales is set by scanForDevices() before calling here).
        de1Debug(QStringLiteral("DE1 scan request ignored (simulator mode)"));
        return;
    }

    if (m_scanning) {
        return;
    }

    if (!isBluetoothAvailable()) {
        BT_INFO_TAGGED("BLEManager", QStringLiteral("Scan request ignored (Bluetooth is powered off)"));
        clearScanRequestFlags();
        return;
    }

    requestBluetoothPermission();
}

void BLEManager::clearScanRequestFlags() {
    m_scanningForScales = false;
    m_userInitiatedScaleScan = false;
}

void BLEManager::requestBluetoothPermission() {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
#ifdef Q_OS_ANDROID
    QLocationPermission locationPermission;
    locationPermission.setAccuracy(QLocationPermission::Precise);

    if (qApp->checkPermission(locationPermission) == Qt::PermissionStatus::Undetermined) {
        // INFO: explains the gap while the system dialog waits on the user.
        de1Info(QStringLiteral("Requesting location permission — Android requires it to scan "
                               "for BLE devices"));
        PermissionRequests::request(locationPermission, this, [this](const QPermission& permission) {
            if (permission.status() == Qt::PermissionStatus::Granted) {
                de1Debug(QStringLiteral("Location permission granted"));
                requestBluetoothPermission();
            } else {
                de1Warn(QStringLiteral("Location permission DENIED — BLE scanning cannot work "
                                       "until it is granted in Android Settings"));
                clearScanRequestFlags();
                emit permissionDenied(true, translateUiString("ble.error.locationPermissionDeniedForBluetooth",
                    "Location permission denied - required for Bluetooth scanning"));
            }
        });
        return;
    } else if (qApp->checkPermission(locationPermission) == Qt::PermissionStatus::Denied) {
        de1Warn(QStringLiteral("Location permission DENIED — BLE scanning cannot work until it "
                               "is granted in Android Settings"));
        clearScanRequestFlags();
        emit permissionDenied(true, translateUiString("ble.error.locationPermissionRequired",
            "Location permission required. Please enable in Settings."));
        return;
    }
#endif

    QBluetoothPermission bluetoothPermission;
    bluetoothPermission.setCommunicationModes(QBluetoothPermission::Access);

    switch (qApp->checkPermission(bluetoothPermission)) {
    case Qt::PermissionStatus::Undetermined:
        de1Info(QStringLiteral("Requesting Bluetooth permission — needed to reach the DE1"));
        PermissionRequests::request(bluetoothPermission, this, [this](const QPermission& permission) {
            if (permission.status() == Qt::PermissionStatus::Granted) {
                // INFO: "Scanning for devices..." is DEBUG, so without this an
                // INFO+ log cannot tell granted from a dialog still waiting.
                de1Info(QStringLiteral("Bluetooth permission granted"));
                // isBluetoothAvailable() leaves the Undetermined bypass.
                emit bluetoothAvailableChanged();
                doStartScan();
            } else {
                de1Warn(QStringLiteral("Bluetooth permission DENIED — no device can be reached "
                                       "until it is granted in system Settings"));
                // Undetermined → Denied flips isBluetoothAvailable() to false.
                emit bluetoothAvailableChanged();
                clearScanRequestFlags();
                emit permissionDenied(false, translateUiString("ble.error.bluetoothPermissionDenied",
                    "Bluetooth permission denied"));
            }
        });
        return;
    case Qt::PermissionStatus::Denied:
        de1Warn(QStringLiteral("Bluetooth permission DENIED — no device can be reached until it "
                               "is granted in system Settings"));
        clearScanRequestFlags();
        emit permissionDenied(false, translateUiString("ble.error.bluetoothPermissionRequired",
            "Bluetooth permission required. Please enable in Settings."));
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }
#endif
    doStartScan();
}

void BLEManager::doStartScan() {
    if (m_firmwareUpdateActive && m_scanningForScales) {
        clearScanRequestFlags();
        return;
    }
    m_de1Devices.clear();
    emit devicesChanged();
    // A DE1-only scan must not wipe the discovered scale list.
    if (m_scanningForScales) {
        // Clear only BLE entries: the refractometer reconnect tick calls
        // startScan() every ~30 s and would otherwise erase a fresh WiFi row
        // before the user can tap it.
        for (qsizetype i = m_scales.size() - 1; i >= 0; --i) {
            if (m_scales[i].transport == QStringLiteral("ble")) {
                m_scales.removeAt(i);
            }
        }
        m_refractometerDevices.clear();
        emit scalesChanged();
        emit refractometersChanged();
    }
    m_scanning = true;
    if (m_refractometerHunt && !isRefractometerConnected())
        ++m_refractometerHuntScanRequests;
    emit scanningChanged();
    emit scanStarted();
    // [Bluetooth], not [DE1]: one scan serves the DE1, scales and
    // refractometers. Under [DE1], a scale fallback that stopped 207 ms later
    // read as "looked for the machine, gave up". Collapsed, as it repeats every
    // ~7.5 s while a device is missing: see m_scanCycleLog.
    logScanCycle(m_scanCycleLog, QLatin1String(kKeyScanning), scanningText(),
                 ScanLogSink::Bluetooth);

    ensureDiscoveryAgent();
    m_discoveryAgent->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
}

void BLEManager::scanCycleDebug(ScanLogSink sink, const QString& message) {
    switch (sink) {
    case ScanLogSink::Bluetooth:     btDebug(message); break;
    case ScanLogSink::Refractometer: refractometerDebug(message); break;
    }
}

void BLEManager::btDebug(const QString& message) {
    BT_LOG_TAGGED("BLEManager", message);
}

void BLEManager::logScanCycle(LogCollapse& collapse, const QString& key,
                              const QString& text, ScanLogSink sink) {
    LogCollapse::Collapsed collapsed;
    if (collapse.shouldLog(key, text, QDateTime::currentMSecsSinceEpoch(), &collapsed))
        scanCycleDebug(sink, text + LogCollapse::suffix(collapsed));
}

void BLEManager::flushScanCycle(LogCollapse& collapse, const QString& key,
                                const QString& text, ScanLogSink sink) {
    const LogCollapse::Collapsed collapsed =
        collapse.flush(key, QDateTime::currentMSecsSinceEpoch());
    // Nothing suppressed → the run was a single line that already spoke.
    if (collapsed.suppressed > 0)
        scanCycleDebug(sink, text + LogCollapse::suffix(collapsed));
}

void BLEManager::stopScan() {
    // BLE ONLY — deliberately does NOT stop the WiFi browse. stopScan() runs
    // whenever something merely happens during a scan (the saved primary
    // auto-connected, the DE1 found, a USB transport arriving). The BLE agent
    // typically finds the saved scale 1-2 s into a 15 s browse, so stopping the
    // browse here would hide exactly the scales only a browse can find
    // (renamed ones, invisible to the hds/hds-2/hds-3 A-record fallback).
    //
    // A browse ends on its own deadline, when a new scan supersedes it, or at
    // teardown; `scanning` stays true until then.
    if (!m_scanning) return;

    btDebug(QStringLiteral("Scan stopped (superseded, or torn down)"));

    // Named flushes per key, not flushAll(), so a tally cannot be routed to the
    // wrong subsystem. The hunt chain is NOT flushed
    // here — stopScan() fires repeatedly inside a live hunt.
    flushScanCycle(m_scanCycleLog, QLatin1String(kKeyScanning), scanningText(),
                   ScanLogSink::Bluetooth);
    flushScanCycle(m_scanCycleLog, QLatin1String(kKeyScanDone), scanDoneText(),
                   ScanLogSink::Bluetooth);

    if (m_discoveryAgent)
        m_discoveryAgent->stop();
    m_scanning = false;
    m_scanningForScales = false;
    m_userInitiatedScaleScan = false;
    emit scanningChanged();
}

void BLEManager::clearDevices() {
    m_de1Devices.clear();
    m_scales.clear();
    m_refractometerDevices.clear();
    emit devicesChanged();
    emit scalesChanged();
    emit refractometersChanged();
}

void BLEManager::onDeviceDiscovered(const QBluetoothDeviceInfo& device) {
    if (m_firmwareUpdateActive && !isDE1Device(device)) return;
    // BLE is actually delivering devices → permission is healthy.
    m_anyBleSuccessThisSession = true;

    // DE1 classification is exact (name prefix or service UUID) and must
    // never be shadowed by a broader heuristic, so it always runs first.
    if (isDE1Device(device)) {
        // Before the duplicate check: a repeat sighting still proves the
        // machine is powered and in range.
        m_de1AdvertisedSinceLastAttempt = true;
        for (const auto& existing : m_de1Devices) {
            if (getDeviceIdentifier(existing) == getDeviceIdentifier(device)) {
                return;
            }
        }
        m_de1Devices.append(device);
        emit devicesChanged();
        de1Info(QStringLiteral("Found DE1: %1 (%2)")
                    .arg(device.name(), getDeviceIdentifier(device)));
        emit de1Discovered(device);
        return;
    }

    // PORTAL's service-UUID match is exact; isPortal()'s name-substring
    // fallback is not, so it only wins once the refractometer/scale heuristics
    // have ruled the device out. Runs regardless of m_scanningForScales.
    const bool isPortalByUuid = device.serviceUuids().contains(QBluetoothUuid(BelkaPortalProtocol::ServiceUuid));
    const bool couldBeOtherSensor = isRefractometerName(device.name())
        || !getScaleType(device).isEmpty();
    if (isPortalByUuid || (BelkaPortalDevice::isPortal(device) && !couldBeOtherSensor)) {
        emit portalDiscovered(device);
        return;
    }

    if (!m_scanningForScales) {
        return;
    }

    // Before scale detection: every DiFluid refractometer name overlaps the broad
    // scale name heuristics.
    if (isRefractometerName(device.name())) {
        for (const auto& existing : m_refractometerDevices) {
            if (getDeviceIdentifier(existing) == getDeviceIdentifier(device)) {
                // No log: this fires on every advertisement (~100-500 ms).
                return;
            }
        }
        m_refractometerDevices.append(device);
        emit refractometersChanged();
        const bool savedMatch = !m_savedRefractometerAddress.isEmpty()
            && deviceIdentifiersMatch(device, m_savedRefractometerAddress);
        // Carries the DECISION as well as the find, so a saved refractometer
        // that appears and then does nothing is explained.
        refractometerInfo(QStringLiteral("Found refractometer: %1 (%2) — %3")
            .arg(device.name(), getDeviceIdentifier(device),
                 savedMatch ? QStringLiteral("saved device, connecting")
                            : (m_userInitiatedScaleScan
                                   ? QStringLiteral("listed for the user's scan, no auto-connect")
                                   : QStringLiteral("not the saved device, no auto-connect"))));

        if (savedMatch) {
            emit refractometerDiscovered(device);
        } else if (m_userInitiatedScaleScan) {
            // User scan — show all devices (emit for UI listing only, not auto-connect)
        }
        return;
    }

    const QString detectedType = getScaleType(device);
    const QString scaleType = scaleTypeForAdvertisement(detectedType, device,
                                                        m_savedScaleAddress, m_savedScaleType);
    if (!scaleType.isEmpty()) {
        const bool bySavedId = detectedType.isEmpty();
        QBluetoothDeviceInfo named = device;
        // Carry the saved name, or the connect would save the empty one over it.
        if (bySavedId && named.name().isEmpty()) named.setName(m_savedScaleName);
        const QString deviceId = getDeviceIdentifier(device);
        for (const auto& entry : m_scales) {
            if (entry.transport == QStringLiteral("ble") && entry.address == deviceId) {
                return;
            }
        }
        ScaleEntry entry;
        entry.device = named;
        entry.type = scaleType;
        entry.transport = QStringLiteral("ble");
        entry.name = named.name();
        entry.address = deviceId;
        m_scales.append(entry);
        emit scalesChanged();
        scaleInfo(QString("Found %1: %2 (%3)%4").arg(scaleType, named.name(), deviceId,
                      bySavedId ? QStringLiteral(", recognised by its saved identifier") : QString()));

        // Discovery is not connection success. Keep the direct-attempt deadline
        // while its transport is busy, and do not reset the driver's setup state.
        if (m_directConnectInProgress && deviceIdentifiersMatch(device, m_directConnectAddress)) {
            auto* transport = m_scaleDevice ? m_scaleDevice->bleTransport() : nullptr;
            if (transport && (transport->isConnecting() || transport->isConnected())) {
                scaleDebug("Direct wake: saved scale found in scan; waiting for the current connection attempt");
                return;
            }
            scaleDebug("Direct wake: connecting to the scanned scale");
            m_directConnectInProgress = false;
            m_directConnectAddress.clear();
            m_scaleDirectAbortTimer->stop();
        }

        // WiFi-to-BLE fallback: accept a Decent BLE scale as a substitute, but
        // only one in the user's saved list (another may be someone else's, and
        // connecting it would save it). The only path that intentionally
        // violates the #440 "primary-only auto-reconnect" guarantee.
        const bool isFallbackFamily = m_wifiFallbackToBleActive
            && m_savedScaleType == ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi)
            && scaleType == QStringLiteral("decent");
        const bool isFallbackCandidate = isFallbackFamily
            && isSavedScale(getDeviceIdentifier(device));
        if (isFallbackFamily && !isFallbackCandidate) {
            // INFO, collapsed per device: without it the log reads "found X" then
            // "not found" with the reason hidden.
            scaleRepeatFailure(QString("WiFi fallback: found %1 (%2) but it is not a saved scale — "
                                       "connect it once in Settings → Connections to use it as a backup")
                                   .arg(device.name(), getDeviceIdentifier(device)),
                               RepeatTier::Info, QStringLiteral("BLEManager"));
            return;
        }

        // Auto-connect rules (BLE path; maybeAutoConnectBrowsedScale mirrors
        // the first for a WiFi primary):
        //   • Saved BLE primary → always auto-connect, even on user-initiated
        //     scans: a "Scan" tap while the scale is offline is itself a
        //     "please reconnect", and the re-save is a no-op on the same record.
        //   • WiFi→BLE fallback candidate → auto-connect (above).
        //   • Anything else during a user-initiated scan → list only; the user
        //     selects via connectToScale().
        //   • Anything else in a background scan → ignore (#440), and don't
        //     silently re-save a scale the user just forgot.
        const bool matchesSaved = !m_savedScaleAddress.isEmpty()
            && deviceIdentifiersMatch(device, m_savedScaleAddress);

        if (!isFallbackCandidate && !matchesSaved) {
            if (m_userInitiatedScaleScan) {
                return;
            }
            if (m_savedScaleAddress.isEmpty()) {
                scaleInfo(QString("No saved scale — listing %1 for manual selection (no auto-connect)")
                               .arg(device.name()));
                return;
            }
            scaleDebug(QString("Ignoring non-primary scale: %1 (%2)").arg(device.name(), getDeviceIdentifier(device)));
            return;
        }

        if (isFallbackCandidate) {
            scaleInfo(QString("WiFi fallback: connecting to BLE Decent scale %1 (%2)")
                           .arg(device.name(), getDeviceIdentifier(device)));
        }

        // Guarded by scaleConnecting(): doStartScan() clears m_scales each
        // cycle, so the saved scale re-enters here every ~15 s while it
        // advertises without connecting, and would push the 20 s deadline out
        // forever.
        if ((!m_scaleDevice || !m_scaleDevice->isConnected()) && !scaleConnecting())
            startScaleConnectionTimer();
        emit scaleDiscovered(named, scaleType);
    }
}

void BLEManager::onScanFinished() {
    // Captured before the flags are cleared: the completion line's tier
    // depends on who asked for the scan.
    const bool wasUserInitiated = m_userInitiatedScaleScan;
    m_scanning = false;
    m_scanningForScales = false;
    m_userInitiatedScaleScan = false;

    // Collapsed — see m_scanCycleLog.
    logScanCycle(m_scanCycleLog, QLatin1String(kKeyScanDone), scanDoneText(),
                 ScanLogSink::Bluetooth);

    // On the scale side, INFO only when the USER started this scan: only
    // scanForDevices() logs a matching "Starting device scan...", and every
    // other scan's completion would be an unpaired line from nowhere. Gated on
    // m_userInitiatedScaleScan, NOT m_scanningForScales — the refractometer
    // hunt sets that too, which would chain INFO pairs while the review page
    // sits open. Not collapsed: a single cycle the user is watching for.
    if (wasUserInitiated) {
        scaleInfo(QStringLiteral("Scan complete"));
    }

    // State the DE1's OUTCOME: otherwise a machine that never appeared leaves
    // ZERO [DE1] lines at INFO+ for the session, indistinguishable from "never
    // looked". NOT in simulator mode, where scale scans complete with no DE1 by
    // design and this would be a pure false alarm.
    if (!m_disabled && !m_de1Connected && m_de1Devices.isEmpty()
        && !m_savedDE1Address.isEmpty()) {
        de1RepeatFailure(QStringLiteral("Scan finished with no DE1 found (saved machine %1 "
                                        "did not appear)").arg(m_savedDE1Address));
    }

    emit scanningChanged();

    // Hunt mode (post-shot review page): restart the scan back-to-back so a
    // refractometer powered on at any moment is seen within one cycle.
    // Scan-finished is the continuation event — no polling timer. Not
    // restarted from onScanError: the background tick recovers from errors.
    // Not gated on m_disabled (the DE1 simulator).
    if (m_refractometerHunt && !m_savedRefractometerAddress.isEmpty()
        && !isRefractometerConnected() && isBluetoothAvailable()) {
        // DEBUG and collapsed: once per cycle, with no backoff, for as long as
        // the page is open. setRefractometerHunt() states on/off at INFO.
        logScanCycle(m_huntChainLog, QLatin1String(kKeyHuntChain), huntChainText(),
                     ScanLogSink::Refractometer);
        m_scanningForScales = true;
        startScan();
    }
}

void BLEManager::onScanError(QBluetoothDeviceDiscoveryAgent::Error error) {
    QString errorMsg;
    // Set for the two errors the user fixes in system settings; selects permissionDenied().
    std::optional<bool> permissionIsLocation;
    switch (error) {
        case QBluetoothDeviceDiscoveryAgent::NoError:
            return;
        case QBluetoothDeviceDiscoveryAgent::PoweredOffError:
            errorMsg = translateUiString("ble.error.bluetoothPoweredOff", "Bluetooth is powered off");
            break;
        case QBluetoothDeviceDiscoveryAgent::InputOutputError:
            errorMsg = translateUiString("ble.error.bluetoothIoError", "Bluetooth I/O error");
            break;
        case QBluetoothDeviceDiscoveryAgent::InvalidBluetoothAdapterError:
            errorMsg = translateUiString("ble.error.invalidAdapter", "Invalid Bluetooth adapter");
            break;
        case QBluetoothDeviceDiscoveryAgent::UnsupportedPlatformError:
            errorMsg = translateUiString("ble.error.unsupportedPlatform", "Platform does not support Bluetooth LE");
            break;
        case QBluetoothDeviceDiscoveryAgent::UnsupportedDiscoveryMethod:
            errorMsg = translateUiString("ble.error.unsupportedDiscoveryMethod", "Unsupported discovery method");
            break;
        case QBluetoothDeviceDiscoveryAgent::LocationServiceTurnedOffError:
            errorMsg = translateUiString("ble.error.locationServicesOff", "Location services are turned off");
            permissionIsLocation = true;
            break;
        case QBluetoothDeviceDiscoveryAgent::MissingPermissionsError:
            // See m_anyBleSuccessThisSession: after BLE has worked this
            // session, suppress the popup and let the next scan tick retry.
            if (m_anyBleSuccessThisSession) {
                // Through scaleRepeatFailure: the flag latches for the session,
                // so a mid-session revocation would otherwise take this branch
                // forever at a tier the view never shows.
                scaleRepeatFailure(QStringLiteral(
                    "Bluetooth scan MissingPermissionsError (permission was OK "
                    "earlier this session — a repeat suggests it no longer is, "
                    "not just a post-resume hiccup); next scan tick retries"));
                m_scanning = false;
                m_scanningForScales = false;
                m_userInitiatedScaleScan = false;
                emit scanningChanged();
                return;
            }
            errorMsg = translateUiString("ble.error.bluetoothPermissionDeniedSettings",
                "Bluetooth permission denied. Please allow Bluetooth access in Settings.");
            permissionIsLocation = false;
            break;
        default:
            errorMsg = translateUiString("ble.error.unknownCode",
                "Bluetooth error (code %1)").arg(static_cast<int>(error));
            break;
    }
    // One wording, both subsystems: a scan error affects both equally.
    const QString scanErrorLine = QStringLiteral("Scan error: %1 (code %2)")
                                      .arg(errorMsg)
                                      .arg(static_cast<int>(error));
    de1Warn(scanErrorLine);
    scaleWarn(scanErrorLine);
    // Debounced (see m_lastScanErrorShown): the reconnect cycle would re-fire
    // the same popup every ~30 s.
    if (errorMsg != m_lastScanErrorShown) {
        m_lastScanErrorShown = errorMsg;
        if (permissionIsLocation)
            emit permissionDenied(*permissionIsLocation, errorMsg);
        else
            emit errorOccurred(errorMsg);
    }
    m_scanning = false;
    m_scanningForScales = false;
    m_userInitiatedScaleScan = false;
    // The fallback scan errored, so the fallback is over. Left armed, main.cpp
    // would treat the user's NEXT BLE pick as a temporary fallback connect.
    m_wifiFallbackToBleActive = false;
    emit scanningChanged();
}

bool BLEManager::isDE1Device(const QBluetoothDeviceInfo& device) const {
    // "BENGLE" is a developer/debug unit.
    QString name = device.name();
    if (name.startsWith("DE1", Qt::CaseInsensitive) ||
        name.startsWith("BENGLE", Qt::CaseInsensitive)) {
        return true;
    }

    QList<QBluetoothUuid> uuids = device.serviceUuids();
    for (const auto& uuid : uuids) {
        if (uuid == DE1::SERVICE_UUID) {
            return true;
        }
    }

    return false;
}

QString BLEManager::getScaleType(const QBluetoothDeviceInfo& device) const {
    ScaleType type = ScaleFactory::detectScaleType(device);
    if (type == ScaleType::Unknown) {
        return "";
    }
    // The canonical type-id (e.g. "decent"), NOT the display name: it is a
    // rename-stable persistence key (known scales, SAW learning, sensorLag).
    return ScaleFactory::scaleTypeId(type);
}

void BLEManager::setScaleDevice(ScaleDevice* scale) {
    if (m_scaleDevice) {
        disconnect(m_scaleDevice, nullptr, this, nullptr);
    }

    m_scaleDevice = scale;

    if (m_scaleDevice) {
        connect(m_scaleDevice, &ScaleDevice::connectedChanged,
                this, &BLEManager::onScaleConnectedChanged);
    }
}

void BLEManager::onScaleConnectedChanged() {
    if (m_scaleDevice && m_scaleDevice->isConnected()) {
        stopScaleConnectionTimer();
        m_scaleDirectAbortTimer->stop();
        m_directConnectInProgress = false;
        m_directConnectAddress.clear();
        resetRepeatFailureBudget();
        const LogCollapse::Collapsed ladderScans =
            m_scaleLadderScanLog.flush(QStringLiteral("scan"), QDateTime::currentMSecsSinceEpoch());
        if (ladderScans.suppressed > 0)
            scaleDebug(QStringLiteral("Auto-reconnect scanned %1 more time(s) over %2 s before this connect")
                           .arg(ladderScans.suppressed).arg(ladderScans.spanMs / 1000));
        // Captured BEFORE the reset below, for the reconnect-browse flag.
        const bool wasWifiFallbackConnect = m_wifiFallbackToBleActive;
        m_wifiFallbackToBleActive = false;
        m_manualWifiConnect = false;
        m_manualBleConnect = false;
        m_lastScanErrorShown.clear();
        m_anyBleSuccessThisSession = true;  // WiFi scales set this too
        m_flowScaleFallbackEmitted = false;  // allow the fallback dialog again
        m_wedgeSince = QDateTime();          // A connecting scale proves the stack isn't wedged (#1309)
        if (m_scaleConnectionFailed) {
            m_scaleConnectionFailed = false;
            emit scaleConnectionFailedChanged();
        }
        // See connectClearsDirectAttemptFailed(). Not solved by clearing
        // m_wifiFallbackToBleActive at the browse's dial: that flag also gates
        // whether an in-flight fallback scan may adopt a BLE scale and whether
        // a second fallback is allowed.
        if (connectClearsDirectAttemptFailed(wasWifiFallbackConnect,
                                             connectedScaleIsWifiPrimary()))
            m_wifiDirectAttemptFailed = false;
        // Deliberately NOT stopping an in-flight reconnect browse: this connect
        // is often the WiFi->BLE FALLBACK started alongside it, and cancelling
        // would strand the user on the fallback. Letting it run costs one
        // bounded 5 s window. Safe because maybeAutoConnectBrowsedScale acts
        // only on an exact saved-primary match: nothing when the primary is
        // connected, wifiPrimaryReachable -> switchToWifiPrimary when a backup
        // is, and the plain emit only when nothing is connected.
        scaleDebug(QStringLiteral("Scale connected"));
        emit scaleConnected();
    } else {
        // DEBUG: ScaleDevice's "<name> DISCONNECTED" is the line that reports
        // the drop.
        scaleDebug(QStringLiteral("Scale disconnected"));
        emit scaleDisconnected();
    }
}

void BLEManager::abortScaleDirectConnectIfPending(const QString& reason) {
    m_scaleDirectAbortTimer->stop();
    // Only a foreground direct-connect parks a controller.
    if (!m_directConnectInProgress) return;
    if (m_scaleDevice && m_scaleDevice->isConnected()) return;  // connect raced in

    auto* transport = m_scaleDevice ? m_scaleDevice->bleTransport() : nullptr;
    if (transport && transport->isConnected()) {
        // The link is up; service discovery keeps the overall setup deadline.
        return;
    }

    // DEBUG: the scan carries on and either finds the scale or ends in the
    // not-found line; out of range at launch is the common case.
    scaleDebug(QString("Direct connect not established (%1) — aborting and restarting scan").arg(reason));
    m_directConnectInProgress = false;
    m_directConnectAddress.clear();

    // Via the transport: the controller lives in ScaleBleTransport, NOT in
    // ScaleDevice::m_controller (null for transport-based scales).
    // disconnectFromDevice() severs the controller's signals first, so no
    // spurious disconnected() cascade fires.
    if (transport) {
        transport->disconnectFromDevice();
    }

    // A fresh cycle, so duplicate filtering cannot hide the scale. Restore
    // m_userInitiatedScaleScan, which stopScan() clears, so a user's scan is
    // not demoted.
    const bool wasUserInitiated = m_userInitiatedScaleScan;
    if (m_scanning)
        stopScan();
    m_scanningForScales = true;
    m_userInitiatedScaleScan = wasUserInitiated;
    startScan();
}

void BLEManager::onScaleConnectionTimeout() {
    // Direct emit, not stopScaleConnectionTimer(): Qt stops a single-shot
    // QTimer BEFORE emitting timeout() (qtbase/src/corelib/kernel/qtimer.cpp,
    // timerEvent()), so that helper's "already inactive" guard would swallow
    // the emit and leave "Connecting..." stuck.
    emit scaleConnectingChanged();
    m_scaleDirectAbortTimer->stop();

    // A transport still holding anything at the overall timeout is stuck and
    // must be torn down before the retry/fallback below. Three shapes:
    //  - a parked foreground direct-connect (controller held in Connecting,
    //    #1303) that the ~4s abort has not cleared;
    //  - a link that came up but whose setup stalled pre-ready — the driver's
    //    watchdog isn't armed yet, and a connected peripheral doesn't
    //    advertise, so the retry scans can never find it (#1519);
    //  - a connect started from SCAN discovery still held in Connecting (no
    //    m_directConnectInProgress), which makes every retry a duplicate.
    // Clear the direct-connect flag FIRST so any signal emitted during
    // teardown can't re-enter abortScaleDirectConnectIfPending.
    const bool notConnected = !(m_scaleDevice && m_scaleDevice->isConnected());
    const bool wasParked = m_directConnectInProgress && notConnected;
    m_directConnectInProgress = false;
    m_directConnectAddress.clear();
    if (notConnected) {
        auto* transport = m_scaleDevice ? m_scaleDevice->bleTransport() : nullptr;
        // Gate on the transport actually holding something — the retry ladder
        // hits this timeout every cycle while the scale is simply absent.
        const bool holdingUnresolvedConnect = transport && transport->isConnecting();
        if (transport && (wasParked || transport->isConnected() || holdingUnresolvedConnect)) {
            scaleWarn(wasParked
                ? QStringLiteral("Scale connection timeout — tearing down parked direct-connect controller")
                : holdingUnresolvedConnect
                    ? QStringLiteral("Scale connection timeout — tearing down a connect still held in Connecting")
                    : QStringLiteral("Scale connection timeout — tearing down stuck connection setup"));
            transport->disconnectFromDevice();
        }
    }

    if (m_scaleDevice && m_scaleDevice->isConnected()) {
        return;  // connection raced in
    }

    // Consume the manual markers (see m_manualWifiConnect / m_manualBleConnect).
    const bool manualWifiAttempt = m_manualWifiConnect;
    const QString manualHost = m_pendingWifiHostname;
    m_manualWifiConnect = false;
    const bool manualBleAttempt = m_manualBleConnect;
    m_manualBleConnect = false;

    // INFO: a scale that is switched off is not a fault.
    scaleRepeatFailure(QStringLiteral("Scale connection timeout — not found"), RepeatTier::Info,
                       QStringLiteral("BLEManager"));

    // Heartbeat for the BLE-stack-wedge detector (#1309); an absent scale alone
    // can't trigger an adapter cycle.
    evaluateBleWedge(QStringLiteral("scale-timeout"));

    // A manual entry that didn't validate: return BEFORE the FlowScale
    // fallback. The address was never persisted (#1281), so nothing to undo.
    if (manualWifiAttempt) {
        scaleWarn(QString("Manual WiFi scale validation failed for %1").arg(manualHost));
        emit manualWifiValidationFailed(manualHost);
        emit disconnectScaleRequested();   // tear down the half-open WiFi driver
        return;
    }

    // WiFi-saved scale that didn't connect → one BLE scan for the same scale
    // family before FlowScale, once per saved-scale cycle.
    if (!manualWifiAttempt && !manualBleAttempt
            && m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)) {
        // Browse HERE, at the failure, not on the next reconnect tick — that
        // tick may never come: once the fallback connects a BLE scale the
        // ladder stops calling tryDirectConnectToScale. A log shows two
        // timeouts 20 s apart with no second "Direct wake (WiFi)" between them.
        //
        // Set before the browse so the gate reads true; cleared per
        // connectClearsDirectAttemptFailed().
        m_wifiDirectAttemptFailed = true;
        startReconnectBrowseIfNeeded();
        if (!m_wifiFallbackToBleActive) {
            // With no BLE scale saved the fallback scan could connect nothing; it
            // would only delay the next WiFi attempt by its 20 s.
            if (hasSavedBleScale()) {
                beginWifiFallbackToBleScan();
                return;
            }
            scaleRepeatFailure(QString("WiFi scale %1 unreachable — no saved Bluetooth scale to fall back to")
                                   .arg(m_savedScaleAddress.mid(QStringLiteral("wifi:").size())),
                               RepeatTier::Info, QStringLiteral("BLEManager"));
        }
    }

    m_scaleConnectionFailed = true;
    emit scaleConnectionFailedChanged();

    if (!m_flowScaleFallbackEmitted) {
        m_flowScaleFallbackEmitted = true;
        scaleInfo(QStringLiteral("Scale not found — using FlowScale"));
        emit flowScaleFallback();
    }

    // Always, even when the dialog gate has fired: scaleRetryNeeded re-arms
    // main.cpp's reconnect timer, which a scale-type change may have stopped.
    emit scaleRetryNeeded();
}

bool BLEManager::isSavedScale(const QString& deviceId) const {
    if (!m_savedScaleAddresses || deviceId.isEmpty()) return false;
    return m_savedScaleAddresses().contains(deviceId, Qt::CaseInsensitive);
}

bool BLEManager::hasSavedBleScale() const {
    if (!m_savedScaleAddresses) return false;
    const QStringList addresses = m_savedScaleAddresses();
    return std::any_of(addresses.cbegin(), addresses.cend(), [](const QString& address) {
        return !address.isEmpty()
            && !address.startsWith(QLatin1String("wifi:"), Qt::CaseInsensitive)
            && !address.startsWith(QLatin1String("usb:"), Qt::CaseInsensitive)
            && !address.startsWith(QLatin1String("sim:"), Qt::CaseInsensitive);
    });
}

// A failing WiFi primary falls back to BLE and returns once reachable (switchToWifiPrimary());
// a BLE primary is never moved onto WiFi, because Bluetooth is the more reliable transport.
void BLEManager::beginWifiFallbackToBleScan() {
    if (m_firmwareUpdateActive) return;
    const QString hostname = m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)
        ? m_savedScaleAddress.mid(QStringLiteral("wifi:").size())
        : QString();

    // Bail BEFORE arming the fallback state, or the next user scan could
    // auto-connect a saved Decent BLE scale via isFallbackCandidate.
    if (!isBluetoothAvailable()) {
        scaleRepeatFailure(QString("WiFi scale %1 unreachable and Bluetooth unavailable "
                                   "— fallback to BLE skipped").arg(hostname));
        m_scaleConnectionFailed = true;
        emit scaleConnectionFailedChanged();
        if (!m_flowScaleFallbackEmitted) {
            m_flowScaleFallbackEmitted = true;
            emit flowScaleFallback();
        }
        // A give-up must re-arm the retry ladder, as in onScaleConnectionTimeout.
        emit scaleRetryNeeded();
        return;
    }

    m_wifiFallbackToBleActive = true;
    scaleRepeatFailure(QString("WiFi scale %1 unreachable — trying Bluetooth").arg(hostname));

    // Bounds the fallback scan; its timeout reaches FlowScale, since
    // m_wifiFallbackToBleActive blocks a second fallback cycle.
    startScaleConnectionTimer();

    m_scanningForScales = true;
    if (!m_scanning) {
        startScan();
    }
}

void BLEManager::probeWifiPrimaryReachable(const QString& ip) {
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::WifiScale);
    // Frames per the openscale WS protocol. A bare TCP connect to port 80 is
    // not enough: a user's gateway typed as the scale address answered it, and
    // the app cycled BLE↔WiFi every ~30 s (#1281).
    constexpr int kProbeTimeoutMs = 3500;

    cancelWifiProbe();  // at most one probe in flight

    // A browsed address left by a request main.cpp declined (mid-shot) would
    // outrank the IP this probe verifies. See m_browsedPrimaryIp.
    m_browsedPrimaryIp.clear();

    if (ip.isEmpty()) {
        emit wifiPrimaryReachable(false);
        return;
    }

    m_wifiProbeWebSocket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    m_wifiProbeTimer = new QTimer(this);
    m_wifiProbeTimer->setSingleShot(true);

    // Resolve exactly once: members are nulled up front so any later signal
    // short-circuits.
    auto finish = [this](bool reachable) {
        if (!m_wifiProbeWebSocket) return;  // already resolved
        QWebSocket* sock = m_wifiProbeWebSocket;
        QTimer* timer = m_wifiProbeTimer;
        m_wifiProbeWebSocket = nullptr;
        m_wifiProbeTimer = nullptr;
        timer->stop();
        timer->deleteLater();
        sock->disconnect();   // drop our slots before abort()
        sock->abort();
        sock->deleteLater();
        emit wifiPrimaryReachable(reachable);
    };

    connect(m_wifiProbeWebSocket, &QWebSocket::textMessageReceived, this,
            [finish](const QString& message) {
        // Same recognition contract as DecentScaleWifi::onRecognizedAsHds.
        const QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8());
        if (!doc.isObject()) { finish(false); return; }
        const QJsonObject obj = doc.object();
        const QString type = obj.value(QStringLiteral("type")).toString();
        const bool isSnapshot = type.isEmpty()
            && obj.value(QStringLiteral("grams")).isDouble();
        const bool isStatus = (type == QStringLiteral("status"));
        finish(isSnapshot || isStatus);
    });
    connect(m_wifiProbeWebSocket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred),
            this, [finish](QAbstractSocket::SocketError) { finish(false); });
    connect(m_wifiProbeWebSocket, &QWebSocket::disconnected, this,
            [finish]() { finish(false); });
    connect(m_wifiProbeTimer, &QTimer::timeout, this, [finish]() { finish(false); });

    const QUrl url(QStringLiteral("ws://%1/snapshot").arg(ip));
    scaleDebug(QString("Probing WiFi primary at %1 (%2 ms, HDS verify)")
                       .arg(ip).arg(kProbeTimeoutMs));
    m_wifiProbeTimer->start(kProbeTimeoutMs);
    m_wifiProbeWebSocket->open(url);
}

void BLEManager::cancelWifiProbe() {
    if (m_wifiProbeTimer) {
        m_wifiProbeTimer->stop();
        m_wifiProbeTimer->deleteLater();
        m_wifiProbeTimer = nullptr;
    }
    if (m_wifiProbeWebSocket) {
        m_wifiProbeWebSocket->disconnect();
        m_wifiProbeWebSocket->abort();
        m_wifiProbeWebSocket->deleteLater();
        m_wifiProbeWebSocket = nullptr;
    }
}

bool BLEManager::connectedScaleIsWifiPrimary() const {
    if (!m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive))
        return false;
    if (!m_scaleDevice || !m_scaleDevice->isConnected()) return false;
    return m_scaleDevice->type()
           == ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi);
}

void BLEManager::switchToWifiPrimary() {
    if (!m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)) {
        return;
    }
    const QString hostname = m_savedScaleAddress.mid(QStringLiteral("wifi:").size());
    scaleInfo(QStringLiteral("WiFi primary %1 reachable again — switching back from backup").arg(hostname));

    // The timer recovers a surprise failure (e.g. the IP reassigned between
    // probe and dial) through the WiFi->BLE fallback.
    m_wifiFallbackToBleActive = false;
    startScaleConnectionTimer();
    emit disconnectScaleRequested();
    // After a probe m_browsedPrimaryIp is empty and connectToHost() dials the
    // persisted cache it validated. After a browse the browsed address must
    // win: a stale cache is why the browse ran.
    setPendingWifiConnect(hostname, m_browsedPrimaryIp);
    m_browsedPrimaryIp.clear();
    emit scaleDiscovered(QBluetoothDeviceInfo{}, ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi));
}

void BLEManager::setSavedScaleAddress(const QString& address, const QString& type, const QString& name) {
    // A different saved scale starts a new absence, so its ladder announces itself.
    if (address != m_savedScaleAddress)
        m_scaleLadderScanLog.flush(QStringLiteral("scan"), QDateTime::currentMSecsSinceEpoch());
    m_savedScaleAddress = address;
    m_savedScaleType = type;
    m_savedScaleName = name;
    // The reconnect-browse state belongs to the scale that WAS saved; this is
    // the one funnel every saved-address change goes through.
    m_wifiDirectAttemptFailed = false;
    m_browsedPrimaryIp.clear();
}

void BLEManager::startScaleConnectionTimer() {
    const bool wasConnecting = scaleConnecting();
    m_scaleConnectionTimer->start();
    if (!wasConnecting)
        emit scaleConnectingChanged();
}

void BLEManager::stopScaleConnectionTimer() {
    if (!scaleConnecting()) return;
    m_scaleConnectionTimer->stop();
    emit scaleConnectingChanged();
}

void BLEManager::resetScaleConnectionState() {
    // Do NOT reset m_scaleConnectionFailed (keeps "Not found" during retries)
    // or m_flowScaleFallbackEmitted (no re-shown dialog); both reset on connect.
    m_directConnectInProgress = false;
    m_directConnectAddress.clear();
    stopScaleConnectionTimer();
    m_scaleDirectAbortTimer->stop();
}

void BLEManager::cancelScaleReconnectAttempt() {
    // Its 20 s timeout ends a pending manual validation; stopping that timer
    // must end it too, or the request stays "busy".
    cancelManualWifiValidation();
    resetScaleConnectionState();
    m_scaleConnectDeferred = false;  // a deferred GATT-queue release
    // The fallback scan may be shared with a DE1 scan, so leave it running and
    // close the gate that lets it take a saved BLE Decent scale.
    m_wifiFallbackToBleActive = false;
    if (m_reconnectDiscovery)
        m_reconnectDiscovery->stopBrowse();
}

void BLEManager::clearSavedScale() {
    scaleInfo(QStringLiteral("Forgetting scale %1 (%2)").arg(m_savedScaleName, m_savedScaleAddress));
    // So no pending attempt lands against a forgotten scale.
    cancelScaleReconnectAttempt();
    m_manualBleConnect = false;
    setSavedScaleAddress(QString(), QString(), QString());
    m_scaleConnectionFailed = false;
    m_flowScaleFallbackEmitted = false;
    emit scaleConnectionFailedChanged();
    // Stop any pending auto-reconnect timer in main.cpp
    emit disconnectScaleRequested();
}

void BLEManager::cancelManualWifiValidation() {
    const QString hostname = m_pendingWifiHostname;
    m_manualWifiConnect = false;
    // Emitted regardless of m_manualWifiConnect: the socket may have connected
    // (clearing it) while HDS recognition is still pending. The service ignores
    // this when no request is open.
    emit manualWifiValidationCancelled(hostname);
}

// === Refractometer support ===

QVariantList BLEManager::discoveredRefractometers() const {
    QVariantList result;
    for (const auto& device : m_refractometerDevices) {
        QVariantMap map;
        map["name"] = device.name();
        map["address"] = getDeviceIdentifier(device);
        map["type"] = QStringLiteral("DiFluid R2");
        result.append(map);
    }
    return result;
}

bool BLEManager::isRefractometerConnected() const {
    // A raw pointer crashes here during teardown. See the declaration.
    return m_refractometerDevice && m_refractometerDevice->isConnected();
}

QBluetoothDeviceInfo BLEManager::getRefractometerDeviceInfo(const QString& address) const {
    for (const auto& device : m_refractometerDevices) {
        if (deviceIdentifiersMatch(device, address)) {
            return device;
        }
    }
    return QBluetoothDeviceInfo();
}

void BLEManager::connectToRefractometer(const QString& address) {
    if (m_firmwareUpdateActive) return;
    QBluetoothDeviceInfo info = getRefractometerDeviceInfo(address);
    if (info.isValid()) {
        refractometerInfo(QString("Connecting to refractometer: %1 (%2)").arg(info.name(), address));
        emit refractometerDiscovered(info);
    }
}

void BLEManager::setSavedRefractometerAddress(const QString& address, const QString& name) {
    m_savedRefractometerAddress = address;
    m_savedRefractometerName = name;
}

void BLEManager::clearSavedRefractometer() {
    m_savedRefractometerAddress.clear();
    m_savedRefractometerName.clear();
    // Through the setter, which severs the handlers installed alongside the
    // pointer on a device that outlives this call. MUST stay ahead of
    // disconnectRefractometerRequested: during a hunt this emission can arm
    // the reconnect timer, which that request's handler stops last.
    setRefractometerDevice(nullptr);
    emit disconnectRefractometerRequested();
}

void BLEManager::reportRefractometerConnectFailure(const QString& error) {
    if (m_refractometerConnectFailureReported) {
        refractometerDebug(QStringLiteral("Connect failure already shown this review session"));
        return;
    }
    m_refractometerConnectFailureReported = true;
    emit refractometerErrorOccurred(error);
}

void BLEManager::setRefractometerDevice(RefractometerDevice* device) {
    // The instance addresses are the point: two different non-null values are
    // how CHURN (a second Refractometer created while the first is connected)
    // reads in a log.
    refractometerDebug(QStringLiteral("Holder: old=%1 new=%2")
        .arg(m_refractometerDevice ? QString::number(reinterpret_cast<quintptr>(m_refractometerDevice.data()), 16)
                                    : QStringLiteral("none"),
             device ? QString::number(reinterpret_cast<quintptr>(device), 16)
                     : QStringLiteral("none")));
    // See the Connection members. Disconnecting a default Connection is a no-op.
    QObject::disconnect(m_refractometerConnectedConn);
    QObject::disconnect(m_refractometerDestroyedConn);
    m_refractometerDevice = device;
    if (m_refractometerDevice) {
        m_refractometerConnectedConn =
        connect(m_refractometerDevice, &RefractometerDevice::connectedChanged,
                this, [this]() {
            if (isRefractometerConnected()) m_refractometerConnectFailureReported = false;
            emit refractometerConnectedChanged();
            // onScanFinished only re-chains a scan already in flight, and none
            // is once we were connected, so re-kick the chain if the R2 drops.
            if (m_refractometerHunt && !isRefractometerConnected() && !m_scanningForScales) {
                refractometerInfo(QStringLiteral("Disconnected while the review page "
                                                 "is open — restarting the scan"));
                tryDirectConnectToRefractometer();
            }
        });
        // The QPointer self-nulls but tells no observer; emit so our property
        // is right without relying on QML's context-property destroyed() hook.
        // Every non-teardown path calls setRefractometerDevice(nullptr) first,
        // so this normally fires only at app exit — hence DEBUG.
        m_refractometerDestroyedConn =
        connect(m_refractometerDevice, &QObject::destroyed, this, [this]() {
            refractometerDebug(QStringLiteral(
                "Destroyed with the holder still set — reporting disconnected. "
                "Expected at app exit; anywhere else means a path skipped "
                "setRefractometerDevice(nullptr)."));
            emit refractometerConnectedChanged();
        });
    }
    emit refractometerConnectedChanged();
}

void BLEManager::tryDirectConnectToRefractometer() {
    if (m_firmwareUpdateActive) return;
    // The single chokepoint every auto-reconnect path funnels through, so the
    // hunt gate scopes them all (see isRefractometerHunt()). Manual pairing goes
    // through connectToRefractometer() and is unaffected.
    //
    // Nothing is set until all checks pass: with Bluetooth off a scan flag set
    // early would never be cleared.
    QString skipReason;
    if (!m_refractometerHunt) {
        skipReason = QStringLiteral("the post-shot review page is closed");
    } else if (m_savedRefractometerAddress.isEmpty()) {
        skipReason = QStringLiteral("no refractometer is paired");
    } else if (!isBluetoothAvailable()) {
        skipReason = QStringLiteral("Bluetooth is unavailable — the reconnect tick will retry");
    } else if (m_scanningForScales) {
        skipReason = QStringLiteral("a scan is already in flight");
    }
    if (!skipReason.isEmpty()) {
        refractometerDebug(QStringLiteral("Auto-reconnect skipped: %1").arg(skipReason));
        return;
    }

    // The scale-scan flag also makes onDeviceDiscovered take refractometers.
    refractometerDebug(QStringLiteral("Auto-reconnect scanning for %1")
                           .arg(m_savedRefractometerAddress));
    m_scanningForScales = true;
    startScan();
}

void BLEManager::setRefractometerHunt(bool active, const QString& reason) {
    if (m_refractometerHunt == active) {
        return;
    }
    m_refractometerHunt = active;
    if (active) {
        m_refractometerConnectFailureReported = false;
        m_refractometerHuntTimer.start();
        m_refractometerHuntScanRequests = 0;
    }
    // Before the transition line, on BOTH edges: ON must not carry the
    // previous review session's tally into this one.
    flushScanCycle(m_huntChainLog, QLatin1String(kKeyHuntChain), huntChainText(),
                   ScanLogSink::Refractometer);
    if (active) {
        refractometerInfo(QStringLiteral("Hunt ON — scans will chain back-to-back while a saved refractometer is disconnected"));
    } else {
        refractometerInfo(QStringLiteral("Hunt OFF: outcome=%1 reason=%2 scanRequests=%3 durationSec=%4 — reconnect suspended until review reopens")
            .arg(isRefractometerConnected() ? QStringLiteral("connected") : QStringLiteral("not-connected"),
                 reason.isEmpty() ? QStringLiteral("caller-disabled") : DecenzaLog::field(reason))
            .arg(m_refractometerHuntScanRequests)
            .arg(m_refractometerHuntTimer.isValid() ? m_refractometerHuntTimer.elapsed() / 1000.0 : 0.0, 0, 'f', 1));
        m_refractometerHuntTimer.invalidate();
    }
    if (active && !isRefractometerConnected()) {
        tryDirectConnectToRefractometer();
    }
    emit refractometerHuntChanged(active);
}

void BLEManager::setSavedDE1Address(const QString& address, const QString& name) {
    m_savedDE1Address = address;
    m_savedDE1Name = name;
}

void BLEManager::tryDirectConnectToDE1() {
    if (m_disabled) {
        de1Debug(QStringLiteral("tryDirectConnectToDE1 - disabled (simulator mode)"));
        return;
    }

    if (m_savedDE1Address.isEmpty()) {
        de1Debug(QStringLiteral("tryDirectConnectToDE1 - no saved DE1 address"));
        return;
    }

    if (!isBluetoothAvailable()) {
        de1Debug(QStringLiteral("tryDirectConnectToDE1 - Bluetooth is powered off, skipping"));
        return;
    }

    // Already connected/connecting is checked by main.cpp's de1Discovered handler.
    QString deviceName = m_savedDE1Name.isEmpty() ? "DE1" : m_savedDE1Name;

    // Same identifier-driven choice as tryDirectConnectToScale: a direct GATT
    // connect needs a real MAC, and on CoreBluetooth backends (iOS and macOS)
    // the saved identifier is a device UUID. Not an error — just not dialable.
    QString upperAddress = m_savedDE1Address.toUpper();
    QBluetoothAddress address(upperAddress);
    if (address.isNull()) {
        de1Info(QStringLiteral("Direct wake: scanning for %1 (identifier %2 is not a MAC)")
                    .arg(deviceName, m_savedDE1Address));
        if (!m_scanning) {
            startScan();
        }
        return;
    }
    QBluetoothDeviceInfo deviceInfo(address, deviceName, QBluetoothDeviceInfo::LowEnergyCoreConfiguration);

    de1Info(QStringLiteral("Direct wake: connecting to %1 at %2").arg(deviceName, upperAddress));

    // No gate is set here: this emit is a REQUEST main.cpp may decline. The
    // DE1's own state drives noteDe1Connecting().
    emit de1Discovered(deviceInfo);

    if (!m_scanning) {
        startScan();
    }
}

void BLEManager::scanForDevices() {
    if (m_firmwareUpdateActive) return;
    // m_disabled is intentionally not checked: real scales and refractometers
    // can be tested against a simulated DE1.
    scaleInfo("Starting device scan...");
    m_scaleConnectionFailed = false;
    m_flowScaleFallbackEmitted = false;
    resetRepeatFailureBudget();
    emit scaleConnectionFailedChanged();

    // Bluetooth availability gates ONLY the BLE leg, below: WiFi and USB need
    // no radio.

    // Restart so the scan includes scales.
    if (m_scanning) {
        stopScan();
    }

    // Set flags AFTER stopScan (which clears them)
    m_scanningForScales = true;
    m_userInitiatedScaleScan = true;
    // A user scan ends any WiFi-to-BLE fallback, or main.cpp would treat the
    // user's explicit pick as a temporary fallback and not persist it.
    m_wifiFallbackToBleActive = false;
    if (isBluetoothAvailable()) {
        startScan();
    } else {
        // Clear the flags startScan() would have consumed.
        BT_INFO_TAGGED("BLEManager", QStringLiteral("Bluetooth unavailable — scanning WiFi and USB only"));
        scaleInfo(QStringLiteral("Bluetooth unavailable — scanning WiFi and USB only"));
        m_scanningForScales = false;
        m_userInitiatedScaleScan = false;
    }

    // BOTH mechanisms run every time: a LAN can hold a v3.0.9+ scale
    // that advertises DNS-SD and an older one that only answers to its
    // hostname. The browse runs alongside the ~15 s BLE scan because its first
    // callback is the resolver's cache, stale instances included, pruned
    // seconds later.
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::WifiScale);
    ensureWifiDiscovery();
    m_wifiDiscovery->browse(15000);
    m_wifiDiscovery->probe(WifiScaleDiscovery::defaultFallbackHostnames(),
                           WifiScaleDiscovery::kHdsResolveTimeoutMs);

    // Fresh start: drop the results and their rows so a departed scale stops
    // being listed; within the cycle the list is add-only.
    m_wifiResults.clear();
    clearWifiScaleRows();

    // An immediate USB pass, rather than waiting up to 2 s for the background
    // poll. Not on iOS: main.cpp wires no USB there, so nothing would ever
    // clear the flag and `scanning` would stay true for good.
#ifndef Q_OS_IOS
    m_usbProbeInFlight = true;
    emit usbProbeRequested();
#endif

    emit scanningChanged();
}

void BLEManager::browseWifiScales(int timeoutMs) {
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::WifiScale);
    ensureWifiDiscovery();
    m_wifiResults.clear();
    clearWifiScaleRows();
    scaleDebug(QString("WiFi-only discovery requested (backend=%1, %2 ms)")
                       .arg(MdnsResolver::activeBrowseBackendName())
                       .arg(timeoutMs));
    m_wifiDiscovery->browse(timeoutMs);
    m_wifiDiscovery->probe(WifiScaleDiscovery::defaultFallbackHostnames(),
                           WifiScaleDiscovery::kHdsResolveTimeoutMs);
    emit scanningChanged();
}

QVariantList BLEManager::wifiScaleResults() const {
    QVariantList out;
    for (const WifiScaleResult& r : m_wifiResults) {
        QVariantMap m;
        m["instanceName"] = r.instanceName;
        m["mdnsName"] = r.mdnsName;
        m["hostname"] = r.hostname;
        m["address"] = r.address;
        m["port"] = r.port;
        m["path"] = r.path;
        m["firmwareVersion"] = r.firmwareVersion;
        m["foundBy"] = r.foundBy == WifiScaleResult::Source::Browse
            ? QStringLiteral("browse") : QStringLiteral("fallback");
        out.append(m);
    }
    return out;
}

void BLEManager::rebuildWifiScaleRows() {
    // Rebuild rather than patch: a later arrival can make an earlier row's
    // label ambiguous. Still add-only within a scan, since m_wifiResults only
    // grows until the next scan clears it.
    const QHash<QString, QString> labels = WifiScaleResultUtil::labelsByHostname(m_wifiResults);

    bool changed = false;
    for (const WifiScaleResult& r : m_wifiResults) {
        const QString key = WifiScaleResultUtil::normalizeHostname(r.hostname);
        const QString address = QStringLiteral("wifi:") + key;
        const QString name = QString("%1 (WiFi)").arg(labels.value(key, key));

        // Match on the saved-address handle, which is hostname-derived and so
        // survives a DHCP lease change. Matching on resolvedIp would strand the
        // old row and add a second one for the same scale.
        qsizetype existing = -1;
        for (qsizetype i = 0; i < m_scales.size(); ++i) {
            if (m_scales[i].transport == QStringLiteral("wifi")
                    && m_scales[i].address == address) {
                existing = i;
                break;
            }
        }

        if (existing < 0) {
            ScaleEntry entry;
            entry.type = ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi);
            entry.transport = QStringLiteral("wifi");
            entry.name = name;
            entry.address = address;
            entry.resolvedIp = r.address;
            entry.wsPort = r.port;
            entry.wsPath = r.path;
            m_scales.append(entry);
            scaleInfo(QString("Found %1 (%2)").arg(entry.name, entry.address));
            changed = true;
        } else {
            // resolvedIp tracks the latest (DHCP-moved) address; `address`,
            // the identity, stays put.
            ScaleEntry& e = m_scales[existing];
            if (e.name != name || e.resolvedIp != r.address
                    || e.wsPort != r.port || e.wsPath != r.path) {
                e.name = name;
                e.resolvedIp = r.address;
                e.wsPort = r.port;
                e.wsPath = r.path;
                changed = true;
            }
        }
    }

    if (changed)
        emit scalesChanged();
}

void BLEManager::clearWifiScaleRows() {
    // Only at the START of a user-initiated scan — NOT in doStartScan(), which
    // the refractometer reconnect calls every ~30 s.
    bool removed = false;
    for (qsizetype i = m_scales.size() - 1; i >= 0; --i) {
        if (m_scales[i].transport == QStringLiteral("wifi")) {
            m_scales.removeAt(i);
            removed = true;
        }
    }
    if (removed)
        emit scalesChanged();
}

QString BLEManager::pendingWifiDisplayName() const {
    // ALWAYS from the hostname, never the DNS-SD instance name: two unrenamed
    // scales both advertise "Half Decent Scale", and Known Devices persists
    // this label.
    return WifiScaleResultUtil::wifiScaleDisplayName(m_pendingWifiHostname);
}

void BLEManager::setPendingWifiConnect(const QString& hostname, const QString& resolvedIp,
                                       quint16 port, const QString& path) {
    m_pendingWifiHostname = hostname;
    m_pendingWifiResolvedIp = resolvedIp;
    m_pendingWifiPort = port;
    m_pendingWifiPath = path;
}

void BLEManager::onUsbProbeFinished() {
    if (!m_usbProbeInFlight) return;
    m_usbProbeInFlight = false;
    emit scanningChanged();
}

void BLEManager::ensureWifiDiscovery() {
    if (m_wifiDiscovery) return;
    m_wifiDiscovery = new WifiScaleDiscovery(this);
    // Each transport finishing changes the composite `scanning` property.
    // `ran` false means it could not run at all (no backend, socket refused,
    // Local Network denied), which devices_wifi action=results reports.
    connect(m_wifiDiscovery, &WifiScaleDiscovery::probeFinished, this,
            [this](bool ran) { m_lastWifiProbeRan = ran; emit scanningChanged(); });
    connect(m_wifiDiscovery, &WifiScaleDiscovery::browseFinished, this,
            [this](bool ran) { m_lastWifiBrowseRan = ran; emit scanningChanged(); });
    // One handler for both the user scan and the saved-scale direct-wake.
    connect(m_wifiDiscovery, &WifiScaleDiscovery::resultFound, this,
        [this](const WifiScaleResult& result) {
            const QString hostname = result.hostname;
            const QString resolvedAddress = result.address;
            const QString address = QStringLiteral("wifi:") + hostname;
            // Fields in full: a mismatch between hostname, resolved IP and saved
            // address IS the usual bug, and this fires per browse, not per
            // advertisement.
            scaleInfo(QStringLiteral("Found WiFi scale: %1 -> %2 (address=%3, "
                                     "instance=%4, fw=%5, userInitiatedScan=%6, "
                                     "saved=%7)")
                          .arg(hostname, resolvedAddress, address,
                               result.instanceName, result.firmwareVersion,
                               m_userInitiatedScaleScan ? QStringLiteral("true")
                                                        : QStringLiteral("false"),
                               m_savedScaleAddress));

            // One authoritative collection; the rows are DERIVED from it.
            if (WifiScaleResultUtil::upsertByHostname(m_wifiResults, result))
                rebuildWifiScaleRows();

            maybeAutoConnectBrowsedScale(result);
        });
}

void BLEManager::maybeAutoConnectBrowsedScale(const WifiScaleResult& result) {
    // Matching the saved primary is itself the anti-hijack guard, so this runs
    // during user scans too (see onDeviceDiscovered's rules).
    if (!browsedScaleIsSavedPrimary(result.hostname, m_savedScaleAddress)) return;

    // Already on the primary: routine for every caller, and both branches
    // below are wrong for it — the switch-back would log a phantom backup.
    if (connectedScaleIsWifiPrimary()) return;

    // A non-WiFi scale is connected — normally the WiFi->BLE fallback. A plain
    // scaleDiscovered emit would be SILENTLY DROPPED by main.cpp's single-scale
    // invariant (at most one physical scale, capping forced-HIGH BLE links at
    // two), which must not be bypassed. wifiPrimaryReachable is re-validated
    // against the machine phase (no shot interrupted) and lands in
    // switchToWifiPrimary(), which drops the backup BEFORE emitting.
    if (m_scaleDevice && m_scaleDevice->isConnected()) {
        // See m_browsedPrimaryIp: the persisted cache is the stale one.
        m_browsedPrimaryIp = result.address;
        scaleInfo(QStringLiteral("Reconnect browse found the saved primary %1 at %2 while a "
                                 "backup scale is connected — requesting switch-back")
                      .arg(result.hostname, result.address));
        emit wifiPrimaryReachable(true);
        return;
    }
    setPendingWifiConnect(result.hostname, result.address, result.port, result.path);
    emit scaleDiscovered(QBluetoothDeviceInfo{}, ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi));
}

void BLEManager::ensureReconnectDiscovery() {
    if (m_reconnectDiscovery) return;
    m_reconnectDiscovery = new WifiScaleDiscovery(this);
    // resultFound only: browseFinished/probeFinished drive user-scan state
    // (m_lastWifi*Ran, scanningChanged).
    connect(m_reconnectDiscovery, &WifiScaleDiscovery::resultFound, this,
        [this](const WifiScaleResult& result) {
            scaleInfo(QStringLiteral("Reconnect browse found WiFi scale: %1 -> %2 (saved=%3)")
                          .arg(result.hostname, result.address, m_savedScaleAddress));
            // NOT upserted into m_wifiResults: that is the user's scan output.
            maybeAutoConnectBrowsedScale(result);
        });
}

void BLEManager::startReconnectBrowseIfNeeded() {
    const bool browsing = m_reconnectDiscovery && m_reconnectDiscovery->isBrowsing();
    if (!shouldBrowseOnReconnect(m_savedScaleAddress, m_wifiDirectAttemptFailed, browsing))
        return;

    ensureReconnectDiscovery();
    // Browse only: the driver's own resolve already covers A-queries.
    m_reconnectDiscovery->browse(kReconnectBrowseTimeoutMs);
}

void BLEManager::requestScaleReconnectRampRestart(const QString& reason, int firstDelayMs) {
    emit scaleReconnectRampRestartRequested(reason, firstDelayMs);
}

void BLEManager::tryDirectConnectToScale(bool allowDirectConnect) {
    // Gated on the scale simulator, not the DE1 one (see connectToSavedScale).
    if (m_scaleSimulated) {
        scaleInfo("Auto-reconnect skipped — simulated scale is active");
        return;
    }

    if (m_savedScaleAddress.isEmpty() || m_savedScaleType.isEmpty()) {
        scaleDebug(QStringLiteral("tryDirectConnectToScale - no saved scale address/type"));
        return;
    }

    // Guarded at this single reconnect chokepoint: a "sim:" address would fall
    // into the BLE branch, arm the 20 s timer, and loop the "No Scale Found"
    // dialog and ladder forever.
    if (savedScaleIsSimulated()) {
        scaleInfo("Auto-reconnect skipped — saved scale is the simulator's "
                       "synthetic entry, nothing to dial");
        return;
    }

    // The Bluetooth-availability gate is below the WiFi and USB branches.
    if (m_scaleDevice && m_scaleDevice->isConnected()) {
        scaleDebug(QStringLiteral("tryDirectConnectToScale - scale already connected"));
        return;
    }

    // A saved-scale (re)connect, so a timeout takes the normal WiFi→BLE
    // fallback path.
    cancelManualWifiValidation();
    m_manualWifiConnect = false;
    m_manualBleConnect = false;

    QString deviceName = m_savedScaleName.isEmpty() ? m_savedScaleType : m_savedScaleName;

    if (m_savedScaleAddress.startsWith(QStringLiteral("wifi:"), Qt::CaseInsensitive)) {
        const QString hostname = m_savedScaleAddress.mid(QStringLiteral("wifi:").size());
        scaleRepeatFailure(QStringLiteral("Direct wake (WiFi): connecting to %1 "
                                          "(cached IP first, mDNS fallback)").arg(hostname),
                           RepeatTier::Info, QStringLiteral("BLEManager"));

        // DecentScaleWifi::connectToHost() tries the persisted peer IP first
        // (settings key scale/wifiIp/<hostname>) with no multicast, falling back
        // to an mDNS resolve only if it fails recognition — resilient to the
        // tablet's mDNS going deaf under BLE-coexistence load. The 20 s timer
        // arms the WiFi->BLE fallback.
        m_wifiFallbackToBleActive = false;
        startScaleConnectionTimer();
        // In parallel, once a direct attempt has failed: the driver's A-query
        // can return NOTHING for hours — 82 consecutive reconnects got ZERO mDNS
        // records over 7.5 h with the scale awake, while a browse resolved the
        // same host in 362 ms; raising the deadline (PR Kulitorum/Decenza#1737)
        // did not help. The state is host-side: after a reboot the same tablet
        // resolved it by A-query in 357 ms. Do not remove this because the
        // A-query works; the app cannot tell when it doesn't.
        startReconnectBrowseIfNeeded();
        setPendingWifiConnect(hostname);
        // connectToHost() reads the persisted cache itself.
        m_pendingWifiResolvedIp.clear();
        emit scaleDiscovered(QBluetoothDeviceInfo{}, ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi));
        return;
    }

    // USB reconnects via main.cpp's usbScaleAvailable handler.
    if (m_savedScaleAddress.startsWith(QStringLiteral("usb:"), Qt::CaseInsensitive)) {
        scaleDebug(QStringLiteral("Direct connect skipped — saved scale is USB; "
                                  "reconnect is handled by UsbScaleManager"));
        return;
    }

    if (m_firmwareUpdateActive) return;
    // --- BLE only past this point.
    if (!isBluetoothAvailable()) {
        scaleDebug(QStringLiteral("tryDirectConnectToScale - Bluetooth is powered off, skipping"));
        return;
    }

    // Background ladder: scan only (see the declaration, #1303). An off scale
    // can't be woken by a connect request anyway.
    if (!allowDirectConnect) {
        const QString text = QStringLiteral("Auto-reconnect: scanning for saved scale (no direct-connect)");
        if (m_scaleLadderScanLog.shouldLog(QStringLiteral("scan"), text,
                                           QDateTime::currentMSecsSinceEpoch(), nullptr))
            scaleInfo(text);
        startScaleConnectionTimer();
        m_scanningForScales = true;
        if (!m_scanning) {
            startScan();
        }
        return;
    }

    // Choose by what the SAVED IDENTIFIER is, not by platform: a direct GATT
    // connect needs a real MAC, and on CoreBluetooth backends (iOS and macOS)
    // it is a device UUID, so QBluetoothAddress(uuid) is null. Scan instead.
    if (QBluetoothAddress(m_savedScaleAddress.toUpper()).isNull()) {
        scaleInfo(QStringLiteral("Direct wake: scanning for %1, id %2 (identifier is not a MAC)")
                      .arg(deviceName, m_savedScaleAddress));

        m_directConnectInProgress = true;
        m_directConnectAddress = m_savedScaleAddress;  // UUID

        startScaleConnectionTimer();

        m_scanningForScales = true;
        if (!m_scanning) {
            startScan();
        }
        return;
    }

    // Backpressure gate (see m_scaleConnectDeferred): a BLE connect is not a
    // queued operation, so it competes with queued GATT traffic for the radio.
    if (auto& q = BleGattQueue::instance(); q.isBusy() || q.pendingCount() > 0) {
        if (!m_scaleConnectDeferred) {
            m_scaleConnectDeferred = true;
            m_scaleConnectDeferSince.start();
        }
        scaleInfo(QStringLiteral("Scale connect deferred: the BLE radio is busy — "
                                 "%1 GATT operation(s) queued, '%2' in flight%3")
                      .arg(q.pendingCount())
                      .arg(q.inFlightLabel().isEmpty() ? QStringLiteral("none")
                                                       : q.inFlightLabel(),
                           m_de1Connecting ? QStringLiteral(", DE1 connecting") : QString()));
        return;
    }

    QString upperAddress = m_savedScaleAddress.toUpper();
    QBluetoothAddress address(upperAddress);
    QBluetoothDeviceInfo deviceInfo(address, deviceName, QBluetoothDeviceInfo::LowEnergyCoreConfiguration);

    // The radio context at connect time, so a submitted log can test the
    // "concurrent connects collide" claim (see noteDe1Connecting()).
    scaleInfo(QString("Direct wake: connecting to %1 at %2 [radio: %3 queued, DE1 %4]")
                  .arg(deviceName, upperAddress)
                  .arg(BleGattQueue::instance().pendingCount())
                  .arg(m_de1Connecting ? QStringLiteral("connecting")
                                       : (m_de1Connected ? QStringLiteral("connected")
                                                         : QStringLiteral("down"))));

    // Keep discovery from starting a duplicate connection while this one is busy.
    m_directConnectInProgress = true;
    m_directConnectAddress = upperAddress;

    startScaleConnectionTimer();

    // May wake the scale.
    emit scaleDiscovered(deviceInfo, m_savedScaleType);

    // Scan alongside the direct attempt to list nearby devices.
    m_scanningForScales = true;
    if (!m_scanning) {
        startScan();
    }

    // Bound the direct attempt, as de1app does after ~4s (see
    // abortScaleDirectConnectIfPending).
    m_scaleDirectAbortTimer->start();
}

void BLEManager::noteDe1Connecting(bool connecting, bool connected) {
    if (m_de1Connecting == connecting) return;
    m_de1Connecting = connecting;
    // Scale connects are not gated on this — see the declaration.
    if (connecting) {
        de1Debug(QStringLiteral("DE1 connect attempt in progress"));
        return;
    }
    m_de1AdvertisedSinceLastAttempt = false;
    de1Debug(connected ? QStringLiteral("DE1 connect attempt over: connected")
                       : QStringLiteral("DE1 connect attempt over: failed"));
}

void BLEManager::onGattQueueDrained() {
    if (!m_scaleConnectDeferred) return;
    m_scaleConnectDeferred = false;
    const qint64 waitedMs = m_scaleConnectDeferSince.isValid()
                                ? m_scaleConnectDeferSince.elapsed() : -1;
    scaleInfo(QString("BLE radio clear after %1 ms — starting deferred scale connect")
                  .arg(waitedMs));
    tryDirectConnectToScale();
}

void BLEManager::openLocationSettings()
{
#ifdef Q_OS_ANDROID
    QJniObject action = QJniObject::fromString("android.settings.LOCATION_SOURCE_SETTINGS");
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;)V", action.object<jstring>());
    intent.callMethod<QJniObject>("addFlags", "(I)Landroid/content/Intent;", 0x10000000);  // FLAG_ACTIVITY_NEW_TASK

    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid() && intent.isValid()) {
        activity.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object());
    }
#else
    APP_LOG_STDERR("LocationSettings", QStringLiteral("Settings deep-link is only available on Android"));
#endif
}

void BLEManager::openBluetoothSettings()
{
#ifdef Q_OS_ANDROID
    QJniObject action = QJniObject::fromString("android.settings.BLUETOOTH_SETTINGS");
    QJniObject intent("android/content/Intent", "(Ljava/lang/String;)V", action.object<jstring>());
    intent.callMethod<QJniObject>("addFlags", "(I)Landroid/content/Intent;", 0x10000000);  // FLAG_ACTIVITY_NEW_TASK

    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid() && intent.isValid()) {
        activity.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object());
    }
#elif defined(Q_OS_IOS)
    // iOS allows no deep link to Bluetooth settings; this opens Settings > Decenza.
    NSURL* url = [NSURL URLWithString:UIApplicationOpenSettingsURLString];
    if (url && [[UIApplication sharedApplication] canOpenURL:url]) {
        [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
    }
#elif defined(Q_OS_MACOS)
    QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_Bluetooth"));
#else
    APP_LOG_STDERR("BluetoothSettings", QStringLiteral("Settings deep-link is not implemented for this platform"));
#endif
}

void BLEManager::scaleDebug(const QString& message, const QString& source) {
    SCALE_LOG_STDERR_DYN(source, message);
}

void BLEManager::scaleInfo(const QString& message, const QString& source) {
    SCALE_INFO_STDERR_DYN(source, message);
}

void BLEManager::scaleWarn(const QString& message, const QString& source) {
    SCALE_WARN_STDERR_DYN(source, message);
}

// This class's own convenience form. Private, so "BLEManager wrote it" is a
// fact here rather than a default that any caller could inherit by omission.
void BLEManager::scaleRepeatFailure(const QString& message) {
    scaleRepeatFailure(message, RepeatTier::Warn, QStringLiteral("BLEManager"));
}

void BLEManager::scaleRepeatFailure(const QString& message, RepeatTier tier,
                                    const QString& source) {
    if (!shouldReportRepeatFailure(QStringLiteral("Scale"), source, message))
        return;
    if (tier == RepeatTier::Warn)
        scaleWarn(message, source);
    else
        scaleInfo(message, source);
}

bool BLEManager::shouldReportRepeatFailure(const QString& owner, const QString& source,
                                          const QString& message) {
    LogCollapse& log = owner == QLatin1String("Scale") ? m_scaleRepeatFailureLog : m_de1RepeatFailureLog;
    const QString key = source + QLatin1Char('\n') + message;
    // Preserve novel failures even when the bounded episode cache is full.
    if (!log.hasKey(key) && log.keyCount() >= 64)
        return true;
    return log.shouldLog(key, message, QDateTime::currentMSecsSinceEpoch(), nullptr);
}

void BLEManager::de1RepeatFailure(const QString& message) {
    if (shouldReportRepeatFailure(QStringLiteral("DE1"), QStringLiteral("BLEManager"), message))
        de1Warn(message);
}

void BLEManager::resetRepeatFailureBudget() {
    // A successful connect or fresh user attempt ends the old retry episode.
    flushRepeatFailures(m_de1RepeatFailureLog, false);
    flushRepeatFailures(m_scaleRepeatFailureLog, true);
}

void BLEManager::resetDe1RepeatFailureBudget() {
    flushRepeatFailures(m_de1RepeatFailureLog, false);
}

// Retains an episode's repeat count once, rather than a DEBUG record on every retry.
void BLEManager::flushRepeatFailures(LogCollapse& log, bool scale) {
    for (const auto& [key, collapsed] : log.flushAll(QDateTime::currentMSecsSinceEpoch())) {
        const QString source = key.section(QLatin1Char('\n'), 0, 0);
        const QString message = QStringLiteral("Previous attempt: %1")
            .arg(key.section(QLatin1Char('\n'), 1)) + LogCollapse::suffix(collapsed);
        if (scale)
            scaleDebug(message, source);
        else
            de1Debug(message, source);
    }
}

void BLEManager::de1Debug(const QString& message, const QString& source) {
    DE1_LOG_STDERR_DYN(source, message);
}

void BLEManager::de1Info(const QString& message, const QString& source) {
    DE1_INFO_STDERR_DYN(source, message);
}

void BLEManager::de1Warn(const QString& message, const QString& source) {
    DE1_WARN_STDERR_DYN(source, message);
}

void BLEManager::refractometerDebug(const QString& message, const QString& source) {
    REFRACTOMETER_LOG_STDERR_DYN(source, message);
}

void BLEManager::refractometerInfo(const QString& message, const QString& source) {
    REFRACTOMETER_INFO_STDERR_DYN(source, message);
}

QString BLEManager::translateUiString(const QString& key, const QString& fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}
