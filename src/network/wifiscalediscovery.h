#pragma once

#include <QObject>

#include <atomic>
#include <memory>
#include <QMap>
#include <QStringList>
#include <QString>

#include "wifiscaleresult.h"
#include "core/logcollapse.h"

class QTimer;

/**
 * On-demand discovery of WiFi scales on the LAN. Two mechanisms, run together
 * by a user-initiated scan:
 *
 *  - browse(): DNS-SD service browse for `_decentscale._tcp`. Finds every
 *    advertising scale regardless of its mDNS name, which is the only way to
 *    see a scale the user has renamed. Needs openscale >= v3.0.9.
 *  - probe(): direct A-record lookup of specific hostnames. Covers older
 *    firmware, which advertises no service at all.
 *
 * Nothing runs until a caller asks: a user-initiated scan, or BLEManager's
 * separate instance for the reconnect ladder, which browses when a saved WiFi
 * scale's direct connect has failed. That browse has its own shorter deadline
 * and is invisible to the Scan button, since isScanning() references only the
 * scan's instance. See BLEManager::ensureReconnectDiscovery().
 *
 * A browse stops when its deadline elapses, when a new browse on the SAME
 * instance supersedes it, or at teardown. Instances do not cancel each other,
 * which is why the reconnect path has its own.
 *
 * By default the A-record path uses QHostInfo (the OS resolver speaks mDNS);
 * on Android it uses MdnsResolver on a worker thread, since Android's
 * getaddrinfo does not resolve ".local". MdnsResolver::setHostnameResolver() can
 * put a desktop build on Android's path, to attribute a failing lookup to the
 * backend or to the device without deploying to one.
 *
 * The browse always goes through MdnsResolver::browseService(), which picks the
 * backend (system Bonjour or mjansson raw sockets). QHostInfo cannot browse on
 * any platform. See mdnsresolver.h.
 *
 * On Android a second browse runs beside it through NsdManager, feeding the same
 * resultFound stream. See startNsdBrowse() and WifiScaleNsdHelper.java.
 */
class WifiScaleDiscovery : public QObject {
    Q_OBJECT

public:
    explicit WifiScaleDiscovery(QObject* parent = nullptr);
    ~WifiScaleDiscovery() override;

    static constexpr int kDefaultTimeoutMs = 2000;

    // How long to wait for an HDS A-record answer, for every path that asks:
    // this class's probe() and DecentScaleWifi's Android reconnect resolve. It is
    // a property of the responder, not of either caller.
    //
    // The HDS responder regularly takes 2-4 s to reply, likely the ESP32 waking
    // from WiFi power-save, so MdnsResolver's 2000 ms default is too short. A
    // tablet log on that default showed 82 consecutive reconnect misses over
    // 7.5 h, each ending at ~2003 ms with nothing received, against a scale awake
    // on mains power; a scan 3 minutes after one miss resolved the same name in
    // 362 ms. macOS via QHostInfo shows the same band: a hostname fallback took
    // 3.68 s (log: "Resolving hdstest.local via QHostInfo..." at t=8.822 ->
    // resolved at t=12.504).
    //
    // Raising this is not free: see the worst-case chain at DecentScaleWifi's
    // call site, which already consumes the whole of BLEManager's 20 s
    // scale-connection timer.
    static constexpr int kHdsResolveTimeoutMs = 5000;

    // The DNS-SD service openscale advertises (v3.0.9+).
    static constexpr const char* kServiceType = "_decentscale._tcp.local";

    // Hostnames tried by the A-record fallback when no specific name is known.
    //
    // "hds" is the firmware default. "hds-2"/"hds-3" are a heuristic about user
    // habit, not protocol: neither openscale nor esp-idf renames on collision
    // (esp-idf only detects collisions), so a second scale never becomes
    // "hds-2.local" by itself. "hds-2" is a legal name (mdnsNameNormalize allows
    // a-z 0-9 '-') and the obvious thing to type for a second scale. Do not
    // extend this list believing it mirrors firmware behaviour.
    static QStringList defaultFallbackHostnames();

    /**
     * Resolve specific hostnames to addresses. Cancels any previous in-flight
     * probe. Emits resultFound() per hostname that resolves, then
     * probeFinished() exactly once when all have completed or timed out.
     */
    Q_INVOKABLE void probe(const QStringList& hostnames, int timeoutMs = kDefaultTimeoutMs);

    Q_INVOKABLE void probe(const QString& hostname, int timeoutMs = kDefaultTimeoutMs);

    /**
     * Start a DNS-SD browse. Runs until stopBrowse() or `timeoutMs` elapses,
     * emitting resultFound() as instances resolve, then browseFinished().
     *
     * Only fully-resolved instances are reported. A browse routinely returns
     * instance names that never resolve — stale registrations from a device that
     * rebooted or was renamed without sending a goodbye — and those are dropped
     * rather than shown. Observed: four instances for two live scales.
     */
    Q_INVOKABLE void browse(int timeoutMs = 15000);

