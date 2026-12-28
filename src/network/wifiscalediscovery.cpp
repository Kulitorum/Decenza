#include "wifiscalediscovery.h"
#include <QDateTime>

#include "ble/scales/scalelogging.h"

#include <QHostInfo>
#include <QTimer>
#include <QDebug>
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QRunnable>
#include <QScopeGuard>
#include <QThreadPool>

#ifdef Q_OS_ANDROID
#include <QElapsedTimer>
#include <QJniObject>
#include <QMap>
#endif

#include "mdnsresolver.h"
#include "multicastlock.h"

QStringList WifiScaleDiscovery::defaultFallbackHostnames()
{
    return {QStringLiteral("hds.local"),
            QStringLiteral("hds-2.local"),
            QStringLiteral("hds-3.local")};
}

WifiScaleDiscovery::WifiScaleDiscovery(QObject* parent)
    : QObject(parent)
    , m_timeoutTimer(new QTimer(this))
{
    m_timeoutTimer->setSingleShot(true);
    connect(m_timeoutTimer, &QTimer::timeout, this, [this]() {
        if (m_outstanding <= 0) return;
        // INFO, not WARN: timing out with lookups outstanding is the ordinary
        // outcome on a network with no HDS scale. The wifi-scale-discovery spec
        // only requires it be recorded distinguishably.
        SCALE_INFO_TAGGED("WifiScaleDiscovery",
            QString("mDNS probe timed out with %1 lookup(s) outstanding")
                .arg(m_outstanding));
        const bool ran = m_anyProbeRan;
        cancelInFlight();
        emit probeFinished(ran);
    });
}

WifiScaleDiscovery::~WifiScaleDiscovery() {
    cancelInFlight();
    // Don't emit from a destructor; just release the worker so shutdown isn't
    // held up by a browse running out its deadline.
    if (m_browseCancel)
        m_browseCancel->store(true, std::memory_order_relaxed);
    m_browseCancel.reset();
    m_browseInFlight = false;
}

void WifiScaleDiscovery::probe(const QString& hostname, int timeoutMs) {
    probe(QStringList{hostname}, timeoutMs);
}

