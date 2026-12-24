#pragma once

#include <QObject>
#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothDeviceInfo>
#include <QBluetoothLocalDevice>
#include <QList>
#include <QVariant>
#include <QPermissions>
#include <QTimer>
#include <QStringList>
#include <QFile>
#include <QDateTime>
#include <QElapsedTimer>

#include <functional>
#include <QMutex>
#include <QPointer>
#include <atomic>

#include "blecapability.h"
#include "bledeviceid.h"
#include "core/logcollapse.h"
#include "network/wifiscaleresult.h"
#include "scales/scaleaddress.h"

class ScaleDevice;
class RefractometerDevice;
class SettingsHardware;
class WifiScaleDiscovery;
class TranslationManager;
class QWebSocket;
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
class AppleBtState;
#endif

// Canonical `name`/`address` let a row render without branching on transport.
struct ScaleEntry {
    QBluetoothDeviceInfo device;  // Valid for BLE; default-constructed for WiFi.
    QString type;                 // e.g. "decent", "acaia", "decent-wifi"
    QString transport;            // "ble", "wifi", "usb" or "machine"
    QString name;                 // Display name (carries " (WiFi)" suffix for WiFi entries)
    QString address;              // Routing handle: BLE MAC/UUID, or "wifi:<hostname>"
    // Defaults match the firmware's DNS-SD advertisement, so a scale found by
    // the A-record fallback (no TXT data) still connects.
    quint16 wsPort = 80;
    QString wsPath = QStringLiteral("/snapshot");
    QString resolvedIp;           // WiFi only: the IP mDNS resolved `address` to, so the
                                   // connect skips Qt's ".local" resolver (unreliable on
                                   // non-Android — see connectToScale()).
};

class BLEManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool scanning READ isScanning NOTIFY scanningChanged)
    Q_PROPERTY(bool bluetoothAvailable READ isBluetoothAvailable NOTIFY bluetoothAvailableChanged)
    Q_PROPERTY(QVariantList discoveredDevices READ discoveredDevices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList discoveredScales READ discoveredScales NOTIFY scalesChanged)
    Q_PROPERTY(bool scaleConnectionFailed READ scaleConnectionFailed NOTIFY scaleConnectionFailedChanged)
    Q_PROPERTY(bool scaleConnecting READ scaleConnecting NOTIFY scaleConnectingChanged)
    Q_PROPERTY(QVariantList discoveredRefractometers READ discoveredRefractometers NOTIFY refractometersChanged)
    Q_PROPERTY(bool refractometerConnected READ isRefractometerConnected NOTIFY refractometerConnectedChanged)
    Q_PROPERTY(bool hasSavedDE1 READ hasSavedDE1 CONSTANT)
    Q_PROPERTY(bool disabled READ isDisabled WRITE setDisabled NOTIFY disabledChanged)
    Q_PROPERTY(bool linuxBleCapabilityMissing READ linuxBleCapabilityMissing CONSTANT)
    Q_PROPERTY(QString linuxBleSetcapCommand READ linuxBleSetcapCommand CONSTANT)

