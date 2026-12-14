#pragma once

#include <QMap>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>

/**
 * Direct mDNS client for platforms where the system resolver cannot do what we
 * need. Built on the header-only mjansson/mdns library.
 *
 *  - resolveHostname(): ".local" hostname → IPv4. Needed on Android ONLY: its
 *    stock resolver (getaddrinfo, used by QHostInfo::lookupHost) returns
 *    NXDOMAIN for ".local" names. Everywhere else the OS resolver speaks mDNS
 *    (nss-mdns on Linux, Bonjour on macOS/iOS).
 *
 *  - browseService(): DNS-SD service enumeration. Needed on every non-Apple
 *    platform, because QHostInfo cannot browse at all (QTBUG-30823).
 *
 * iOS uses the system Bonjour APIs (DNSServiceBrowse), because a raw multicast
 * socket to 224.0.0.251 there requires the
 * com.apple.developer.networking.multicast entitlement, which Apple grants only
 * by per-app application. Only iOS is compiled out (`#ifndef Q_OS_IOS`,
 * `if(NOT IOS)` in CMakeLists.txt): macOS builds BOTH backends and defaults to
 * mjansson to exercise what Android ships (see BrowseBackend). Do not narrow
 * these guards to `NOT APPLE`.
 *
 * Multicast reception on Android requires a held WifiManager.MulticastLock;
 * resolveHostname()/browseService() each take one for their duration via
 * MulticastLock::Holder. Nothing holds one app-wide.
 */