void WifiScaleDiscovery::probe(const QStringList& hostnames, int timeoutMs) {
    cancelInFlight();

    if (hostnames.isEmpty()) {
        emit probeFinished(false);
        return;
    }

    m_anyProbeRan = true;
    m_outstanding = static_cast<int>(hostnames.size());
    const int generation = ++m_probeGeneration;
    // Fresh token per probe; shared_ptr so a worker outliving this object never
    // dereferences freed memory.
    m_probeCancel = std::make_shared<std::atomic<bool>>(false);

    // DEBUG: the outcome lines below are the story; this only opens it.
    SCALE_LOG_TAGGED("WifiScaleDiscovery",
        QString("mDNS lookup of %1 (timeout %2 ms)")
            .arg(hostnames.join(QStringLiteral(", ")))
            .arg(timeoutMs));

    // A runtime choice, not an #ifdef, so a desktop build can take Android's
    // A-record path (devices action=browse_wifi resolver=mjansson). See MdnsResolver::HostnameResolver.
    const bool direct = MdnsResolver::useDirectHostnameResolver();

    for (const QString& hostname : hostnames) {
        if (direct) {
            // Android's stock resolver does not resolve ".local" names, so go
            // direct. resolveHostname() blocks, hence the worker thread, and
            // takes its own MulticastLock for the duration.
            QPointer<WifiScaleDiscovery> self(this);
            auto cancel = m_probeCancel;
            auto runnable = QRunnable::create([self, hostname, timeoutMs, generation, cancel]() {
                MdnsResolver::ResolveStats rs;
                const QString ip = MdnsResolver::resolveHostname(hostname, timeoutMs,
                                                                 &rs, cancel.get());
                QMetaObject::invokeMethod(qApp, [self, hostname, ip, generation, rs]() {
                    if (!self) return;
                    if (generation != self->m_probeGeneration) return;  // cancelled/timed out
                    if (self->m_outstanding <= 0) return;

                    if (ip.isEmpty()) {
                        // "Nobody answered" and "we never managed to ask" have
                        // different fixes — multicast lock / permissions versus a
                        // sleeping scale or the wrong SSID — so say which happened
                        // instead of logging one guess for both.
                        if (!rs.error.isEmpty()) {
                            SCALE_WARN_TAGGED("WifiScaleDiscovery",
                                QString("mDNS lookup of %1 could not run: %2").arg(hostname, rs.error));
                        } else {
                            self->logLookupMiss(hostname, QString("mDNS no responder for %1").arg(hostname),
                                                QString(" (%1 queries sent, %2 records seen)")
                                                    .arg(rs.queries).arg(rs.recordsSeen));
                        }
                    } else {
                        WifiScaleResult r;
                        r.foundBy = WifiScaleResult::Source::Fallback;
                        r.hostname = hostname;
                        r.address = ip;
                        self->logLookupResolved(hostname, ip);
                        emit self->resultFound(r);
                    }
                    self->finishOneLookup();
                }, Qt::QueuedConnection);
            });
            runnable->setAutoDelete(true);
            QThreadPool::globalInstance()->start(runnable);
        } else {
            const int id = QHostInfo::lookupHost(hostname, this,
                [this, hostname, generation](const QHostInfo& info) {
                    if (generation != m_probeGeneration) return;  // cancelled/timed out
                    if (m_outstanding <= 0) return;

                    if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
                        // INFO, not WARN: hds-2/hds-3 are absent on most networks,
                        // so a per-name failure is the normal case. The spec needs it
                        // recorded per name so a partial result is diagnosable.
                        logLookupMiss(hostname, QString("mDNS lookup failed for %1: %2")
                                                    .arg(hostname, info.errorString()), QString());
                    } else {
                        WifiScaleResult r;
                        r.foundBy = WifiScaleResult::Source::Fallback;
                        r.hostname = hostname;
                        r.address = info.addresses().first().toString();
                        logLookupResolved(hostname, r.address);
                        emit resultFound(r);
                    }
                    finishOneLookup();
                });
            m_lookupIds.append(id);
        }
    }

    // Watchdog with margin over the workers' own deadline when they own the
    // deadline: the direct path's workers normally report first, so the extra
    // second only matters if the thread pool is starved. QHostInfo has no
    // deadline of its own, so its branch gets the bare timeout.
    m_timeoutTimer->start(direct ? timeoutMs + 1000 : timeoutMs);
}

void WifiScaleDiscovery::finishOneLookup() {
    if (--m_outstanding > 0)
        return;
    m_timeoutTimer->stop();
    m_lookupIds.clear();
    const bool ran = m_anyProbeRan;
    m_anyProbeRan = false;
    emit probeFinished(ran);
}