public:
    explicit BLEManager(QObject* parent = nullptr);
    ~BLEManager();

    bool isScanning() const;
    bool isBluetoothAvailable() const;
    bool isScanningForScales() const { return m_scanningForScales; }
    bool isDisabled() const { return m_disabled; }
    // Saved peripheral selections survive; WiFi and USB scales remain usable.
    void setFirmwareUpdateActive(bool active);
    bool firmwareUpdateActive() const { return m_firmwareUpdateActive; }
    // DE1 simulator mode. Does NOT gate scale connectivity: the scale
    // simulator is a separate switch (see setScaleSimulated).
    void setDisabled(bool disabled);
    bool isScaleSimulated() const { return m_scaleSimulated; }
    // True when a simulated scale is driving the weight stream, so a real
    // connect would fight it. NOT simply the "Simulated Scale" setting: main.cpp
    // composes it from simulationMode() AND simulatedScaleEnabled(), because
    // the latter defaults to true even on builds with no simulated scale.
    // Callers must not re-derive it from settings.
    void setScaleSimulated(bool simulated);
    QVariantList discoveredDevices() const;
    QVariantList discoveredScales() const;
    bool scaleConnectionFailed() const { return m_scaleConnectionFailed; }
    bool scaleConnecting() const { return m_scaleConnectionTimer->isActive(); }
    bool hasSavedScale() const { return !m_savedScaleAddress.isEmpty(); }
    // True when the saved primary is the debug simulator's synthetic "sim:..."
    // entry. It is NOT a connectable address; callers acting on "a scale is
    // saved" must exclude it — hasSavedScale() alone is true for it.
    bool savedScaleIsSimulated() const {
        return ScaleAddress::kind(m_savedScaleAddress) == ScaleAddress::Kind::Simulated;
    }

    // Optional. Translates errorOccurred strings; log lines stay in English.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }
    // For WiFi scale selections: the hostname to dial. Set immediately before
    // emitting scaleDiscovered() with type=="decent-wifi"; main.cpp reads it
    // after the factory creates the DecentScaleWifi driver.
    QString pendingWifiHostname() const { return m_pendingWifiHostname; }
    // Empty unless mDNS resolved the hostname. main.cpp seeds DecentScaleWifi's
    // IP cache with it, skipping Qt's (mDNS-unreliable on non-Android) resolver.
    QString pendingWifiResolvedIp() const { return m_pendingWifiResolvedIp; }
    // e.g. "Half Decent Scale (hdstest) (WiFi)". Derived from the hostname, so
    // it exists on a saved-scale reconnect with no scan, and two WiFi scales
    // get distinct labels.
    QString pendingWifiDisplayName() const;

    // :80/snapshot when discovery had no TXT data.
    quint16 pendingWifiPort() const { return m_pendingWifiPort; }
    QString pendingWifiPath() const { return m_pendingWifiPath; }
    // True between beginWifiFallbackToBleScan and the next successful connect.
    // While set, a BLE connect is a temporary substitute and main.cpp keeps the
    // saved WiFi primary address.
    bool isWifiFallbackToBleActive() const { return m_wifiFallbackToBleActive; }
    // The addresses of the user's saved scales, which live in Settings (not held
    // here). The WiFi->BLE fallback only takes a scale on this list; unset, the
    // fallback never runs.
    void setSavedScaleAddresses(std::function<QStringList()> addresses)
    { m_savedScaleAddresses = std::move(addresses); }

    // Proactive WiFi-primary switch-back. Two drivers: main.cpp's idle poll
    // (calls probeWifiPrimaryReachable), and the reconnect browse, where
    // maybeAutoConnectBrowsedScale() emits wifiPrimaryReachable(true) directly
    // because the browse resolving the host IS the evidence.
    //  - probeWifiPrimaryReachable() opens ws://<ip>/snapshot and requires a
    //    valid HDS frame within ~3.5 s, never touching the live BLE link. Emits
    //    wifiPrimaryReachable() at most once per probe (a superseded probe emits
    //    nothing). A bare TCP-open on port 80 is NOT enough — any LAN device on
    //    80 would pass (#1281).
    //  - switchToWifiPrimary() drops the backup scale and connects the saved
    //    WiFi primary via the cached-IP fast path. Call only once the primary is
    //    known reachable and we are still idle on the backup. Clears
    //    m_wifiFallbackToBleActive and starts m_scaleConnectionTimer, so a
    //    failed reconnect routes back through the WiFi->BLE fallback.
    void probeWifiPrimaryReachable(const QString& ip);
    void switchToWifiPrimary();

    bool hasSavedDE1() const { return !m_savedDE1Address.isEmpty(); }

    // BLE-stack-wedge recovery (#1309). On some tablets (Teclast P80X) the
    // Android BLE stack wedges so every connect fails — DE1 and scale alike —
    // and survives even an app restart; only cycling the Bluetooth adapter
    // off/on clears it. main.cpp feeds the detector its two inputs:
    //  - noteDe1Connected(): the DE1 link's connected state (BLEManager doesn't
    //    own DE1Device, so it can't observe this directly).
    //  - onDe1LinkFault(): DE1 link faults re-emitted by DE1Device.
    // See onDe1LinkFault()/onScaleConnectionTimeout() for the discriminator and
    // maybeRecoverWedgedStack() for the Android-only adapter power-cycle.
    void noteDe1Connected(bool connected);
    // Android: DecenzaActivity caught a dead-binder exception on Qt's BLE
    // thread. Force-disconnects, then reconnects now or once Bluetooth is on.
    void onBleBinderDied();
    bool linuxBleCapabilityMissing() const { return BleCapability::linuxMissing(); }
    QString linuxBleSetcapCommand() const { return BleCapability::linuxSetcapCommand(); }

    // For the transport layer's BlueZ-cache hint. Only one BLEManager is ever
    // constructed (see main.cpp).
    static BLEManager* instance() { return s_instance; }

    // At most once per session. Called on UnknownRemoteDeviceError when caps
    // are effective (so the cause is almost certainly a stale BlueZ cache).
    void requestBluezCacheHint();

    // Dual-HIGH backoff latch (#1093/#1176). The contention is a property of
    // this device's BT radio + the DE1 link, not of any one scale — so once
    // detected, EVERY scale this run must skip CONNECTION_PRIORITY_HIGH. Lives
    // on the singleton so it outlives per-scale transports.
    //
    // In-memory only; setSettings() persists it to SettingsHardware and
    // rehydrates it before the first BLE connect, scoped by kBleDetectionEpoch
    // below. An MCP reset clears both.
    //
    // Invariant: "triggerKind non-empty AND setTime valid IFF latched", kept
    // by mutating only via set()/clear()/rehydrate() (D7). triggerKind is
    // "de1-fault-cluster" / "scale-feed-stall" for the MCP read (D3/D4).
    struct ScaleSkipHighLatch {
        bool      latched = false;
        QString   triggerKind;
        QDateTime setTime;
        void set(const QString& kind) {
            latched = true;
            triggerKind = kind;
            setTime = QDateTime::currentDateTime();
        }
        // UNLIKE set(), preserves the original set-time. Sanitises corrupt
        // persisted input so the invariant holds: an empty kind becomes
        // "unknown"; an invalid time falls back to now (do NOT discard a valid
        // latch over a bad diagnostic timestamp). Returns false iff the time
        // was substituted, so the caller can log it.
        bool rehydrate(const QString& kind, const QDateTime& time) {
            latched = true;
            triggerKind = kind.isEmpty() ? QStringLiteral("unknown") : kind;
            if (time.isValid()) { setTime = time; return true; }
            setTime = QDateTime::currentDateTime();
            return false;
        }
        void clear() { latched = false; triggerKind.clear(); setTime = QDateTime(); }
    };

    // --- BLE detection epoch (scale-priority-epoch-scope-and-stall-confirm) ---
    // The persisted dual-HIGH-incapable classification is scoped to THIS
    // constant, NOT to versionCode/build. decideBleEpochGate is a trichotomy:
    //   • stored epoch == kBleDetectionEpoch        → rehydrate
    //   • legacy record (no epoch key; cpEpoch -1)  → rehydrate + migrate fwd
    //   • a DIFFERENT non-negative epoch, or corrupt → discard + re-detect
    // CI / versioncode.txt MUST NOT touch this.
    //
    // BUMP THIS (by one) ONLY when a release intentionally changes BLE
    // connection behaviour (connection parameters / priority handling) OR
    // should make every device re-run detection once — e.g. a release that
    // fixes the dual-HIGH contention.
    //
    // A LATCH IS MEANT TO LAST FOREVER, and a bump is the ONLY thing that ends
    // one. The upside of HIGH is very small; re-testing re-inflicts the fault
    // (broken scale discovery, a ~70 s DE1 GATT collapse). Do not bump to
    // recheck a device, expire an old classification, or because the persisted
    // build code looks ancient — that is provenance, not staleness (see "Build
    // code does not gate" in openspec/specs/ble-connection-priority/spec.md).
    static constexpr int kBleDetectionEpoch = 1;

    bool scaleSkipHighPriority() const { return m_scaleSkipHigh.latched; }
    // Latch the skip-HIGH decision with a mandatory trigger kind (no default —
    // "latch without a reason" is a compile error, not a silent "unknown").
    void latchScaleSkipHighPriority(const QString& triggerKind);
    // Clear the in-memory latch AND the persisted record (the MCP reset; a
    // restart will NOT rehydrate it). Takes effect on the next scale
    // (re)connect — no forced teardown of a live connection.
    void clearScaleSkipHighPriority();
    QString scaleSkipHighTriggerKind() const { return m_scaleSkipHigh.triggerKind; }
    // Shared reason text for the DE1 and scale "skipping HIGH" lines
    // (bletransport.cpp, qtscalebletransport.cpp).
    QString scaleSkipHighReason() const {
        return QStringLiteral("dual-HIGH-incapable latch set, trigger=%1").arg(m_scaleSkipHigh.triggerKind);
    }
    QDateTime scaleSkipHighSetTime() const { return m_scaleSkipHigh.setTime; }
    // Diagnostic only (NOT a gate): the versionCode that last set/rehydrated
    // the current latch, 0 when not latched. Surfaced in the MCP read.
    int scaleSkipHighBuildCode() const { return m_scaleSkipHighBuildCode; }
    QDateTime appStartTime() const { return m_appStartTime; }

    // --- Backoff policy mode ---
    // Persistent, MCP-controlled. `Enforce` (default) acts on the latch.
    // `Observe` makes detection inert-but-observable: the transport forces
    // HIGH (overriding, not erasing, any persisted latch) and logs "would back
    // off" instead of acting. Survives restarts and upgrades until changed.
    enum class BackoffMode { Enforce, Observe };
    static BackoffMode backoffModeFromString(const QString& s) {
        return s == QLatin1String("observe") ? BackoffMode::Observe
                                             : BackoffMode::Enforce;
    }
    static QString backoffModeToString(BackoffMode m) {
        return m == BackoffMode::Observe ? QStringLiteral("observe")
                                         : QStringLiteral("enforce");
    }
    // Written on the BLEManager thread, read from the transport + MCP threads,
    // so it is std::atomic (lock-free, eventually consistent).
    BackoffMode backoffMode() const {
        return m_backoffMode.load(std::memory_order_relaxed);
    }
    bool observeMode() const { return backoffMode() == BackoffMode::Observe; }
    // Set + write through to the persisted store. Does NOT touch the latch, so
    // switching back to Enforce honours it.
    void setBackoffMode(BackoffMode mode);

    // One recent observe-mode event for the MCP read (the durable record is
    // the debug log). Construct ONLY via the two factories, which stamp the
    // time and clamp the duration, so kind and duration meaning cannot disagree.
    struct ObserveEvent {
        QDateTime time;
        QString triggerKind;    // "scale-feed-stall" | "de1-fault-cluster"
        QString kind;           // "wouldBackoff" | "recovered"
        double durationSec = 0; // stallSec (wouldBackoff) / gapSec (recovered)

        static ObserveEvent wouldBackoff(const QString& triggerKind,
                                         double stallSec) {
            return { QDateTime::currentDateTime(), triggerKind,
                     QStringLiteral("wouldBackoff"),
                     stallSec < 0 ? 0.0 : stallSec };
        }
        static ObserveEvent recovered(const QString& triggerKind,
                                      double gapSec) {
            return { QDateTime::currentDateTime(), triggerKind,
                     QStringLiteral("recovered"), gapSec < 0 ? 0.0 : gapSec };
        }
    };

    // Bounded, thread-safe ring. Header-inline so it is unit-testable without
    // linking blemanager.cpp. append() runs on the transport thread,
    // snapshotNewestFirst() on the MCP thread.
    class ObserveEventRing {
    public:
        static constexpr int kCapacity = 20;
        void append(const ObserveEvent& e) {
            QMutexLocker lock(&m_mutex);
            m_events.append(e);
            while (m_events.size() > kCapacity) m_events.removeFirst();
        }
        QList<ObserveEvent> snapshotNewestFirst() const {
            QMutexLocker lock(&m_mutex);
            QList<ObserveEvent> out;
            out.reserve(m_events.size());
            for (auto it = m_events.crbegin(); it != m_events.crend(); ++it)
                out.append(*it);
            return out;
        }
    private:
        QList<ObserveEvent> m_events;
        mutable QMutex m_mutex;
    };

    void recordObserveEvent(const ObserveEvent& e) {
        m_observeEvents.append(e);
    }
    QList<ObserveEvent> recentObserveEvents() const {
        return m_observeEvents.snapshotNewestFirst();
    }

    // D9. Called once at startup BEFORE any BLE connect. A prior classification
    // that passes the epoch gate (see kBleDetectionEpoch) seeds the latch, so the
    // first connect already skips HIGH on both links; one that fails is wiped.
    // latch/clear then write through to this store.
    void setSettings(SettingsHardware* settings);

    Q_INVOKABLE QString getScaleType(const QString& address) const;
    Q_INVOKABLE void connectToScale(const QString& address);  // Manual scale selection
    // Connect to a WiFi scale by a manually-entered IP or mDNS name (the "Add
    // WiFi Scale" dialog), without requiring it to be discovered. A bare name
    // with no dot gets ".local" appended. Arms the connection timer so a wrong
    // host surfaces as `manualWifiValidationFailed` — WiFi socket errors are
    // otherwise log-only (PR Kulitorum/Decenza#1253). Does NOT fall back to a
    // BLE scan on failure.
    //
    // Persistence is DEFERRED: main.cpp saves the address only after
    // `DecentScaleWifi::recognizedAsHds` fires, so a typo or wrong IP can't
    // poison the saved state (#1281).
    // `resolvedIp`: pass a fresh mDNS resolution if the caller has one (the
    // dialog's mDNS-suggested "Use" button); empty for a typed address.
    Q_INVOKABLE void connectToWifiScale(const QString& hostnameOrIp, const QString& resolvedIp = QString());
    // mDNS probe for the HDS alongside the "Add WiFi Scale" dialog, so the user
    // need not type its address. Emits manualWifiMdnsDiscovered on success and
    // always manualWifiMdnsProbeFinished. A new probe supersedes an in-flight one.
    Q_INVOKABLE void probeMdnsForManualEntry();
    // True while a manual "Add WiFi Scale" attempt is in flight; main.cpp
    // defers persisting the typed address until it is confirmed (#1281).
    bool isManualWifiConnect() const { return m_manualWifiConnect; }
    // Switch the LIVE connection to the saved primary scale (set via
    // setSavedScaleAddress just before calling), disconnecting any current one
    // first. Unlike connectToScale() the scale need not be discovered, so the
    // Known Devices picker can switch to one not being scanned. Requires saved
    // address AND type; if the switch can't proceed (Bluetooth off / simulator)
    // it no-ops and does NOT drop the connected scale.
    Q_INVOKABLE void connectToSavedScale();

    ScaleDevice* scaleDevice() const { return m_scaleDevice; }
    void setScaleDevice(ScaleDevice* scale);

    // Add or remove the row of a scale that comes with something already attached:
    // the USB scale, or the machine's own (ScaleType::Integrated). Selecting it
    // emits usbConnectRequested() or machineScaleSelected().
    void setAttachedScaleAvailable(ScaleType type, bool available);

    // A scan-initiated USB probe pass completed, so the composite `scanning`
    // property can drop its USB third. Safe when none is outstanding.
    void onUsbProbeFinished();

    // Set every field of the pending-WiFi-connect state together: they must
    // move as a unit, or a path dials the PREVIOUS connect's port and path.
    void setPendingWifiConnect(const QString& hostname,
                               const QString& resolvedIp = QString(),
                               quint16 port = 80,
                               const QString& path = QStringLiteral("/snapshot"));

    // WiFi-only discovery, without the BLE scan, for the MCP diagnostic tools:
    // lets the mjansson backend (Android, Windows/Linux) and Bonjour (Mac) be
    // compared on the same LAN without deploying to a tablet.
    Q_INVOKABLE void browseWifiScales(int timeoutMs);

    // Raw results of the most recent WiFi discovery, for the MCP diagnostic
    // tools, with the DNS-SD detail the discovered-scales list flattens away.
    QVariantList wifiScaleResults() const;

    // Whether the last browse / A-record probe actually ran, as opposed to
    // finding nothing — otherwise an empty list hides macOS silently denying
    // Local Network to the app.
    bool lastWifiBrowseRan() const { return m_lastWifiBrowseRan; }
    bool lastWifiProbeRan() const { return m_lastWifiProbeRan; }

    // Scale address management
    Q_INVOKABLE void setSavedScaleAddress(const QString& address, const QString& type, const QString& name);
    Q_INVOKABLE void clearSavedScale();

    // Refractometer support
    QVariantList discoveredRefractometers() const;
    bool isRefractometerConnected() const;
    QBluetoothDeviceInfo getRefractometerDeviceInfo(const QString& address) const;
    Q_INVOKABLE void connectToRefractometer(const QString& address);
    Q_INVOKABLE void setSavedRefractometerAddress(const QString& address, const QString& name);
    Q_INVOKABLE void clearSavedRefractometer();
    void setRefractometerDevice(RefractometerDevice* device);
    // A refractometer that answered wrongly at connect. Shown once per review session:
    // the hunt retries every scan, and the cause does not change between retries.
    void reportRefractometerConnectFailure(const QString& error);
    Q_INVOKABLE void tryDirectConnectToRefractometer();
    // Hunt mode: while active (post-shot review page open), scans restart
    // back-to-back until the saved refractometer connects. Activation kicks an
    // immediate scan when one is saved, not connected, and Bluetooth is up.
    Q_INVOKABLE void setRefractometerHunt(bool active, const QString& reason = QString());
    // The R2 is only used on the review page, so its auto-reconnect is scoped
    // to the hunt: tryDirectConnectToRefractometer() no-ops when this is false,
    // and the reconnect tick self-stops.
    bool isRefractometerHunt() const { return m_refractometerHunt; }

    // DE1 address management
    void setSavedDE1Address(const QString& address, const QString& name);

    Q_INVOKABLE void openLocationSettings();
    Q_INVOKABLE void openBluetoothSettings();

    void resetScaleConnectionState();
    // Abandon an in-flight scale attempt: a pending manual WiFi validation, its
    // 20 s timeout, a deferred connect, the WiFi->BLE fallback and the reconnect
    // browse — each can emit scaleDiscovered or leave a request open.
    void cancelScaleReconnectAttempt();

    // Public because main.cpp, which owns the Refractometer instance, narrates
    // the same subsystem and must log with the same marker.
    //
    // `source` is the bracketed source tag and MUST name who actually wrote
    // the line — it is defaulted only for this class's own calls.
    // No refractometerWarn: the failures all belong to the driver (R2_WARN).
    void refractometerDebug(const QString& message,
                            const QString& source = QStringLiteral("BLEManager"));
    void refractometerInfo(const QString& message,
                           const QString& source = QStringLiteral("BLEManager"));

    // How the scale subsystem's narrative is logged. Pick by AUDIENCE, per the
    // tier rules in core/logtags.h:
    //
    //   scaleDebug  developer detail — periodic probes, ignored transients,
    //               mechanism notes. Below what the connections view shows.
    //   scaleInfo   the narrative a user needs: scanning, found, connecting,
    //               connected, disconnected, transport fallback, reconnects.
    //   scaleWarn   problems: refusals, timeouts, unreachable, teardowns.
    //
    // Public for the same reason as the refractometer pair above: main.cpp
    // drives the scale reconnect ladder. `source` as above.
    void scaleDebug(const QString& message,
                    const QString& source = QStringLiteral("BLEManager"));
    void scaleInfo(const QString& message,
                   const QString& source = QStringLiteral("BLEManager"));
    void scaleWarn(const QString& message,
                   const QString& source = QStringLiteral("BLEManager"));

    // The same three tiers for the DE1 half, carrying [DE1] instead of [Scale].
    // Public and `source`-defaulted as above: main.cpp drives the DE1
    // reconnect ladder through these too.
    void de1Debug(const QString& message,
                  const QString& source = QStringLiteral("BLEManager"));
    void de1Info(const QString& message,
                 const QString& source = QStringLiteral("BLEManager"));
    void de1Warn(const QString& message,
                 const QString& source = QStringLiteral("BLEManager"));