namespace MdnsResolver {

/**
 * One DNS-SD service instance, fully resolved: only instances whose SRV and
 * address records were both obtained are produced. A browse routinely returns
 * instance names that never resolve — stale registrations from a device that
 * rebooted or was renamed without sending a goodbye. On a network with two live
 * Half Decent Scales, four instances answered the PTR browse and only two
 * resolved.
 */
struct ServiceInstance {
    // DNS-SD instance label with the service type stripped, e.g.
    // "Half Decent Scale (hdstest)". NOT unique: DNS-SD resolves instance-name
    // collisions by appending a suffix, so two unrenamed scales appear as
    // "Half Decent Scale" and "Half Decent Scale-2". Disambiguate with address.
    QString instanceName;
    QString hostname;   // SRV target, trailing dot stripped, e.g. "hdstest.local"
    QString address;    // resolved IPv4 dotted quad
    quint16 port = 0;
    // TXT key/value pairs, lowercased keys. EVERY key is optional — a Half
    // Decent Scale on firmware 3.1.12 publishes no "name" key at all despite
    // the firmware appearing to always set it.
    QMap<QString, QString> txt;
};

/**
 * Why a resolveHostname() call produced nothing. "Could not open a socket",
 * "every send failed" and "nobody answered" all return an empty string, and on
 * Android they have different fixes (multicast lock / permissions vs. the scale
 * asleep or on another SSID).
 *
 * `error` is set only when the lookup could not be performed. An empty `error`
 * with an empty result means the query went out and nothing came back.
 */
struct ResolveStats {
    bool socketOpened = false;
    int queries = 0;        // A-record queries sent (including retransmits)
    int sendsOk = 0;        // of those, how many the socket accepted
    int recordsSeen = 0;    // any mDNS record reaching our socket
    int aRecordsSeen = 0;   // of those, A records
    // Local port the query socket actually bound to. 5353: an ordinary query
    // answered by multicast. Anything else: a legacy (RFC 6762 section 6.7)
    // query the responder must answer by unicast, so the answer depends on it
    // being able to reach us directly. See QueryPort.
    int boundPort = 0;
    QString error;
};

/**
 * Blocks up to `timeoutMs`. MUST be called off the main thread. Returns an
 * empty string on timeout / failure.
 *
 * `cancel`, if set, is polled between retransmits and ends the query early,
 * for the same reason as browseService()'s.
 */
QString resolveHostname(const QString& hostname, int timeoutMs = 2000,
                        ResolveStats* stats = nullptr,
                        const std::atomic<bool>* cancel = nullptr);

/**
 * What a browse actually did. `error` is non-empty when the browse could not
 * run, which is otherwise indistinguishable from an empty network.
 */
struct BrowseStats {
    QString backend;        // "bonjour" or "mjansson"
    int instancesSeen = 0;  // named by the browse, resolved or not
    int resolved = 0;       // complete enough to be a result
    int dropped = 0;        // named but never resolved — stale registrations
    // Reported gone mid-browse (logged, never applied — the list is add-only
    // within a scan). BONJOUR ONLY: the mjansson path is a one-shot query, not
    // a live subscription, so -1 there means "not measured", not "none".
    int withdrawals = -1;
    qint64 elapsedMs = 0;
    // Same meaning as ResolveStats::boundPort. Zero on the Bonjour backend,
    // which owns no socket of ours to report.
    int boundPort = 0;
    QString error;
};

/**
 * Browse for DNS-SD service instances of `serviceType` (e.g.
 * "_decentscale._tcp.local"). Blocks up to `timeoutMs`. MUST be called off the
 * main thread. Returns only fully-resolved instances, in no particular order;
 * instances that never yielded an SRV + address are dropped, and logged.
 *
 * `onResolved`, if set, is invoked ON THE CALLING (worker) THREAD as each
 * instance becomes complete, at most once per instance; callers marshal to
 * their own thread. A live scale typically resolves in well under a second
 * while the browse runs on to its deadline.
 *
 * `cancel`, if set, is polled each loop iteration and ends the browse early.
 * The browse blocks a QThreadPool thread, and ~QCoreApplication calls
 * QThreadPool::waitForDone() unconditionally, so without it quitting mid-scan
 * holds the process open with the UI already gone.
 */
QVector<ServiceInstance> browseService(const QString& serviceType, int timeoutMs = 5000,
                                       const std::function<void(const ServiceInstance&)>& onResolved = {},
                                       BrowseStats* stats = nullptr,
                                       const std::atomic<bool>* cancel = nullptr);

/**
 * The join predicate: is a browsed instance complete enough to be a row? It
 * needs ALL THREE: an SRV target, a nonzero port, and an address for that
 * target. A ghost (PTR still cached, SRV/A expired) is a device that cannot be
 * connected to.
 *
 * Named because the mjansson browse applies it twice — incremental report and
 * final sweep — and the two drifting apart would report a scale mid-browse that
 * then vanishes from the returned vector. The Bonjour backend enforces the same
 * rule structurally: an instance enters its results only once DNSServiceResolve
 * and the address lookup have both replied.
 */
bool browseInstanceResolved(const QByteArray& srvTarget, quint16 port, bool haveAddress);

/**
 * Which implementation browseService() uses. Auto means Bonjour on iOS and
 * mjansson everywhere else — INCLUDING macOS, which has both compiled.
 *
 * macOS is the development platform, not a shipped one: the user populations
 * are Android (hundreds) and iOS, against about two macOS installs, both
 * developers. Bonjour is faster on macOS — 66-113 ms to a first row against
 * mjansson's 160-270 ms, because mDNSResponder is always listening — but
 * defaulting to it left the browse path three platforms ship unexercised on the
 * only machine anyone develops on.
 *
 * What that gives up is early warning for Bonjour: an iOS release build is
 * compiled only by CI. Run a browse with Bonjour before an iOS release.
 *
 * Selecting Mjansson on iOS does nothing (it is not compiled there).
 */
enum class BrowseBackend {
    Auto,
    Bonjour,
    Mjansson,
};

void setBrowseBackend(BrowseBackend backend);

/**
 * Which implementation resolves a ".local" HOSTNAME.
 *
 * Auto is what ships: mjansson on Android (its stock resolver returns NXDOMAIN
 * for ".local"), the system resolver everywhere else. Selecting Mjansson makes
 * a desktop build run the exact A-record path Android ships.
 *
 * Unlike BrowseBackend, macOS does NOT default to mjansson here: the mjansson
 * RESOLVER is Android-only while QHostInfo is what iOS ships, so flipping this
 * default too would leave both iOS paths without dev coverage.
 *
 * A Half Decent Scale on firmware 3.1.13 answered a DNS-SD browse from both
 * backends while Android's resolveHostname() got zero records from seven
 * A-record queries for the same name, seconds apart; this switch is what lets a
 * Mac run that failing call.
 *
 * Selecting Mjansson on iOS does nothing (it is not compiled there).
 */
enum class HostnameResolver {
    Auto,
    System,
    Mjansson,
};

void setHostnameResolver(HostnameResolver resolver);

/**
 * Which local port our own mDNS queries go out from — this decides whether a
 * responder answers us at all.
 *
 * mjansson sets the QU (unicast-response) bit unless the socket is bound to 5353.
 * A query from an ephemeral port is therefore a "legacy" query under RFC 6762
 * section 6.7, which the responder must answer by UNICAST — so the answer depends
 * on the responder being able to address this host directly. An openscale scale
 * has been measured refusing exactly that: a tablet that had never opened a
 * socket to it got zero records for hours while a Mac on the same LAN resolved it
 * in 272 ms, and a second scale on that LAN behaved oppositely toward the two
 * hosts in the same window. From 5353 the query is ordinary and the answer comes
 * back multicast, with nothing per-peer in the path. Binding 5353 with
 * SO_REUSEPORT is the openscale maintainers' recommended client-side workaround.
 *
 * Auto binds 5353 everywhere EXCEPT ANDROID, falling back to an ephemeral port
 * if that bind fails. Mdns forces 5353 with no fallback; Ephemeral forces the
 * legacy behaviour.
 *
 * ANDROID IS EXCLUDED BECAUSE THE SYSTEM DAEMON WINS THE PORT. It already owns
 * 5353; SO_REUSEPORT lets our bind succeed and then every inbound packet goes to
 * the daemon rather than to us. Measured on-device: records=0 for EVERY host,
 * including "homeassistant-chv.local", which the MQTT client needs and which
 * resolves normally from an ephemeral port. A MulticastLock was held throughout,
 * so this is not a multicast-permission problem — and in the same browse,
 * NsdManager (the daemon, on 5353) resolved a scale in 41 ms while our 5353
 * socket saw 2 records and failed. Before re-enabling 5353 there, force it with
 * QueryPort::Mdns and read boundPort and recordsSeen back out of the log.
 */
enum class QueryPort {
    Auto,
    Mdns,
    Ephemeral,
};

void setQueryPort(QueryPort port);
QueryPort queryPort();

/**
 * True when the next query socket will bind 5353 rather than an ephemeral port.
 * Exposed so a test can assert the platform-dependent decision; openQuerySocket()
 * branches on this, so the assertion and the behaviour cannot drift apart.
 */
bool queryPortUsesMdnsPort();

/** The requested policy, not the active one. */
QString queryPortName();

/**
 * Name of the resolver a hostname lookup would ACTUALLY use right now, not the
 * one requested — same reasoning as activeBrowseBackendName().
 */
QString activeHostnameResolverName();

/**
 * The two paths differ in threading, cancellation and stats, so the caller
 * branches on this rather than resolveHostname() choosing internally.
 */
bool useDirectHostnameResolver();

/**
 * Name of the backend a browse would ACTUALLY use right now — not merely the one
 * requested. Requesting Bonjour off Apple silently runs mjansson, so reporting
 * the request would make the diagnostic tools compare a backend against itself
 * and label both runs "bonjour".
 */
QString activeBrowseBackendName();

}  // namespace MdnsResolver