    /** Safe to call when no browse is running. */
    Q_INVOKABLE void stopBrowse();

    /**
     * One line of WifiScaleNsdHelper's output, parsed.
     *
     * The helper's wire format is `instanceName\thost\tipv4\tport\tk=v|k=v`, plus
     * a `!fail\t<code>` sentinel when discovery could not start. Tabs because a
     * DNS-SD instance label may contain spaces and parentheses ("Half Decent
     * Scale (hdstest)") but not a tab.
     *
     * Compiled on every platform so it can be tested off-device; its only caller
     * is inside `#ifdef Q_OS_ANDROID`.
     */
    struct NsdLine {
        bool startFailure = false;  // the "!fail" sentinel
        QString failureCode;        // NsdManager error code, as text
        bool valid = false;         // enough fields to be an instance
        QString instanceName;
        QString hostname;           // may be empty — see WifiScaleNsdHelper.srvHostname
        QString address;
        quint16 port = 0;
        QMap<QString, QString> txt;
    };
    static NsdLine parseNsdLine(const QString& line);

    bool isProbing() const { return m_outstanding > 0; }
    bool isBrowsing() const { return m_browseInFlight; }

signals:
    /**
     * One discovered scale. May fire several times per scan — once per scale,
     * as each resolves. A result is never retracted: callers append to their
     * list and rebuild it on the next scan.
     */
    void resultFound(const WifiScaleResult& result);

    /**
     * An A-record probe finished. `ran` distinguishes "probed and found
     * nothing" from "never probed" (e.g. cancelled before starting), so callers
     * can log a silent network differently from a skipped step.
     */
    void probeFinished(bool ran);

    /**
     * A browse finished. `ran` is false when the browse could not actually run
     * — no backend available, socket refused, Local Network denied — as opposed
     * to running and finding nothing. Those look identical in the device list,
     * so the difference has to travel with the signal.
     */
    void browseFinished(bool ran);

private:
    // Compare outcomes across repeating browse cycles; elapsed time is not a state change.
    LogCollapse m_browseLog{LogCollapse::kChangesOnly};
    void logLookupMiss(const QString& hostname, const QString& text, const QString& detail);
    void logLookupResolved(const QString& hostname, const QString& address);
    // Android's NsdManager browse, started alongside the mjansson one in browse();
    // a no-op elsewhere, where the system resolver already owns port 5353. See
    // the definition.
    //
    // Shares m_browseCancel with the mjansson worker, so stopBrowse() ends both.
    // The worker, not stopBrowse(), tells the Java side to stop, keeping JNI off
    // the main thread at the cost of up to one poll slice of extra discovery.
    void startNsdBrowse(int timeoutMs, int generation);

    void cancelInFlight();
    void finishOneLookup();

    // A browse can have two workers in flight (mjansson, and on Android
    // NsdManager), finishing in either order. browseFinished() is terminal, so it
    // is emitted only once both are done. Ending on the first completion would
    // drop the late path's results, and NSD exists to find scales the other
    // path cannot.
    void finishOneBrowsePath(int generation, bool ran);

    int m_outstanding = 0;      // A-record lookups still pending
    bool m_anyProbeRan = false; // whether the current probe actually started
    QList<int> m_lookupIds;     // QHostInfo lookup ids (system-resolver path)
    QTimer* m_timeoutTimer = nullptr;

    // Same role as m_browseCancel below, for the direct A-record workers: without
    // it a cancelled probe's pool threads block for the full timeout, and app
    // quit waits on the pool.
    std::shared_ptr<std::atomic<bool>> m_probeCancel;

    bool m_browseInFlight = false;
    int m_browseGeneration = 0;
    // Browse workers still running for the current generation; see
    // finishOneBrowsePath(). 1 everywhere, 2 on Android when NsdManager started.
    int m_browsePathsOutstanding = 0;
    // OR of what each path reported, so "ran" stays true when either path ran.
    bool m_browseAnyRan = false;
    // Polled by the blocking worker so stopBrowse() can stop it. Otherwise it
    // holds a QThreadPool thread for its full deadline, and ~QCoreApplication
    // deletes the global pool, whose destructor calls waitForDone() unconditionally
    // (qcoreapplication.cpp:932, qthreadpool.cpp:484), so quit hangs for seconds
    // with the UI already gone.
    std::shared_ptr<std::atomic<bool>> m_browseCancel;

    // Bumped by cancelInFlight() so a late result from a cancelled or timed-out
    // probe is dropped; the blocking mDNS worker cannot be interrupted mid-query.
    int m_probeGeneration = 0;
};