private:
    // Repeated failures use the common suppression utility. A new failure is
    // immediate; recovery or a fresh user attempt flushes the previous episode.
private:
    void scaleRepeatFailure(const QString& message);

public:
    enum class RepeatTier { Info, Warn };
    void scaleRepeatFailure(const QString& message, RepeatTier tier, const QString& source);
private:
    void de1RepeatFailure(const QString& message);
    bool shouldReportRepeatFailure(const QString& owner, const QString& source, const QString& message);
    void resetRepeatFailureBudget();
    // DE1 only. A DE1 connect must not re-arm the scale's failure lines, or
    // a switched-off scale's failures repeat on every DE1 wake.
    void resetDe1RepeatFailureBudget();
    void flushRepeatFailures(LogCollapse& log, bool scale);
    LogCollapse m_de1RepeatFailureLog{LogCollapse::kChangesOnly};
    LogCollapse m_scaleRepeatFailureLog{LogCollapse::kChangesOnly};

public:

public slots:
    Q_INVOKABLE void tryDirectConnectToDE1();
    // allowDirectConnect=true (foreground triggers: picker switch, startup, DE1
    // wake) also issues a direct connectToDevice() to the saved address.
    // false (the background reconnect ladder) scans only: a direct connect to
    // an absent scale holds Android's BLE stack in Connecting for ~30s and
    // starves the DE1 link (#1303).
    Q_INVOKABLE void tryDirectConnectToScale(bool allowDirectConnect = true);

    // Ask main.cpp, which owns the reconnect ladder, to restart it from the top.
    // firstDelayMs < 0 means the ramp's own first step.
    void requestScaleReconnectRampRestart(const QString& reason, int firstDelayMs = -1);
    /**
     * OBSERVABILITY ONLY: every scale connect records what the DE1 link was
     * doing. Wired in main.cpp from DE1Device's connectingChanged/connectedChanged.
     *
     * Do not gate on it: that two concurrent GATT connects collide on Android
     * is NOT supported by any log. Across 29 user-submitted captures only one
     * has both DE1 controller states and scale connects, and there scale
     * connects fail 101 of 101 times with no DE1 up at all.
     *
     * An attempt ending also restarts the window de1AdvertisedSinceLastAttempt()
     * reports on. `connected` only names the outcome in the log line.
     */
    void noteDe1Connecting(bool connecting, bool connected);

    /**
     * A DE1 has been seen advertising since the previous connect attempt ended
     * — so an attempt that fails now failed against a machine that was there.
     * Any DE1, not only the saved one: saved identifiers differ in form across
     * platforms, and a second machine in range is rare enough not to matter.
     *
     * Read by the scale connection-priority detector when a "connect-failed"
     * fault arrives. DE1 transport emits that fault before it synthesizes the
     * disconnect that ends the attempt (BleTransport::onControllerError), so
     * the window still covers the attempt being judged.
     */
    bool de1AdvertisedSinceLastAttempt() const { return m_de1AdvertisedSinceLastAttempt; }

    /**
     * The shared GATT queue has gone quiet. Releases a deferred scale connect.
     *
     * The whole release mechanism: no interval, no threshold, no cap. If this
     * never arrives, neither does the scale connect — which is why the deferral
     * line names what is holding the radio, so a submitted log says who.
     */
    void onGattQueueDrained();
    // DE1 link fault, re-emitted from DE1Device::de1LinkFault. Feeds the
    // BLE-stack-wedge detector (#1309). Not proof alone: a switched-off DE1
    // produces "connect-failed" faults too (Android reports ConnectionError
    // ~10 s into each attempt), so the wedge also requires the scale to be
    // unreachable.
    void onDe1LinkFault(const QString& kind);
    // Surface a DE1 BLE error in the QML error dialog, debounced to once per
    // distinct message until the DE1 next connects (a failing ladder would
    // re-pop it every attempt). Controller errors never get this far — the
    // transport keeps them log-only because the ladder recovers them (#1658).
    void onDe1Error(const QString& error);
    Q_INVOKABLE void scanForDevices();  // User-initiated scan for DE1, scales, and refractometers
    Q_INVOKABLE void startScan();  // Start scanning for DE1 and scales
    void stopScan();
    void clearDevices();