void WifiScaleDiscovery::browse(int timeoutMs) {
    stopBrowse();

    m_browseInFlight = true;
    // The mjansson worker below is path one; startNsdBrowse() adds itself if it
    // actually starts a second. Counted here rather than after, so a worker that
    // completes before browse() returns cannot drive the count to zero early.
    m_browsePathsOutstanding = 1;
    m_browseAnyRan = false;
    const int generation = ++m_browseGeneration;
    const QString serviceType = QString::fromLatin1(kServiceType);
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_browseCancel = cancel;

    QPointer<WifiScaleDiscovery> self(this);
    auto runnable = QRunnable::create([self, serviceType, timeoutMs, generation, cancel]() {
        // onResolved fires on this worker thread; marshalling each result
        // individually is what makes rows appear as scales answer.
        MdnsResolver::BrowseStats stats;
        MdnsResolver::browseService(serviceType, timeoutMs,
            [self, generation](const MdnsResolver::ServiceInstance& si) {
                QMetaObject::invokeMethod(qApp, [self, si, generation]() {
                    if (!self) return;
                    if (generation != self->m_browseGeneration) return;  // stopped
                    if (!self->m_browseInFlight) return;

                    const WifiScaleResult r = WifiScaleResultUtil::fromBrowseTxt(
                        si.instanceName, si.hostname, si.address, si.port, si.txt);
                    SCALE_INFO_TAGGED("WifiScaleDiscovery",
                        QString("DNS-SD found %1 at %2 (%3) fw=%4")
                            .arg(r.instanceName.isEmpty() ? r.hostname : r.instanceName,
                                 r.address, r.hostname,
                                 r.firmwareVersion.isEmpty() ? QStringLiteral("?")
                                                             : r.firmwareVersion));
                    emit self->resultFound(r);
                }, Qt::QueuedConnection);
            },
            &stats, cancel.get());

        QMetaObject::invokeMethod(qApp, [self, generation, stats]() {
            if (!self) return;
            if (generation != self->m_browseGeneration) return;
            if (!self->m_browseInFlight) return;

            // A changed outcome matters; the same empty browse with a slightly
            // different elapsed time does not. ResultFound still identifies each scale.
            const QString result = QString("DNS-SD browse: backend=%1 resolved=%2 unresolved=%3 withdrawn=%4%5")
                .arg(stats.backend.isEmpty() ? QStringLiteral("?") : stats.backend)
                .arg(stats.resolved).arg(stats.dropped)
                .arg(stats.withdrawals < 0 ? QStringLiteral("not-measured") : QString::number(stats.withdrawals))
                .arg(stats.error.isEmpty() ? QString() : QStringLiteral(" error=%1").arg(stats.error));
            LogCollapse::Collapsed collapsed;
            if (self->m_browseLog.shouldLog(QStringLiteral("result"), result,
                                           QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
                const QString text = result + QStringLiteral(" elapsedMs=%1").arg(stats.elapsedMs)
                    + LogCollapse::suffixSimilar(collapsed);
                if (stats.error.isEmpty()) { SCALE_INFO_TAGGED("WifiScaleDiscovery", text); }
                else { SCALE_WARN_TAGGED("WifiScaleDiscovery", text); }
            }
            self->finishOneBrowsePath(generation, stats.error.isEmpty());
        }, Qt::QueuedConnection);
    });
    runnable->setAutoDelete(true);
    QThreadPool::globalInstance()->start(runnable);

    startNsdBrowse(timeoutMs, generation);
}

WifiScaleDiscovery::NsdLine WifiScaleDiscovery::parseNsdLine(const QString& line) {
    NsdLine out;
    // KeepEmptyParts: `host` is legitimately empty below API 36, and dropping
    // empty fields would slide `ipv4` into its place — the scale's address then
    // read as its hostname, which fails silently rather than loudly.
    const QStringList f = line.split(QLatin1Char('\t'));
    if (f.value(0) == QLatin1String("!fail")) {
        out.startFailure = true;
        out.failureCode = f.value(1);
        return out;
    }
    if (f.size() < 5) {
        // Every well-formed line has 5 fields, `host` present even when empty,
        // so this is a wire-format bug between the C++ and Java halves. Warn so
        // it is never mistaken for "nothing arrived this slice".
        SCALE_WARN_TAGGED("WifiScaleDiscovery",
            QString("NSD line malformed (%1 field(s), expected 5) — dropped").arg(f.size()));
        return out;
    }

    out.instanceName = f[0];
    out.hostname = f[1];
    out.address = f[2];
    out.port = static_cast<quint16>(f[3].toUShort());

    const QStringList pairs = f[4].split(QLatin1Char('|'), Qt::SkipEmptyParts);
    for (const QString& kv : pairs) {
        const qsizetype eq = kv.indexOf(QLatin1Char('='));
        if (eq > 0) out.txt.insert(kv.left(eq).toLower(), kv.mid(eq + 1));
    }
    // An address is the one field that cannot be recovered from anywhere else.
    out.valid = !out.address.isEmpty();
    return out;
}

#ifdef Q_OS_ANDROID
void WifiScaleDiscovery::startNsdBrowse(int timeoutMs, int generation) {
    // Android's own DNS-SD daemon, running beside the mjansson browse and feeding
    // the same resultFound stream. Not a fallback: both start together, because
    // the case this exists for is a mjansson browse that returns cleanly and
    // empty, indistinguishable from an empty LAN and so unusable as a trigger.
    //
    // The two fail for opposite reasons. A unicast reply is acked and retried by
    // the AP, so it survives a lossy WLAN better, but the scale can only send it
    // once it holds this device's MAC, which measurably it does not until we have
    // sent it IP traffic. A multicast reply needs no MAC but is fire-and-forget
    // and, on Android, needs a held MulticastLock. So the deterministic failure
    // (a tablet getting nothing for hours while a Mac resolves the same name) is a
    // per-peer unicast failure, which NsdManager's multicast path can recover
    // from. See docs/WIFI_SCALE_MDNS.md for the controls that established this.
    //
    // Deduplication is the caller's, by hostname (WifiScaleResultUtil::upsertByHostname).
    // The same scale answering both paths is expected, which is why the Java side
    // reports the SRV target rather than any other name for the host.
    auto cancel = m_browseCancel;
    if (!cancel) return;  // browse() always sets it; nothing to run without one

    // Per-browse handle. The Java side keys everything by this, so the scan's
    // instance and the reconnect ladder's instance never stop each other.
    static std::atomic<qint64> s_nextNsdToken{1};
    const qint64 token = s_nextNsdToken.fetch_add(1, std::memory_order_relaxed);

    // Register as the browse's second path BEFORE the worker can report. The
    // worker's completion decrements this, and browseFinished() waits for zero.
    ++m_browsePathsOutstanding;

    // Deadline starts here, on the object's thread, not when the worker is
    // scheduled: one scan queues five blocking tasks, so the delay is real. This
    // bounds the total at the cost of NSD discovery time when the pool is busy.
    // It does not clear the "Scanning…" indicator sooner: browseFinished() also
    // waits for the mjansson path, which measures its deadline from inside its
    // worker. If the pool delay exceeds timeoutMs the loop below never runs.
    QElapsedTimer queuedAt;
    queuedAt.start();

    QPointer<WifiScaleDiscovery> self(this);
    auto runnable = QRunnable::create([self, timeoutMs, generation, cancel, token, queuedAt]() {
        const char* const kHelper = "io/github/kulitorum/decenza_de1/WifiScaleNsdHelper";

        // Every exit from here must retire this path, or browseFinished() never
        // arrives and callers waiting on it hang. nsdRan stays false unless
        // discoverServices() actually started.
        bool nsdRan = false;
        const auto retirePath = qScopeGuard([self, generation, &nsdRan]() {
            const bool ran = nsdRan;
            QMetaObject::invokeMethod(qApp, [self, generation, ran]() {
                if (self) self->finishOneBrowsePath(generation, ran);
            }, Qt::QueuedConnection);
        });

        // Honour the cancel token before registering anything with NsdManager.
        // One Android scan queues five blocking tasks on the global pool (this
        // browse, the mjansson browse, and one per fallback hostname), so on a
        // 4-core tablet at least one starts late, and a runnable still queued
        // when stopBrowse() or ~WifiScaleDiscovery fired would otherwise do JNI
        // work for an object that is already gone.
        if (cancel->load(std::memory_order_relaxed))
            return;

        // This path needs the lock more than mjansson does: mjansson queries from
        // an ephemeral port and is answered by unicast, which needs no lock, while
        // NsdManager's answers come back multicast to the group, which the Wi-Fi
        // driver filters without one. Riding mjansson's Holder would leave this
        // browse deaf once that socket fails, exactly when it is the only path
        // that could still find a scale. Reference counted, so overlapping is free.
        MulticastLock::Holder multicastLock;

        QJniObject ctx = QNativeInterface::QAndroidApplication::context();
        if (!ctx.isValid()) {
            SCALE_WARN_TAGGED("WifiScaleDiscovery",
                QStringLiteral("NSD browse: no Android context"));
            return;
        }

        const bool started = QJniObject::callStaticMethod<jboolean>(
            kHelper, "startBrowse", "(Landroid/content/Context;J)Z",
            ctx.object(), static_cast<jlong>(token));
        if (!started) {
            // "Could not start" and "started and nobody answered" have completely
            // different fixes, and both show a user an empty list. Say which.
            SCALE_WARN_TAGGED("WifiScaleDiscovery",
                QStringLiteral("NSD browse could not run (NsdManager unavailable "
                               "or discoverServices rejected)"));
            return;
        }
        nsdRan = true;

        // Poll in slices so results reach the device list as each scale answers,
        // and the cancel token is honoured within one slice: a worker pinning a
        // pool thread for the full window hangs quit, since ~QCoreApplication
        // deletes the global pool and ~QThreadPool calls waitForDone()
        // unconditionally (qcoreapplication.cpp:932, qthreadpool.cpp:484).
        constexpr int kPollSliceMs = 400;
        const int sdk = QNativeInterface::QAndroidApplication::sdkVersion();
        const QElapsedTimer& clock = queuedAt;  // see queuedAt: measured from browse(), not from here
        int resolved = 0;
        int unnamed = 0;

        while (!cancel->load(std::memory_order_relaxed) && clock.elapsed() < timeoutMs) {
            const int remaining = static_cast<int>(timeoutMs - clock.elapsed());
            const QJniObject lineObj = QJniObject::callStaticObjectMethod(
                kHelper, "pollBrowse", "(JI)Ljava/lang/String;",
                static_cast<jlong>(token), static_cast<jint>(qMin(kPollSliceMs, remaining)));
            if (!lineObj.isValid())
                continue;  // nothing this slice

            const NsdLine parsed = WifiScaleDiscovery::parseNsdLine(lineObj.toString());
            if (parsed.startFailure) {
                // discoverServices() only accepted the request; the real start
                // failure arrives here, asynchronously. Retract nsdRan so this
                // path retires as "did not run". finishOneBrowsePath ORs the two
                // paths, so this changes browseFinished() only when mjansson also
                // failed; an NSD-only start failure shows only in this log line.
                nsdRan = false;
                SCALE_WARN_TAGGED("WifiScaleDiscovery",
                    QString("NSD browse failed to start (NsdManager error %1)")
                        .arg(parsed.failureCode));
                break;
            }
            if (!parsed.valid) continue;

            const QString instanceName = parsed.instanceName;
            const QString host = parsed.hostname;
            const QString ip = parsed.address;
            const quint16 port = parsed.port;

            if (host.isEmpty()) {
                // NsdServiceInfo.getHostname() is API 36; below that Android
                // exposes no SRV target at all, and the identity key every result
                // is stored under IS the hostname. Reporting a guessed name would
                // poison the saved "wifi:<hostname>" primary, so the row is
                // dropped — loudly, with the one thing a reader needs to know.
                ++unnamed;
                SCALE_WARN_TAGGED("WifiScaleDiscovery",
                    QString("NSD resolved '%1' at %2 but this Android (API %3) does not "
                            "expose the mDNS hostname — needs API 36+; add the scale by "
                            "IP if it does not appear otherwise")
                        .arg(instanceName, ip).arg(sdk));
                continue;
            }

            const QMap<QString, QString> txt = parsed.txt;
            ++resolved;

            QMetaObject::invokeMethod(qApp, [self, instanceName, host, ip, port, txt, generation]() {
                if (!self) return;
                if (generation != self->m_browseGeneration) return;
                if (!self->m_browseInFlight) return;
                const WifiScaleResult r = WifiScaleResultUtil::fromBrowseTxt(
                    instanceName, host, ip, port, txt);
                SCALE_INFO_TAGGED("WifiScaleDiscovery",
                    QString("NSD found %1 at %2 (%3) fw=%4")
                        .arg(r.instanceName.isEmpty() ? r.hostname : r.instanceName,
                             r.address, r.hostname,
                             r.firmwareVersion.isEmpty() ? QStringLiteral("?")
                                                         : r.firmwareVersion));
                emit self->resultFound(r);
            }, Qt::QueuedConnection);
        }

        // Read the Java-side counters before stopping: what NsdManager saw but
        // never passed to pollBrowse() is invisible to `resolved`/`unnamed`, so
        // without them an empty LAN and a browse that discarded every scale read
        // the same. The spec requires this of both paths (mjansson: instancesSeen).
        int nsdSeen = -1, nsdResolveFailed = -1, nsdNoAddress = -1;
        const QJniObject countersObj = QJniObject::callStaticObjectMethod(
            kHelper, "browseCounters", "(J)Ljava/lang/String;",
            static_cast<jlong>(token));
        if (countersObj.isValid()) {
            const QStringList parts = countersObj.toString().split(QLatin1Char('\t'));
            if (parts.size() == 3) {
                nsdSeen = parts[0].toInt();
                nsdResolveFailed = parts[1].toInt();
                nsdNoAddress = parts[2].toInt();
            }
        }

        QJniObject::callStaticMethod<void>(kHelper, "stopBrowse", "(J)V",
                                           static_cast<jlong>(token));

        // Collapsed on the outcome like the DNS-SD line, so on the object's thread:
        // the same empty browse with a different elapsed time is not a change.
        const QString result =
            QString("NSD browse finished — %1 resolved, %2 dropped for want "
                    "of a hostname; NsdManager saw %3 instance(s), %4 failed to "
                    "resolve, %5 had no usable IPv4")
                .arg(resolved).arg(unnamed)
                .arg(nsdSeen < 0 ? QStringLiteral("?") : QString::number(nsdSeen),
                     nsdResolveFailed < 0 ? QStringLiteral("?") : QString::number(nsdResolveFailed),
                     nsdNoAddress < 0 ? QStringLiteral("?") : QString::number(nsdNoAddress));
        const qint64 elapsedMs = clock.elapsed();
        QMetaObject::invokeMethod(qApp, [self, result, elapsedMs]() {
            if (!self) return;
            LogCollapse::Collapsed collapsed;
            if (self->m_browseLog.shouldLog(QStringLiteral("nsd"), result,
                                           QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
                SCALE_INFO_TAGGED("WifiScaleDiscovery",
                    result + QStringLiteral(" elapsedMs=%1").arg(elapsedMs)
                        + LogCollapse::suffixSimilar(collapsed));
            }
        }, Qt::QueuedConnection);
    });
    runnable->setAutoDelete(true);
    QThreadPool::globalInstance()->start(runnable);
}
#else
void WifiScaleDiscovery::startNsdBrowse(int, int) {
}
#endif

void WifiScaleDiscovery::finishOneBrowsePath(int generation, bool ran) {
    // A path from a superseded browse, or one that stopBrowse() already ended:
    // both already emitted their terminal signal, so this must not emit a second.
    if (generation != m_browseGeneration) return;
    if (!m_browseInFlight) return;

    m_browseAnyRan = m_browseAnyRan || ran;
    if (--m_browsePathsOutstanding > 0)
        return;

    m_browseInFlight = false;
    emit browseFinished(m_browseAnyRan);
}

void WifiScaleDiscovery::stopBrowse() {
    if (!m_browseInFlight)
        return;
    if (m_browseCancel)
        m_browseCancel->store(true, std::memory_order_relaxed);
    m_browseCancel.reset();
    // Bump the generation so any callbacks still in flight are dropped —
    // including each path's finishOneBrowsePath(), which is why the count is
    // cleared here rather than left to drain.
    ++m_browseGeneration;
    m_browsePathsOutstanding = 0;
    m_browseInFlight = false;
    // The worker's own completion is now discarded by the generation check, so
    // emit the terminal signal here or callers waiting on it would hang.
    emit browseFinished(false);
}

void WifiScaleDiscovery::cancelInFlight() {
    if (m_outstanding > 0) {
        ++m_probeGeneration;
        m_outstanding = 0;
        m_anyProbeRan = false;
    }
    // Release the Android workers rather than only discarding their results.
    if (m_probeCancel)
        m_probeCancel->store(true, std::memory_order_relaxed);
    m_probeCancel.reset();
    for (int id : m_lookupIds)
        QHostInfo::abortHostLookup(id);
    m_lookupIds.clear();
    if (m_timeoutTimer) m_timeoutTimer->stop();
}

// Once per run of misses per hostname: a ladder probing for a scale that is off
// repeats the same miss every cycle. Resolving the name ends the run. `detail`
// varies per lookup, so it is logged but not compared.
void WifiScaleDiscovery::logLookupMiss(const QString& hostname, const QString& text,
                                       const QString& detail)
{
    if (m_browseLog.shouldLog(QStringLiteral("miss:") + hostname, text,
                              QDateTime::currentMSecsSinceEpoch(), nullptr))
        SCALE_INFO_TAGGED("WifiScaleDiscovery", text + detail);
}

void WifiScaleDiscovery::logLookupResolved(const QString& hostname, const QString& address)
{
    const LogCollapse::Collapsed misses =
        m_browseLog.flush(QStringLiteral("miss:") + hostname, QDateTime::currentMSecsSinceEpoch());
    SCALE_INFO_TAGGED("WifiScaleDiscovery",
        QString("mDNS resolved %1 to %2%3").arg(hostname, address,
            misses.suppressed > 0
                ? QString(" (after %1 more unanswered lookup(s))").arg(misses.suppressed)
                : QString()));
}