signals:
    void scanningChanged();
    void bluetoothAvailableChanged();
    void devicesChanged();
    void scalesChanged();
    void scaleConnectionFailedChanged();
    void scaleConnectingChanged();
    void de1Discovered(const QBluetoothDeviceInfo& device);
    // For WiFi entries (type == "decent-wifi") `device` is default-constructed
    // and the routing hostname lives in pendingWifiHostname().
    void scaleDiscovered(const QBluetoothDeviceInfo& device, const QString& type);
    // The user selected the synthetic USB scale entry. UsbScaleManager does
    // the connect and emits its own scaleDiscovered.
    void usbConnectRequested();
    // The user selected the machine's own scale. Any other has been let go.
    void machineScaleSelected();

    // Emitted when a scan wants USB probed alongside BLE and WiFi. main.cpp
    // owns UsbScaleManager, so BLEManager asks rather than calling directly.
    void usbProbeRequested();
    void errorOccurred(const QString& error);
    // A refractometer failure ("No liquid detected", an RS that failed its identity
    // check), titled apart from connection errors.
    void refractometerErrorOccurred(const QString& error);
    // A Location or Bluetooth permission the scan needs is missing. Separate from
    // errorOccurred so QML can pick the dialog's "open settings" buttons without
    // reading the (translated) message.
    void permissionDenied(bool location, const QString& message);
    void flowScaleFallback();  // Emitted when no physical scale found, using FlowScale (gated to fire once per saved-scale cycle so the "No Scale Found" dialog doesn't re-show on every retry)
    void scaleRetryNeeded();   // Emitted on EVERY connection-failure path (including the post-WiFi→BLE-fallback give-up), regardless of the flowScaleFallback gate, so the persistent reconnect ladder in main.cpp survives the scale-type-change timer stop. Don't bind UI to this — it's for re-arming the retry timer only.
    void scaleDisconnected();
    void scaleConnected();     // Emitted when a physical scale (re)connects — lets the UI dismiss the scale-disconnect / no-scale notice
    void scaleReconnectRampRestartRequested(const QString& reason, int firstDelayMs);
    void scanStarted();  // Emitted when BLE scan actually begins
    // A manual "Add WiFi Scale" connect failed to verify (timeout without HDS
    // recognition, or socket error before any frame). QML shows a dialog; the
    // address is NOT persisted.
    void manualWifiValidationFailed(const QString& hostnameOrIp);
    // Emitted when a manual WiFi add is superseded or explicitly cancelled
    // before HDS validation reaches a success/failure result.
    void manualWifiValidationCancelled(const QString& hostnameOrIp);
    // The manual entry validated as HDS; main.cpp commits the deferred
    // persistence.
    void manualWifiValidationSucceeded(const QString& hostnameOrIp);
    // At most once per probeMdnsForManualEntry, if an HDS replied.
    void manualWifiMdnsDiscovered(const QString& hostname, const QString& ip);
    // Always fired when probeMdnsForManualEntry finishes.
    void manualWifiMdnsProbeFinished();
    // Result of probeWifiPrimaryReachable() — at most once per probe, zero
    // times if superseded.
    void wifiPrimaryReachable(bool reachable);
    void disabledChanged();
    // Fired after firmware suspension/resumption, including peripheral teardown.
    // Lets the app restore retry timers that disconnect requests stopped.
    void firmwareUpdateActiveChanged();
    // Emitted on BOTH edges of setScaleSimulated — see its implementation for
    // why the falling edge matters (nothing else re-arms the scale reconnect).
    void scaleSimulatedChanged();
    void disconnectScaleRequested();  // Emitted when switching to a different scale, BLE is disabled, or saved scale is cleared
    void refractometersChanged();
    void refractometerConnectedChanged();
    void refractometerDiscovered(const QBluetoothDeviceInfo& device);
    void portalDiscovered(const QBluetoothDeviceInfo& device);
    void disconnectRefractometerRequested();
    // main.cpp arms the refractometer reconnect tick on activation (a
    // backoff-paced recovery if the scan chain dies, e.g. via onScanError) and
    // stops it on deactivation.
    void refractometerHuntChanged(bool active);
    void linuxBlueZCacheHintNeeded();  // Request the BlueZ-cache recovery dialog (Linux, caps OK).
    // An automatic adapter power-cycle begins / completes (#1309); recovered is
    // also emitted after a binder death. main.cpp resets the DE1 reconnect
    // budget and reconnects on bleStackRecovered().
    void bleStackRecoveryStarted();
    void bleStackRecovered();
    // Qt's BLE handler thread died with the Bluetooth binder (Android). Its
    // controllers never report the loss, so main.cpp force-disconnects the DE1.
    void bleBinderDied();


private slots:
    void onDeviceDiscovered(const QBluetoothDeviceInfo& device);
    void onScanFinished();
    void onScanError(QBluetoothDeviceDiscoveryAgent::Error error);
    void onScaleConnectedChanged();
    void onScaleConnectionTimeout();
    void onHostModeStateChanged(QBluetoothLocalDevice::HostMode mode);

private:
    bool isDE1Device(const QBluetoothDeviceInfo& device) const;
    void connectAttachedScale(const QString& address);
    void startScaleConnectionTimer();
    void stopScaleConnectionTimer();
    QString getScaleType(const QBluetoothDeviceInfo& device) const;
    void requestBluetoothPermission();
    void doStartScan();
    // Reset the caller-set scan-request flags when a requested scan will not
    // start (Bluetooth off, permission denied). Only finished/error/stop clear
    // them otherwise, and none of those fire for a scan that never began.
    void clearScanRequestFlags();
    void ensureDiscoveryAgent();
    // The scan and direct-connect paths share its one resultFound handler.
    void ensureWifiDiscovery();
    // Lazy-create m_reconnectDiscovery — the RECONNECT ladder's browse,
    // deliberately separate from m_wifiDiscovery:
    //  - browse() calls stopBrowse() first, so sharing would let a reconnect
    //    tick cancel a scan the user just started.
    //  - isScanning() folds m_wifiDiscovery->isBrowsing() into the Scan
    //    button's property, which would read "Scanning..." on every tick.
    void ensureReconnectDiscovery();

public:
    // The invariants of the reconnect browse, as pure predicates. Static and
    // header-inline ON PURPOSE: BLEManager cannot be constructed in the test
    // suite (it owns the BLE stack), so this is the only way they become
    // assertable.

    /// Whether a reconnect tick should open a browse: a saved WiFi primary must
    /// exist (no background discovery otherwise), a direct attempt must already
    /// have failed (the healthy cached-IP path stays silent), and no browse may
    /// be running (re-browsing restarts the window a reply needs).
    static bool shouldBrowseOnReconnect(const QString& savedScaleAddress,
                                        bool directAttemptFailed,
                                        bool browseAlreadyRunning) {
        if (!ScaleAddress::isWifi(savedScaleAddress))
            return false;
        if (!directAttemptFailed) return false;
        if (browseAlreadyRunning) return false;
        return true;
    }

    /// The type to treat an advertisement as. The saved scale is recognised by its
    /// identifier when the name rules miss it: a Timemore Dot is told from any
    /// other FFF0 device only by its name, and may advertise without one.
    static QString scaleTypeForAdvertisement(const QString& detectedType,
                                             const QBluetoothDeviceInfo& device,
                                             const QString& savedScaleAddress,
                                             const QString& savedScaleType) {
        if (!detectedType.isEmpty() || savedScaleAddress.isEmpty()) return detectedType;
        return deviceIdentifiersMatch(device, savedScaleAddress) ? savedScaleType : QString();
    }

    /// Whether a browsed instance IS the saved primary. This is the
    /// anti-substitution rule: a browse finds every scale on the LAN, and only
    /// an exact match on the saved address may be auto-connected. Never relax
    /// this to a "looks like a Decent scale" test.
    static bool browsedScaleIsSavedPrimary(const QString& hostname,
                                           const QString& savedScaleAddress) {
        if (savedScaleAddress.isEmpty() || hostname.isEmpty()) return false;
        return ScaleAddress::forWifiHost(hostname).compare(savedScaleAddress, Qt::CaseInsensitive) == 0;
    }

    /// Whether a connect should clear m_wifiDirectAttemptFailed, which gates
    /// both the reconnect browse and the switch-back.
    ///
    /// A WiFi->BLE fallback connect must NOT clear it — the primary is still
    /// gone. UNLESS the scale that connected is the primary itself: the
    /// browse's success path dials the primary while the fallback scan is still
    /// running, so a recovery arrives looking exactly like a fallback.
    static bool connectClearsDirectAttemptFailed(bool wasWifiFallbackConnect,
                                                 bool connectedScaleIsWifiPrimary) {
        if (connectedScaleIsWifiPrimary) return true;
        return !wasWifiFallbackConnect;
    }

    /// Whether the scale connected RIGHT NOW is the saved WiFi primary. A
    /// member, not a pure predicate: the answer is a fact about live objects.
    /// "A scale is connected" and "the fallback was not active" are both
    /// weaker proxies for it.
    ///
    /// The type half is the same ScaleTypeIds test main.cpp's
    /// onWifiBackupAndIdle() applies (inverted, alongside the machine phase).
    ///
    /// LIMIT, and reachable: with a wifi: primary saved, ANY connected WiFi
    /// scale answers true — it compares the type, not the host. Two routes,
    /// both because the saved address is written LATER than the connection is
    /// reported: a manual "Add WiFi Scale" defers setSavedScaleAddress() to
    /// recognizedAsHds while connected is signalled at WebSocket open
    /// (main.cpp:2837); and tapping a discovered WiFi scale while a dead
    /// DecentScaleWifi is current takes main.cpp's type-unchanged re-wire
    /// branch, which does not persist.
    ///
    /// Both are inert at both call sites: a wrong clear of
    /// m_wifiDirectAttemptFailed costs at most one ladder cycle, since
    /// onScaleConnectionTimeout() re-arms it and is the only place a browse
    /// starts; and an early return from maybeAutoConnectBrowsedScale() matches
    /// main.cpp's own decline. Do NOT read this as "cannot happen".
    bool connectedScaleIsWifiPrimary() const;

private:
    // Shared by the scan's and the reconnect's discovery handlers.
    void maybeAutoConnectBrowsedScale(const WifiScaleResult& result);
    // No-op unless m_wifiDirectAttemptFailed.
    void startReconnectBrowseIfNeeded();
    // WiFi-saved-scale fallback: when the WiFi connection timer fires without
    // a successful connect, kick off a BLE scan that auto-connects to a saved
    // Decent-family scale. Cleared on the next successful scale connect.
    void beginWifiFallbackToBleScan();
    // Abort a foreground scale direct-connect that hasn't completed, so the
    // parked QLowEnergyController can't hold the Android BLE stack in
    // Connecting for the ~30s supervision timeout (#1303). The parallel scan
    // keeps running, so a present scale still auto-connects.
    void abortScaleDirectConnectIfPending(const QString& reason);
    // How long a foreground direct-connect may sit in Connecting before we abort
    // it and fall back to the scan (mirrors de1app's ~4s ble-close-then-scan).
    static constexpr int kScaleDirectConnectAbortMs = 4000;
    // Emits no result. Safe to call when no probe is active.
    void cancelWifiProbe();
    void cancelManualWifiValidation();

    // --- BLE-stack-wedge auto-recovery (#1309) ---------------------------------
    // Called from the two failure heartbeats (de1LinkFault and the scale
    // connection timeout). `reason` is for the debug log only.
    void evaluateBleWedge(const QString& reason);
    // Power-cycle the Bluetooth adapter to clear a wedged stack. Android-only
    // (the only platform with the wedge, and where an app can toggle the
    // adapter — silently on API ≤ 32, via a consent dialog on 33+). Respects a
    // user-disabled adapter and a per-cycle backoff.
    void maybeRecoverWedgedStack(const QString& reason);
    // End an in-flight power-cycle. adapterOn: clear state, re-arm DE1 + scale
    // reconnect, emit bleStackRecovered(). !adapterOn: surface an actionable
    // error (never leave BT off silently), flag it so the next attempt powers
    // it on rather than treating it as user-disabled, and do NOT claim recovery.
    void finishAdapterRecovery(bool adapterOn);
    void rearmAfterBinderDeath();
    // Android-only, via JNI BluetoothAdapter.disable()/enable() (silent on
    // API ≤ 32): QBluetoothLocalDevice has NO powerOff() in this Qt build, and
    // its powerOn() routes through a consent dialog.
    void setAdapterPower(bool on);
    // -1 where unreadable or not Android.
    static int androidSdkInt();
    // Both links down this long, with a recent DE1 controller fault, before it
    // counts as a wedge rather than a one-off blip.
    static constexpr int kWedgeConfirmMs = 45 * 1000;
    // A DE1 controller fault older than this no longer counts as "the stack is
    // in trouble". Sized above the slow DE1 reconnect cadence (main.cpp) so a
    // persistently-wedged stack stays flagged between slow retries.
    static constexpr int kWedgeFaultFreshnessMs = 7 * 60 * 1000;
    static constexpr int kAdapterRecoveryBackoffMs = 5 * 60 * 1000;
    // Fail-safe: if the power-off never reports HostPoweredOff, force powerOn()
    // after this so a wedged adapter is never left switched off.
    static constexpr int kAdapterRecoverySafetyMs = 10 * 1000;

#ifndef Q_OS_IOS
    QBluetoothLocalDevice* m_localDevice = nullptr;
#endif
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    // Lazy — created on the first non-simulator isBluetoothAvailable()
    // query so CoreBluetooth initialisation (and its permission prompt)
    // doesn't fire at app launch when the user has simulator mode on.
    mutable AppleBtState* m_appleBtState = nullptr;
#endif
    QBluetoothDeviceDiscoveryAgent* m_discoveryAgent = nullptr;
    QList<QBluetoothDeviceInfo> m_de1Devices;
    QList<ScaleEntry> m_scales;
    WifiScaleDiscovery* m_wifiDiscovery = nullptr;  // Lazy-created on first scanForDevices
    // Dedicated probe instance for the manual "Add WiFi Scale" flow, kept apart
    // from m_wifiDiscovery's auto-connect-to-saved-primary handler.
    WifiScaleDiscovery* m_manualEntryDiscovery = nullptr;
    // See ensureReconnectDiscovery(). Deliberately absent from isScanning().
    WifiScaleDiscovery* m_reconnectDiscovery = nullptr;
    // Set when the connection timer gives up on a wifi: primary. Gates the
    // reconnect browse so the healthy cached-IP path never puts multicast on
    // the network. Clearing follows connectClearsDirectAttemptFailed();
    // setSavedScaleAddress() also clears it, as the failure belonged to the
    // previously saved scale.
    bool m_wifiDirectAttemptFailed = false;
    // Address the reconnect browse resolved for the saved primary, handed
    // across the wifiPrimaryReachable round-trip into switchToWifiPrimary()
    // (the persisted cache is stale in this case).
    //
    // NOT guaranteed consumed — main.cpp may decline (mid-shot) — so it is
    // cleared in switchToWifiPrimary() and at the start of every probe, so a
    // survivor never outranks an address a probe just verified.
    QString m_browsedPrimaryIp;
    // Set when the current manual-entry probe fires resultFound, so
    // probeFinished knows whether to log "no responder".
    bool m_manualEntryFoundThisProbe = false;
    // Per-probe WebSocket + timeout timer, recreated each probe and torn down
    // on the first of valid-frame / error / timeout so exactly one
    // wifiPrimaryReachable() is emitted.
    QWebSocket* m_wifiProbeWebSocket = nullptr;
    QTimer* m_wifiProbeTimer = nullptr;
    TranslationManager* m_translationManager = nullptr;
    // ONLY for user-visible strings. Returns `fallback` with no TranslationManager.
    QString translateUiString(const QString& key, const QString& fallback) const;
    // Set when the WiFi connection timer fires and a BLE fallback scan starts,
    // so onDeviceDiscovered auto-connects a Decent BLE scale despite the saved
    // WiFi address. Cleared once a scale connects.
    bool m_wifiFallbackToBleActive = false;
    // A manual "Add WiFi Scale" attempt is pending: onScaleConnectionTimeout
    // reports "Not found" instead of falling back to BLE. Cleared on connect,
    // on timeout, when a non-manual reconnect begins, and in clearSavedScale.
    bool m_manualWifiConnect = false;
    // A manually-tapped BLE row is pending: a timeout is not the saved WiFi
    // primary's reconnect failing, so no WiFi→BLE fallback. Cleared on the same
    // four occasions as m_manualWifiConnect.
    bool m_manualBleConnect = false;
    // Pops a given scan-error string at most once between successful connects;
    // reconnect ticks and retries would otherwise re-fire it indefinitely.
    QString m_lastScanErrorShown;
    // Same debounce for onDe1Error(), cleared in noteDe1Connected(). Separate
    // so a DE1 fault and a scan error don't suppress each other.
    QString m_lastDe1ErrorShown;
    // True once ANY BLE device has been seen this session. Then a
    // MissingPermissionsError is a transient (macOS Tahoe + Qt 6.11 after
    // app-resume, while CoreBluetooth re-establishes the grant) and is only
    // logged; before that it may be a real denial and pops the dialog.
    bool m_anyBleSuccessThisSession = false;
    bool m_scanning = false;
    bool m_permissionRequested = false;
    bool m_scanningForScales = false;  // True when scanning for scales (user or auto-reconnect)
    bool m_userInitiatedScaleScan = false;  // True only for user-initiated scan (show all scales)
    bool m_refractometerHunt = false;  // Review page open: keep scans back-to-back until R2 connects
    QElapsedTimer m_refractometerHuntTimer;
    bool m_refractometerConnectFailureReported = false;  // cleared on hunt ON and on connect
    qsizetype m_refractometerHuntScanRequests = 0;
    bool m_scaleConnectionFailed = false;

    // Which subsystem a collapsed scan-lifecycle line belongs to. One BLE scan serves
    // the DE1, the scales and the refractometer, so its start/stop lines belong to the
    // radio ([Bluetooth]); only the refractometer hunt's chaining is the hunt's own.
    enum class ScanLogSink { Bluetooth, Refractometer };
    void scanCycleDebug(ScanLogSink sink, const QString& message);
    void btDebug(const QString& message);

    // Emit `text` unless it repeats the line this key last emitted, in which
    // case count it.
    void logScanCycle(LogCollapse& collapse, const QString& key,
                      const QString& text, ScanLogSink sink);
    // End a run: emit what the collapsed line stood in for, if anything.
    // `text` is the SAME text the run emitted, so the closing line reads as the
    // opening line plus its count.
    void flushScanCycle(LogCollapse& collapse, const QString& key,
                        const QString& text, ScanLogSink sink);

    // The scan lifecycle is BURSTY. A cycle is ~7.5 s of byte-identical text,
    // so a missing device emits ~8 lines/min: one submitted log had 1,791
    // scan-cycle lines, 99% in bursts of 20+, the largest 230 identical lines
    // over 29 minutes. kChangesOnly emits the first and counts the rest.
    //
    // EPISODIC, so both MUST be flushed (see logcollapse.h). Flushed in
    // stopScan(), where a burst ends. A chain that ends without stopScan()
    // holds its tally until the next burst — accepted, since the ladder's
    // pauses are the SAME burst to a reader.
    LogCollapse m_scanCycleLog{LogCollapse::kChangesOnly};
    // Separate instance because its run ends in setRefractometerHunt(), which
    // flushes on BOTH edges; sharing would let stopScan()'s flush split an
    // ongoing hunt's tally in two.
    LogCollapse m_huntChainLog{LogCollapse::kChangesOnly};
    // The background scale ladder's scan announcement. It is the same line every
    // cycle, forever while the scale is off (4,074 of them in one #1976 log), so
    // only the first of a run prints; the scale connecting reports the count, and
    // a change of saved scale starts a new run.
    LogCollapse m_scaleLadderScanLog{LogCollapse::kChangesOnly};
    ScaleDevice* m_scaleDevice = nullptr;
    QTimer* m_scaleConnectionTimer = nullptr;
    // Bounds a foreground direct-connect (see kScaleDirectConnectAbortMs). A
    // member, not a singleShot, so a new or successful connect can stop it.
    QTimer* m_scaleDirectAbortTimer = nullptr;

    // --- BLE-stack-wedge auto-recovery state (#1309) ---------------------------
    bool m_de1Connected = false;            // Fed by noteDe1Connected() from main.cpp
    QDateTime m_lastDe1FaultTime;           // Last DE1 controller fault (onDe1LinkFault)
    QDateTime m_wedgeSince;                 // When the wedge condition first held (invalid = not currently wedged)
    bool m_adapterRecoveryInFlight = false; // A powerOff→powerOn cycle is underway
    bool m_rearmWhenBluetoothOn = false;    // A binder death happened with Bluetooth off
    bool m_recoveryLeftAdapterOff = false;  // A cycle ended with the adapter still off (our doing, not the user's)
    QDateTime m_lastAdapterRecovery;        // For the inter-cycle backoff
    int m_adapterRecoveryCount = 0;         // Diagnostic: cycles this session
    QTimer* m_adapterRecoverySafetyTimer = nullptr;  // Fail-safe watchdog for each power-cycle leg

    // Saved scale for direct wake connection
    QString m_savedScaleAddress;
    QString m_savedScaleType;
    QString m_savedScaleName;

    // See the pendingWifi*() accessors.
    QString m_pendingWifiHostname;
    QString m_pendingWifiResolvedIp;
    quint16 m_pendingWifiPort = 80;
    QString m_pendingWifiPath = QStringLiteral("/snapshot");

    // A scan-initiated USB probe pass is outstanding; feeds the composite
    // `scanning` property.
    bool m_usbProbeInFlight = false;

    // Every WiFi result seen in the current scan, keyed by normalized hostname
    // (the address is DHCP-mutable and NOT the identity). Kept because a row's
    // label depends on the OTHER rows: DNS-SD suffixes colliding instance names
    // ("Half Decent Scale-2"), so those rows show their address too. Cleared
    // at the start of each scan.
    QVector<WifiScaleResult> m_wifiResults;

    // See lastWifiBrowseRan(). Start true so a diagnostic run before any scan
    // does not report a failure that never happened.
    bool m_lastWifiBrowseRan = true;
    bool m_lastWifiProbeRan = true;

    // Rebuild the WiFi rows of m_scales from m_wifiResults. The rows are a
    // projection of that set, not a second collection kept in step with it.
    void rebuildWifiScaleRows();
    // Remove all WiFi rows. Called only at the start of a user-initiated scan —
    // see the note in the implementation about the refractometer tick.
    void clearWifiScaleRows();

    // Saved DE1 for direct wake connection
    QString m_savedDE1Address;
    QString m_savedDE1Name;

    // Shows "No Scale Found" once until a connect, a saved-scale change or a user scan.
    bool m_flowScaleFallbackEmitted = false;

    ScaleSkipHighLatch m_scaleSkipHigh;
    // See scaleSkipHighBuildCode(). Not part of the invariant-bearing struct.
    int m_scaleSkipHighBuildCode = 0;
    QDateTime m_appStartTime;
    // Loaded in setSettings(); Enforce until then.
    std::atomic<BackoffMode> m_backoffMode { BackoffMode::Enforce };
    ObserveEventRing m_observeEvents;
    // D9: persisted classification store. Non-owning; outlives BLEManager.
    // Null until setSettings() (and in tests that don't wire it — then the
    // classification is in-memory only).
    SettingsHardware* m_settings = nullptr;
    std::function<QStringList()> m_savedScaleAddresses;
    bool isSavedScale(const QString& deviceId) const;
    bool hasSavedBleScale() const;

    bool m_disabled = false;
    bool m_firmwareUpdateActive = false;
    // Set from the "Simulated Scale" switch, NOT from DE1 simulation mode.
    // Gates connectToSavedScale and tryDirectConnectToScale.
    bool m_scaleSimulated = false;

    // Direct connect state - prevents duplicate connections from scan
    bool m_directConnectInProgress = false;
    QString m_directConnectAddress;

    // Recorded, not enforced — see noteDe1Connecting().
    bool m_de1Connecting = false;
    bool m_de1AdvertisedSinceLastAttempt = false;

    // A scale direct-connect is waiting for the radio to go quiet. Released by
    // BleGattQueue::drained(), never by an elapsed time.
    //
    // de1app's rule: ble_connect_to_scale defers while the shared command stack
    // is backed up (bluetooth.tcl:2276), not while any particular device is
    // busy. With no DE1 present the queue is empty and the scale connects
    // immediately. de1app polls with `after 1000`; we have the exact event.
    bool m_scaleConnectDeferred = false;
    // How long that wait has lasted, for the release line only.
    QElapsedTimer m_scaleConnectDeferSince;

    // Refractometer
    QList<QBluetoothDeviceInfo> m_refractometerDevices;
    QString m_savedRefractometerAddress;
    QString m_savedRefractometerName;
    // QPointer, not a raw pointer: we do not own this device and cannot see it
    // die (same as MachineState::m_scale and ShotTimingController::m_scale).
    // It covers the runtime recreate path, and any destruction while bindings
    // reading `BLEManager.refractometerConnected` are live: through a raw
    // pointer, the binding re-evaluation triggered by destroyed() is a
    // pure-virtual dispatch on a vptr already rewound to QObject's — on
    // macOS/arm64 a SIGBUS with the PC in QtCore's __DATA; other platforms may
    // not trap at all.
    //
    // ~QObject stores 0 into sharedRefcount->strongref before
    // `emit destroyed(this)` (qtbase qobject.cpp, verified against Qt 6.11.1),
    // so the getter reads null and reports "not connected".
    //
    // Bound: this only covers ~QObject onward. A signal emitted from a
    // driver's OWN destructor body would find a non-null QPointer. Neither
    // transport does that today.
    QPointer<RefractometerDevice> m_refractometerDevice;

    // Handles for the two connections setRefractometerDevice() installs, so it
    // can sever exactly those. NOT a blanket disconnect(device, nullptr, this,
    // nullptr): main.cpp also connects the device's errorOccurred to ours, and
    // that must survive until the device is destroyed — main.cpp nulls the
    // holder BEFORE disconnecting the device, so a blanket disconnect would
    // swallow every log line the disconnect itself produces.
    QMetaObject::Connection m_refractometerConnectedConn;
    QMetaObject::Connection m_refractometerDestroyedConn;

    // Last observe/enforce value announced, so the mode is logged on
    // transition, not on every settings load (11 identical WARNs in a 48 h
    // capture).
    bool m_loggedObserveMode = false;

    static BLEManager* s_instance;
};
