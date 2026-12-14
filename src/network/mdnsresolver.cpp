#include "mdnsresolver.h"

// Compiled on every platform EXCEPT iOS — keep in step with the `if(NOT IOS)`
// blocks in CMakeLists.txt that fetch the library and add its include directory.
// iOS is excluded because a raw multicast socket there needs an entitlement
// Apple grants by application (see the header). macOS builds this and defaults
// to it, and WifiScaleDiscovery::probe() branches at runtime on
// useDirectHostnameResolver(), so a desktop build can run the exact A-record
// path Android ships. Do NOT narrow this to Q_OS_DARWIN / `NOT APPLE`.
namespace {
// Declared ahead of the iOS guard below because the accessors that read it are
// compiled on every platform, while the socket code that acts on it is not.
// Written by the MCP tool on the main thread, read by whichever worker thread
// opens the next query socket — same race, and same treatment, as g_backend.
std::atomic<MdnsResolver::QueryPort> g_queryPort{MdnsResolver::QueryPort::Auto};
}  // namespace


// ---- This file's log prefix, defined ONCE -------------------------------
//
// The streaming form is kept rather than the (tag, QString) helpers because
// these sites interleave 2-8 values apiece and several are per-packet traces. Aliasing
// networklogging.h's stream helpers keeps the "[marker][tag] " shape to its one
// definition in logtags.h, and keeps bare qDebug/qWarning out of this file,
// which is what lets it sit in check_log_markers.py's COVERED_GLOBS.
#define MDNS_DBG  NETWORK_DBG_STREAM("MdnsResolver")
#define MDNS_WARN NETWORK_WARN_STREAM("MdnsResolver")

#include "core/networklogging.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QStringList>

#include <cerrno>
#ifdef Q_OS_WIN
#include <winsock2.h>
#else
#include <poll.h>
#endif

namespace {

// Returns >0 readable, 0 timed out, <0 error with errno set.
//
// poll(), never select(). select()'s fd_set is a fixed FD_SETSIZE-bit (1024)
// bitmap indexed by descriptor NUMBER, so FD_SET() on a descriptor >= 1024
// writes past the end of it. Android's bionic abort()s on that, UNCONDITIONALLY
// (the NDK sysroot's sys/select.h defines FD_SET as __FD_SET_chk and says "Use
// <poll.h> instead") — #1773: after ~96 h uptime discovery's four mDNS sockets
// came back as fds 1024-1027 and the first FD_SET killed the app. glibc only
// checks under _FORTIFY_SOURCE and Apple's libc not at all, so elsewhere an
// unfortified build corrupts the stack silently.
//
// POLLERR/POLLHUP/POLLNVAL are raised in `revents` whether requested or not,
// and poll() counts that descriptor as ready, so an INVALID fd comes back as
// ret == 1 with POLLNVAL where select() returned -1/EBADF. Forwarded raw, every
// caller's `ret < 0` arm is unreachable, the browse reports an empty network
// instead of an aborted one, and the resolve loop spins at 100% calling
// recvfrom() on a dead socket. So faults map to -1. POLLERR and POLLHUP too,
// STRICTER than select() (which reported both as readable): on unconnected UDP
// multicast sockets neither is expected, and such a socket has nothing left to
// give these loops.
int waitReadable(int fd, int timeoutMs)
{
#ifdef Q_OS_WIN
    WSAPOLLFD pfd;
    pfd.fd = static_cast<SOCKET>(fd);
    pfd.events = POLLRDNORM;
#else
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
#endif
    pfd.revents = 0;

#ifdef Q_OS_WIN
    const int ret = WSAPoll(&pfd, 1, timeoutMs);
    if (ret < 0) {
        // WSAPoll reports through WSAGetLastError(), not errno, so a caller
        // reading errno would otherwise see a stale value. WSAEINTR is a
        // different NUMBER from EINTR (10004 vs 4), so translate it rather than
        // leaving the callers' `errno == EINTR` retry permanently false.
        const int wsaErr = WSAGetLastError();
        errno = (wsaErr == WSAEINTR) ? EINTR : wsaErr;
        return -1;
    }
#else
    const int ret = poll(&pfd, 1, timeoutMs);
    if (ret < 0)
        return -1;   // errno already set
#endif

    // Only a fault with NO readable data is an error: POLLHUP can arrive
    // alongside pending data, and that data is still worth reading.
#ifdef Q_OS_WIN
    const bool readable = (pfd.revents & (POLLRDNORM | POLLRDBAND)) != 0;
#else
    const bool readable = (pfd.revents & POLLIN) != 0;
#endif
    if (ret > 0 && !readable && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
        errno = (pfd.revents & POLLNVAL) ? EBADF : EIO;
        return -1;
    }
    return ret;
}

// POSIX hands out the lowest-numbered UNUSED descriptor, so fd N proves 0..N-1
// are all in use — a lower bound on the count (holes from a partly reclaimed
// leak can make it under-report, never over-report). That bound diagnosed
// #1773: the log read `sock= 1024` moments before the abort, but could not say
// WHAT held the other thousand, and the debug log attached to the crash report
// is the only channel back. With poll() the abort is gone, so a leak would
// otherwise resurface only as opens failing far from its cause.
//
// Linux/Android only, around the WHOLE function. Windows does not hand out
// lowest-free descriptors — mdns.h returns `(int)socket(...)`, a kernel HANDLE
// allocated in multiples of four, so a Qt app with a few hundred open would
// warn on every resolve about nothing. macOS/iOS cannot produce the breakdown.
#if defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
void reportFdPressureIfHigh(int fd, const char* what)
{
    // Half of FD_SETSIZE: well clear of normal (the app sits in the low tens)
    // and well before 1024, so the report lands BEFORE it is critical.
    constexpr int kFdWarnThreshold = 512;
    if (fd < kFdWarnThreshold)
        return;

    // Group by kind, not by individual entry: 900 lines of "socket:[12345]" is
    // unreadable in a submitted log, while "socket=890, anon_inode=12" names the
    // culprit's shape in one line. Sockets then point at the servers and
    // clients; anon_inode at event loops and timers; a /data path at files.
    QMap<QString, int> byKind;
    QDir fdDir(QStringLiteral("/proc/self/fd"));
    // Every entry is a symlink to a socket/pipe/anon_inode/file, so ask for all
    // entry types and System — a QDir::Files filter matches almost none of them.
    const QStringList entries = fdDir.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    if (entries.isEmpty()) {
        // Empty is never true — we hold at least the triggering socket.
        // entryList() returns {} on failure, here EMFILE on the opendir: reading
        // /proc/self/fd costs a descriptor, the very thing running out.
        MDNS_WARN << "HIGH FD PRESSURE:" << what << "opened fd" << fd
                  << "— /proc/self/fd unreadable, no breakdown available";
        return;
    }
    for (const QString& entry : entries) {
        QString kind = QFileInfo(fdDir.filePath(entry)).symLinkTarget();
        const qsizetype colon = kind.indexOf(':');
        if (colon > 0)
            kind = kind.left(colon);          // socket:[123] -> socket
        else if (kind.startsWith('/'))
            kind = QFileInfo(kind).path();    // /data/user/0/... -> its directory
        if (kind.isEmpty())
            kind = QStringLiteral("(unknown)");
        byKind[kind] += 1;
    }

    QStringList parts;
    for (auto it = byKind.cbegin(); it != byKind.cend(); ++it)
        parts << QStringLiteral("%1=%2").arg(it.key()).arg(it.value());

    // entries.size() includes the descriptor entryList() held while scanning,
    // so it reads one high; it is an order-of-magnitude signal.
    MDNS_WARN << "HIGH FD PRESSURE:" << what << "opened fd" << fd
              << "— process holds ~" << entries.size()
              << "descriptors:" << parts.join(QStringLiteral(", "));
}
#else
inline void reportFdPressureIfHigh(int, const char*) {}
#endif

}  // namespace

#ifndef Q_OS_IOS

#include "multicastlock.h"


#include <QHostAddress>
#include <QElapsedTimer>
#include <QByteArray>
#include <QDebug>
#include <QSet>

// mjansson/mdns is header-only: MDNS_IMPLEMENTATION must be defined in exactly
// ONE translation unit across the whole binary, and this is it.
#define MDNS_IMPLEMENTATION
#include <mdns.h>

#include <cstring>
#include <cerrno>

namespace {

struct MdnsResolveContext {
    QByteArray hostname;   // lowercased, no trailing dot
    QString resolvedIp;
    // Diagnostics: distinguish "no packets arrived" from "packets arrived but
    // the wanted A record never did / was filtered". See resolveHostname().
    int recordsSeen = 0;     // every record across every response packet
    int aRecordsSeen = 0;    // A records specifically (any name)
    bool verbose = false;
};

const char* rtypeName(uint16_t rtype)
{
    switch (rtype) {
        case MDNS_RECORDTYPE_A:    return "A";
        case MDNS_RECORDTYPE_PTR:  return "PTR";
        case MDNS_RECORDTYPE_SRV:  return "SRV";
        case MDNS_RECORDTYPE_AAAA: return "AAAA";
        case MDNS_RECORDTYPE_TXT:  return "TXT";
        default:                   return "?";
    }
}

// mjansson/mdns record callback. Fires once per record in each response packet,
// for records from ALL responders on the network (not just our target).
int mdnsResolveCallback(int sock, const struct sockaddr* from, size_t addrlen,
                        mdns_entry_type_t entry, uint16_t query_id,
                        uint16_t rtype, uint16_t rclass, uint32_t ttl,
                        const void* data, size_t size,
                        size_t name_offset, size_t name_length,
                        size_t record_offset, size_t record_length,
                        void* user_data)
{
    Q_UNUSED(sock); Q_UNUSED(from); Q_UNUSED(addrlen);
    Q_UNUSED(query_id); Q_UNUSED(rclass); Q_UNUSED(ttl);
    Q_UNUSED(name_length);

    auto* ctx = static_cast<MdnsResolveContext*>(user_data);
    ctx->recordsSeen++;
    if (rtype == MDNS_RECORDTYPE_A)
        ctx->aRecordsSeen++;

    if (!ctx->resolvedIp.isEmpty())
        return 0;

    // Done for all record types so the verbose log can show what's on the wire.
    char namebuf[256];
    size_t nameOffset = name_offset;
    mdns_string_t name = mdns_string_extract(data, size, &nameOffset, namebuf, sizeof(namebuf));
    QByteArray recordName = QByteArray(name.str, static_cast<qsizetype>(name.length));
    if (recordName.endsWith('.'))
        recordName.chop(1);

    if (ctx->verbose) {
        const char* entryStr = entry == MDNS_ENTRYTYPE_ANSWER ? "ANSWER"
                             : entry == MDNS_ENTRYTYPE_AUTHORITY ? "AUTH"
                             : entry == MDNS_ENTRYTYPE_ADDITIONAL ? "ADD'L" : "?";
        MDNS_DBG << "  rx" << entryStr
                           << rtypeName(rtype) << "name=" << recordName;
    }

    if (rtype != MDNS_RECORDTYPE_A)
        return 0;

    // Accept the A record from ANY section (ANSWER/ADDITIONAL/AUTHORITY) — some
    // lightweight responders (e.g. ESP32) place the host A record outside the
    // ANSWER section. Match is by name, which is the real correctness gate.
    if (recordName.toLower() != ctx->hostname.toLower())
        return 0;

    struct sockaddr_in addr;
    mdns_record_parse_a(data, size, record_offset, record_length, &addr);
    ctx->resolvedIp = QHostAddress(ntohl(addr.sin_addr.s_addr)).toString();
    return 0;
}

// ---------------------------------------------------------------------------
// DNS-SD service browse
// ---------------------------------------------------------------------------

struct MdnsBrowseInstance {
    // Instance name as it appeared on the wire, ORIGINAL CASE. The map key is
    // lowercased so the PTR/SRV/TXT joins are case-insensitive (DNS names are),
    // but this is what the user sees as the scale's name — lowercasing it would
    // turn "Half Decent Scale" into "half decent scale" on every row.
    QByteArray displayName;
    QByteArray target;   // SRV target host, trailing dot stripped
    quint16 port = 0;
    QMap<QString, QString> txt;
};

struct MdnsBrowseContext {
    QByteArray serviceType;  // lowercased, no trailing dot
    QMap<QByteArray, MdnsBrowseInstance> instances;  // full instance name -> data
    QMap<QByteArray, QString> addresses;             // host -> dotted-quad IPv4
    QSet<QByteArray> reported;  // already handed to the incremental callback
    int recordsSeen = 0;
};

QByteArray recordNameOf(const void* data, size_t size, size_t name_offset)
{
    char namebuf[256];
    size_t off = name_offset;
    mdns_string_t name = mdns_string_extract(data, size, &off, namebuf, sizeof(namebuf));
    QByteArray out(name.str, static_cast<qsizetype>(name.length));
    if (out.endsWith('.'))
        out.chop(1);
    // DNS names are case-insensitive and the SRV/TXT/A joins key off these
    // strings: a responder casing PTR rdata differently from the SRV owner name
    // would otherwise fail to join and be logged as a stale registration.
    return out.toLower();
}

// "Half Decent Scale (hdstest)._decentscale._tcp.local" + "_decentscale._tcp.local"
// -> "Half Decent Scale (hdstest)".
//
// mjansson joins DNS labels with '.', copying label bytes verbatim, so spaces
// and parentheses in a DNS-SD instance label survive unescaped. A literal '.'
// inside an instance label would be ambiguous here; DNS-SD allows it but it is
// vanishingly rare and the fallback (returning the full name) is still usable.
QString stripServiceSuffix(const QByteArray& fullName, const QByteArray& serviceType)
{
    const QByteArray suffix = "." + serviceType;
    if (fullName.size() > suffix.size() && fullName.toLower().endsWith(suffix))
        return QString::fromUtf8(fullName.left(fullName.size() - suffix.size()));
    return QString::fromUtf8(fullName);
}

// Caller must already have checked that the SRV target and its address are present.
MdnsResolver::ServiceInstance makeInstance(const QByteArray& fullName,
                                           const MdnsBrowseInstance& inst,
                                           const MdnsBrowseContext& ctx)
{
    MdnsResolver::ServiceInstance si;
    // Strip the suffix from the ORIGINAL-CASE name, not the lowercased key.
    si.instanceName = stripServiceSuffix(
        inst.displayName.isEmpty() ? fullName : inst.displayName, ctx.serviceType);
    si.hostname = QString::fromUtf8(inst.target);
    si.address = ctx.addresses.value(inst.target);
    si.port = inst.port;
    si.txt = inst.txt;
    return si;
}

int mdnsBrowseCallback(int sock, const struct sockaddr* from, size_t addrlen,
                       mdns_entry_type_t entry, uint16_t query_id,
                       uint16_t rtype, uint16_t rclass, uint32_t ttl,
                       const void* data, size_t size,
                       size_t name_offset, size_t name_length,
                       size_t record_offset, size_t record_length,
                       void* user_data)
{
    Q_UNUSED(sock); Q_UNUSED(from); Q_UNUSED(addrlen);
    Q_UNUSED(entry); Q_UNUSED(query_id); Q_UNUSED(rclass); Q_UNUSED(ttl);
    Q_UNUSED(name_length);

    auto* ctx = static_cast<MdnsBrowseContext*>(user_data);
    ctx->recordsSeen++;

    const QByteArray recordName = recordNameOf(data, size, name_offset);
    char strbuf[256];

    switch (rtype) {
        case MDNS_RECORDTYPE_PTR: {
            // Only PTRs for the service type we asked about; the network is
            // full of other services answering their own browses.
            if (recordName != ctx->serviceType)   // both already lowercased
                return 0;
            mdns_string_t inst = mdns_record_parse_ptr(data, size, record_offset,
                                                       record_length, strbuf, sizeof(strbuf));
            QByteArray instName(inst.str, static_cast<qsizetype>(inst.length));
            if (instName.endsWith('.'))
                instName.chop(1);
            const QByteArray display = instName;      // preserve wire casing
            instName = instName.toLower();             // key: matches recordNameOf()
            if (!instName.isEmpty() && !ctx->instances.contains(instName)) {
                MdnsBrowseInstance fresh;
                fresh.displayName = display;
                ctx->instances.insert(instName, fresh);
            }
            break;
        }
        case MDNS_RECORDTYPE_SRV: {
            if (!ctx->instances.contains(recordName))
                return 0;
            mdns_record_srv_t srv = mdns_record_parse_srv(data, size, record_offset,
                                                          record_length, strbuf, sizeof(strbuf));
            QByteArray target(srv.name.str, static_cast<qsizetype>(srv.name.length));
            if (target.endsWith('.'))
                target.chop(1);
            target = target.toLower();       // key into ctx->addresses
            MdnsBrowseInstance& inst = ctx->instances[recordName];
            inst.target = target;
            inst.port = srv.port;
            break;
        }
        case MDNS_RECORDTYPE_TXT: {
            if (!ctx->instances.contains(recordName))
                return 0;
            mdns_record_txt_t txt[32];
            size_t count = mdns_record_parse_txt(data, size, record_offset, record_length,
                                                 txt, sizeof(txt) / sizeof(txt[0]));
            MdnsBrowseInstance& inst = ctx->instances[recordName];
            for (size_t i = 0; i < count; ++i) {
                const QString key = QString::fromUtf8(txt[i].key.str,
                                                      static_cast<qsizetype>(txt[i].key.length)).toLower();
                const QString value = QString::fromUtf8(txt[i].value.str,
                                                        static_cast<qsizetype>(txt[i].value.length));
                if (!key.isEmpty())
                    inst.txt.insert(key, value);
            }
            break;
        }
        case MDNS_RECORDTYPE_A: {
            // Keep every A record seen — the SRV that needs it may arrive in a
            // later packet, so we cannot filter by "targets we know about" yet.
            struct sockaddr_in addr;
            mdns_record_parse_a(data, size, record_offset, record_length, &addr);
            ctx->addresses.insert(recordName,
                                  QHostAddress(ntohl(addr.sin_addr.s_addr)).toString());
            break;
        }
        default:
            break;
    }
    return 0;
}

// THE PORT DECIDES WHO ANSWERS US: mjansson sets the QU (unicast-response) bit
// on every query unless getsockname() says the socket is on 5353
// (mdns.h:1085-1092). See QueryPort in the header for why 5353 is preferred and
// why Android is excluded. Preferred, not required: the bind can fail (another
// process holding 5353 without SO_REUSEPORT), and a legacy query that sometimes
// works beats no socket at all.
int openQuerySocket(int* boundPortOut)
{
    if (boundPortOut) *boundPortOut = 0;

    const MdnsResolver::QueryPort want = g_queryPort.load(std::memory_order_relaxed);

    // The platform branch lives only in queryPortUsesMdnsPort(), so the test
    // suite asserts exactly what runs here.
    const bool try5353 = MdnsResolver::queryPortUsesMdnsPort();
    const bool allowFallback = want == MdnsResolver::QueryPort::Auto;

    int sock = -1;
    if (try5353) {
        struct sockaddr_in bindAddr;
        memset(&bindAddr, 0, sizeof(bindAddr));
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        bindAddr.sin_port = htons(MDNS_PORT);
        // SO_REUSEADDR and SO_REUSEPORT are set by the library itself
        // (mdns.h:405-408), so sharing 5353 with a system daemon is expected
        // rather than something to arrange here.
        sock = mdns_socket_open_ipv4(&bindAddr);
        if (sock < 0 && !allowFallback)
            return -1;
    }
    if (sock < 0) {
        struct sockaddr_in bindAddr;
        memset(&bindAddr, 0, sizeof(bindAddr));
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        sock = mdns_socket_open_ipv4(&bindAddr);
    }
    if (sock < 0)
        return -1;

    // One report point for both backends' query sockets, since PR Kulitorum/Decenza#1772 gave them a
    // shared opener.
    reportFdPressureIfHigh(sock, "mDNS query socket");

    // Report the port the kernel gave us, not the one we asked for: those differ
    // whenever the 5353 bind failed, and that difference is the whole diagnostic.
    if (boundPortOut) {
        struct sockaddr_in local;
        socklen_t len = sizeof(local);
        if (getsockname(sock, reinterpret_cast<struct sockaddr*>(&local), &len) == 0)
            *boundPortOut = ntohs(local.sin_port);
    }
    return sock;
}

}  // namespace

namespace MdnsResolver {

QString resolveHostname(const QString& hostname, int timeoutMs,
                        ResolveStats* stats, const std::atomic<bool>* cancel)
{
    // Held for the whole lookup. Without it Android's Wi-Fi driver silently drops
    // every multicast frame addressed to the group, so a 5353 socket — whose
    // answers come back multicast — receives nothing at all while the sends and
    // the group join both report success. See MulticastLock.
    MulticastLock::Holder multicastLock;

    int boundPort = 0;
    int sock = openQuerySocket(&boundPort);
    if (sock < 0) {
        MDNS_WARN << "socket open FAILED for" << hostname
                   << "errno=" << errno;
        if (stats)
            stats->error = QString("mDNS socket open failed (errno %1)").arg(errno);
        return {};
    }
    if (stats) {
        stats->socketOpened = true;
        stats->boundPort = boundPort;
    }

    char buffer[2048];
    QByteArray hostBytes = hostname.toUtf8();

    MdnsResolveContext ctx;
    ctx.hostname = hostBytes;
    if (ctx.hostname.endsWith('.'))
        ctx.hostname.chop(1);
    ctx.verbose = false;  // flip to true to log every record seen (verbose probe diagnostics)

    // Without srcPort "records=0" cannot be read (see ResolveStats::boundPort).
    MDNS_DBG << "start host=" << hostname
                       << "timeout=" << timeoutMs << "ms sock=" << sock
                       << "srcPort=" << boundPort;

    int sendCount = 0;
    int sendOk = 0;  // successful sends — distinguishes "no responder" from "couldn't send"

    // mDNS clients MUST retransmit: a single multicast query can be silently
    // dropped (WiFi multicast is unacknowledged and sent at a low rate), and a
    // busy responder may miss it entirely. This matters acutely for the Half
    // Decent Scale — its ESP32 shares one radio between BLE and WiFi, so while
    // it's BLE-connected (heartbeats every ~2 s) incoming multicast is often
    // missed. A single query frequently goes unanswered even though the scale
    // resolves fine for `dns-sd`/Bonjour, which re-ask.
    constexpr int kRetransmitMs = 750;

    QElapsedTimer deadline;
    deadline.start();
    qint64 nextSendAt = 0;

    while (deadline.elapsed() < timeoutMs && ctx.resolvedIp.isEmpty()) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            break;   // probe superseded or app quitting — release the pool thread
        if (deadline.elapsed() >= nextSendAt) {
            // Best-effort: a failed send is not fatal (transient ENOBUFS on a
            // congested interface) — keep polling and retry on the next tick.
            int sendRet = mdns_query_send(sock, MDNS_RECORDTYPE_A, hostBytes.constData(),
                                          static_cast<size_t>(hostBytes.size()),
                                          buffer, sizeof(buffer), 0);
            ++sendCount;
            if (sendRet >= 0) ++sendOk;
            // Only a failed send: the summary line carries the count.
            if (sendRet < 0)
                MDNS_DBG << "  query #" << sendCount << "send failed, errno=" << errno;
            nextSendAt = deadline.elapsed() + kRetransmitMs;
        }

        const int remaining = static_cast<int>(timeoutMs - deadline.elapsed());
        if (remaining <= 0) break;
        const int slice = qMin(remaining, kRetransmitMs);

        int ret = waitReadable(sock, slice);
        if (ret < 0) {
            if (errno == EINTR) continue;
            // Otherwise a descriptor fault lands in the summary below as
            // "records=0", which reads as a network fault.
            MDNS_WARN << "resolve wait failed for" << hostname << "errno=" << errno;
            if (stats && stats->error.isEmpty())
                stats->error = QString("wait on socket failed (errno %1) — resolve aborted early").arg(errno);
            break;
        }
        if (ret == 0) continue;

        mdns_query_recv(sock, buffer, sizeof(buffer),
                        mdnsResolveCallback, &ctx, 0);
    }

    mdns_socket_close(sock);

    // Summary fork for diagnosis:
    //  - records=0           → NO multicast responses reached our socket at all
    //                          (interface/multicast-lock/routing problem).
    //  - records>0, aRecs=0  → responses arrive but no A records (unexpected).
    //  - records>0, aRecs>0, result empty → A records arrive but none named
    //                          like our host → the scale isn't answering THIS
    //                          query (responder/name issue), even though other
    //                          hosts on the LAN are.
    //  - result set          → success.
    MDNS_DBG << "done host=" << hostname
                       << "result=" << (ctx.resolvedIp.isEmpty() ? QString("(none)") : ctx.resolvedIp)
                       << "queries=" << sendCount
                       << "records=" << ctx.recordsSeen
                       << "aRecords=" << ctx.aRecordsSeen
                       << "srcPort=" << boundPort
                       << "elapsed=" << deadline.elapsed() << "ms";

    // Distinguish a transport failure (every query send failed — e.g. no
    // multicast route / persistent ENOBUFS) from a silent responder, so triage
    // doesn't conflate "couldn't ask" with "asked but got no answer".
    if (sendCount > 0 && sendOk == 0) {
        MDNS_WARN << "all" << sendCount
                             << "query sends FAILED for" << hostname
                             << "— transport problem, not necessarily an absent responder";
        if (stats)
            stats->error = QString("all %1 mDNS query sends failed — transport problem, "
                                   "not necessarily an absent responder").arg(sendCount);
    }

    if (stats) {
        stats->queries = sendCount;
        stats->sendsOk = sendOk;
        stats->recordsSeen = ctx.recordsSeen;
        stats->aRecordsSeen = ctx.aRecordsSeen;
    }

    return ctx.resolvedIp;
}

QVector<ServiceInstance> browseServiceMjansson(const QString& serviceType, int timeoutMs,
                                              const std::function<void(const ServiceInstance&)>& onResolved,
                                              BrowseStats* stats,
                                              const std::atomic<bool>* cancel)
{
    if (stats) stats->backend = QStringLiteral("mjansson");
    // Same reason as resolveHostname() — a browse's answers are multicast when
    // the query goes out from 5353, and Android filters those without this.
    MulticastLock::Holder multicastLock;

    int boundPort = 0;
    int sock = openQuerySocket(&boundPort);
    if (sock < 0) {
        MDNS_WARN << "browse socket open FAILED for" << serviceType
                   << "errno=" << errno;
        if (stats) stats->error = QString("socket open failed (errno %1)").arg(errno);
        return {};
    }
    if (stats) stats->boundPort = boundPort;

    char buffer[2048];

    MdnsBrowseContext ctx;
    ctx.serviceType = serviceType.toUtf8().toLower();
    if (ctx.serviceType.endsWith('.'))
        ctx.serviceType.chop(1);

    // Retransmit for the same reason resolveHostname does: the scale's ESP32
    // shares one radio between BLE and WiFi and routinely misses a single
    // multicast query while BLE-connected.
    constexpr int kRetransmitMs = 750;

    QElapsedTimer deadline;
    deadline.start();
    qint64 nextSendAt = 0;
    int sendCount = 0;
    int sendOk = 0;

    while (deadline.elapsed() < timeoutMs) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            break;   // scan ended or app quitting — do not hold the pool thread
        if (deadline.elapsed() >= nextSendAt) {
            // The PTR query is the browse. Responders bundle the matching SRV,
            // TXT and A records into the same packet as additional records, so
            // one exchange usually yields everything; the follow-up queries
            // below cover responders that don't.
            int sendRet = mdns_query_send(sock, MDNS_RECORDTYPE_PTR,
                                          ctx.serviceType.constData(),
                                          static_cast<size_t>(ctx.serviceType.size()),
                                          buffer, sizeof(buffer), 0);
            ++sendCount;
            if (sendRet >= 0) ++sendOk;

            // Chase anything still incomplete: an instance with no SRV yet, and
            // an SRV target with no address yet. Cheap (a couple of unicast-
            // requested queries) and it turns a partial answer into a usable row.
            //
            // Counted like the PTR query: if chase sends fail systematically
            // (persistent ENOBUFS) the instance is otherwise logged only as
            // "dropped unresolved", identical to a responder that never answered.
            for (auto it = ctx.instances.cbegin(); it != ctx.instances.cend(); ++it) {
                int chaseRet = 0;
                if (it->port == 0 || it->target.isEmpty()) {
                    const QByteArray& n = it.key();
                    chaseRet = mdns_query_send(sock, MDNS_RECORDTYPE_SRV, n.constData(),
                                               static_cast<size_t>(n.size()),
                                               buffer, sizeof(buffer), 0);
                } else if (!ctx.addresses.contains(it->target)) {
                    const QByteArray& t = it->target;
                    chaseRet = mdns_query_send(sock, MDNS_RECORDTYPE_A, t.constData(),
                                               static_cast<size_t>(t.size()),
                                               buffer, sizeof(buffer), 0);
                } else {
                    continue;
                }
                ++sendCount;
                if (chaseRet >= 0) ++sendOk;
            }

            nextSendAt = deadline.elapsed() + kRetransmitMs;
        }

        const int remaining = static_cast<int>(timeoutMs - deadline.elapsed());
        if (remaining <= 0) break;
        const int slice = qMin(remaining, kRetransmitMs);

        int ret = waitReadable(sock, slice);
        if (ret < 0) {
            if (errno == EINTR) continue;
            // Anything else (EBADF, EINVAL, ENOMEM) aborts the browse. Without
            // recording it the summary is indistinguishable from an empty
            // network, which is the exact confusion BrowseStats exists to stop.
            MDNS_WARN << "browse wait failed errno=" << errno;
            if (stats && stats->error.isEmpty())
                stats->error = QString("wait on socket failed (errno %1) — browse aborted early").arg(errno);
            break;
        }
        if (ret == 0) continue;

        mdns_query_recv(sock, buffer, sizeof(buffer), mdnsBrowseCallback, &ctx, 0);

        // Report anything that just became complete, instead of making the
        // caller wait out the full deadline for a scale that answered in 200 ms.
        if (onResolved) {
            for (auto it = ctx.instances.cbegin(); it != ctx.instances.cend(); ++it) {
                if (ctx.reported.contains(it.key()))
                    continue;
                if (!browseInstanceResolved(it->target, it->port,
                                            ctx.addresses.contains(it->target)))
                    continue;
                ctx.reported.insert(it.key());
                onResolved(makeInstance(it.key(), *it, ctx));
            }
        }
    }

    mdns_socket_close(sock);

    QVector<ServiceInstance> results;
    int dropped = 0;
    for (auto it = ctx.instances.cbegin(); it != ctx.instances.cend(); ++it) {
        const QString instanceLabel = stripServiceSuffix(it.key(), ctx.serviceType);
        if (!browseInstanceResolved(it->target, it->port,
                                    ctx.addresses.contains(it->target))) {
            ++dropped;
            MDNS_DBG << "browse dropped unresolved instance="
                               << instanceLabel
                               << "(srv=" << (it->target.isEmpty() ? "no" : "yes")
                               << " addr=" << (ctx.addresses.contains(it->target) ? "yes" : "no") << ")";
            continue;
        }
        results.append(makeInstance(it.key(), *it, ctx));
    }

    if (stats) {
        stats->instancesSeen = static_cast<int>(ctx.instances.size());
        stats->resolved = static_cast<int>(results.size());
        stats->dropped = dropped;
        stats->elapsedMs = deadline.elapsed();
        if (sendCount > 0 && sendOk == 0)
            stats->error = QStringLiteral("every multicast query send failed");
    }

    if (sendCount > 0 && sendOk == 0)
        MDNS_WARN << "all" << sendCount
                             << "browse query sends FAILED for" << serviceType
                             << "— transport problem, not necessarily an absent responder";

    return results;
}

}  // namespace MdnsResolver

#endif  // !Q_OS_IOS

#ifdef Q_OS_DARWIN

// Apple: browse through the system Bonjour API (mDNSResponder). A raw socket on
// iOS needs an entitlement (see the header); the daemon already holds the
// multicast privilege, so the app just declares the service type in
// NSBonjourServices.

#include <QDeadlineTimer>
#include <QDebug>
#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QPair>
#include <QSet>

#include <dns_sd.h>
#include <arpa/inet.h>

#include <cerrno>

namespace {

// One in-flight browse. All the DNSServiceRefs share a single connection so
// there is exactly one fd to wait on.
struct AppleBrowseContext {
    DNSServiceRef connection = nullptr;
    QVector<DNSServiceRef> children;   // browse + per-instance resolve/addr refs

    // Instance name -> partial data, mirroring the non-Apple path's join.
    struct Pending {
        QString instanceName;
        QString hostname;
        quint16 port = 0;
        QMap<QString, QString> txt;
        bool haveResolve = false;
        QString address;
    };
    QHash<QString, Pending> pending;
    QSet<QString> reported;
    // Per-callback contexts handed to the C API. The daemon calls back into
    // them until teardown, so they are owned here and freed then. LeakSanitizer
    // is Linux-only and this block Apple-only, so nothing would catch a leak.
    QVector<QPair<AppleBrowseContext*, QString>*> callbackContexts;
    QVector<MdnsResolver::ServiceInstance> results;
    std::function<void(const MdnsResolver::ServiceInstance&)> onResolved;
    int addsSeen = 0;
    int removesSeen = 0;
    bool permissionDenied = false;
};

// Permission denial arrives SYNCHRONOUSLY from DNSServiceBrowse() as
// kDNSServiceErr_NoAuth (-65555), not via the browse callback (observed on
// macOS 2026-07-28).
QString describeBrowseError(DNSServiceErrorType err)
{
    switch (err) {
        case kDNSServiceErr_NoAuth:
        case kDNSServiceErr_PolicyDenied:
            // TWO causes, identical error: the user denying Local Network
            // access, or this service type missing from NSBonjourServices.
            // Name both, or a missing plist entry sends the user to System
            // Settings to fix something that is not broken.
            return QString("browse refused (err %1) — either Local Network access is "
                           "denied for this app (System Settings > Privacy & Security > "
                           "Local Network), or the service type is not listed in "
                           "NSBonjourServices in the app's Info.plist")
                       .arg(err);
        case kDNSServiceErr_Firewall:
            return QString("blocked by firewall (err %1)").arg(err);
        default:
            return QString("DNSServiceBrowse failed (err %1)").arg(err);
    }
}

void appleEmitIfComplete(AppleBrowseContext* ctx, const QString& key)
{
    auto it = ctx->pending.find(key);
    if (it == ctx->pending.end())
        return;
    // Resolve-before-display, exactly as on the non-Apple path: an instance is
    // only real once it has BOTH the SRV data and an address.
    if (!it->haveResolve || it->address.isEmpty() || it->port == 0)
        return;
    if (ctx->reported.contains(key))
        return;
    ctx->reported.insert(key);

    MdnsResolver::ServiceInstance si;
    si.instanceName = it->instanceName;
    si.hostname = it->hostname;
    si.address = it->address;
    si.port = it->port;
    si.txt = it->txt;
    ctx->results.append(si);
    if (ctx->onResolved)
        ctx->onResolved(si);
}

void DNSSD_API appleAddrReply(DNSServiceRef, DNSServiceFlags,
                              uint32_t, DNSServiceErrorType errorCode,
                              const char* /*hostname*/, const struct sockaddr* address,
                              uint32_t, void* context)
{
    auto* pair = static_cast<QPair<AppleBrowseContext*, QString>*>(context);
    if (errorCode != kDNSServiceErr_NoError || !address)
        return;
    if (address->sa_family != AF_INET)
        return;  // IPv4 only, matching the rest of the WiFi-scale path

    char buf[INET_ADDRSTRLEN] = {0};
    const auto* in = reinterpret_cast<const struct sockaddr_in*>(address);
    if (!inet_ntop(AF_INET, &in->sin_addr, buf, sizeof(buf)))
        return;

    AppleBrowseContext* ctx = pair->first;
    auto it = ctx->pending.find(pair->second);
    if (it == ctx->pending.end())
        return;
    it->address = QString::fromLatin1(buf);
    appleEmitIfComplete(ctx, pair->second);
}

void DNSSD_API appleResolveReply(DNSServiceRef, DNSServiceFlags,
                                 uint32_t interfaceIndex, DNSServiceErrorType errorCode,
                                 const char* /*fullname*/, const char* hosttarget,
                                 uint16_t port, uint16_t txtLen,
                                 const unsigned char* txtRecord, void* context)
{
    auto* pair = static_cast<QPair<AppleBrowseContext*, QString>*>(context);
    if (errorCode != kDNSServiceErr_NoError)
        return;

    AppleBrowseContext* ctx = pair->first;
    auto it = ctx->pending.find(pair->second);
    if (it == ctx->pending.end())
        return;

    QString host = QString::fromUtf8(hosttarget);
    if (host.endsWith(QLatin1Char('.')))
        host.chop(1);
    it->hostname = host;
    it->port = ntohs(port);
    it->haveResolve = true;

    // TXT: every key optional, keys lowercased — a scale on fw 3.1.12 publishes
    // no "name" key at all.
    const uint16_t count = TXTRecordGetCount(txtLen, txtRecord);
    for (uint16_t i = 0; i < count; ++i) {
        char key[256] = {0};
        uint8_t valueLen = 0;
        const void* valuePtr = nullptr;
        if (TXTRecordGetItemAtIndex(txtLen, txtRecord, i, sizeof(key), key,
                                    &valueLen, &valuePtr) != kDNSServiceErr_NoError)
            continue;
        const QString k = QString::fromUtf8(key).toLower();
        const QString v = valuePtr
            ? QString::fromUtf8(static_cast<const char*>(valuePtr), valueLen)
            : QString();
        if (!k.isEmpty())
            it->txt.insert(k, v);
    }

    DNSServiceRef addrRef = ctx->connection;
    auto* addrCtx = new QPair<AppleBrowseContext*, QString>(ctx, pair->second);
    ctx->callbackContexts.append(addrCtx);  // freed at browse teardown
    if (DNSServiceGetAddrInfo(&addrRef, kDNSServiceFlagsShareConnection,
                              interfaceIndex, kDNSServiceProtocol_IPv4,
                              hosttarget, appleAddrReply, addrCtx)
            == kDNSServiceErr_NoError) {
        ctx->children.append(addrRef);
    }
}

void DNSSD_API appleBrowseReply(DNSServiceRef, DNSServiceFlags flags,
                                uint32_t interfaceIndex, DNSServiceErrorType errorCode,
                                const char* serviceName, const char* regtype,
                                const char* replyDomain, void* context)
{
    auto* ctx = static_cast<AppleBrowseContext*>(context);
    if (errorCode != kDNSServiceErr_NoError) {
        if (errorCode == kDNSServiceErr_PolicyDenied
                || errorCode == kDNSServiceErr_NoAuth) {
            // Local Network permission refused — the list looks identical to
            // "nothing answered". A backstop: denial usually arrives
            // synchronously from DNSServiceBrowse() (see describeBrowseError).
            ctx->permissionDenied = true;
        }
        return;
    }

    const QString key = QString::fromUtf8(serviceName);

    if (!(flags & kDNSServiceFlagsAdd)) {
        // A withdrawal. Logged, never applied: within a scan cycle the list is
        // add-only, so a row the user has already seen is not retracted under
        // their finger. The next scan rebuilds from scratch.
        ctx->removesSeen++;
        MDNS_DBG << "browse withdrawal (not applied mid-scan) instance="
                           << key;
        return;
    }

    ctx->addsSeen++;
    if (!ctx->pending.contains(key)) {
        AppleBrowseContext::Pending p;
        p.instanceName = key;
        ctx->pending.insert(key, p);
    }

    DNSServiceRef resolveRef = ctx->connection;
    auto* resolveCtx = new QPair<AppleBrowseContext*, QString>(ctx, key);
    ctx->callbackContexts.append(resolveCtx);  // freed at browse teardown
    if (DNSServiceResolve(&resolveRef, kDNSServiceFlagsShareConnection,
                          interfaceIndex, serviceName, regtype, replyDomain,
                          appleResolveReply, resolveCtx) == kDNSServiceErr_NoError) {
        ctx->children.append(resolveRef);
    }
}

}  // namespace

namespace MdnsResolver {

QVector<ServiceInstance> browseServiceBonjour(const QString& serviceType, int timeoutMs,
                                              const std::function<void(const ServiceInstance&)>& onResolved,
                                              BrowseStats* stats,
                                              const std::atomic<bool>* cancel)
{
    QElapsedTimer elapsed;
    elapsed.start();
    if (stats) stats->backend = QStringLiteral("bonjour");
    // DNSServiceBrowse wants the regtype and domain separately, but our callers
    // pass one fully-qualified string ("_decentscale._tcp.local").
    QString regtype = serviceType;
    QString domain = QStringLiteral("local.");
    if (regtype.endsWith(QStringLiteral(".local")))
        regtype.chop(QStringLiteral(".local").size());
    else if (regtype.endsWith(QStringLiteral(".local.")))
        regtype.chop(QStringLiteral(".local.").size());

    AppleBrowseContext ctx;
    ctx.onResolved = onResolved;

    DNSServiceErrorType err = DNSServiceCreateConnection(&ctx.connection);
    if (err != kDNSServiceErr_NoError) {
        MDNS_WARN << "DNSServiceCreateConnection failed err=" << err;
        if (stats) stats->error = QString("DNSServiceCreateConnection failed (err %1)").arg(err);
        return {};
    }

    DNSServiceRef browseRef = ctx.connection;
    err = DNSServiceBrowse(&browseRef, kDNSServiceFlagsShareConnection,
                           kDNSServiceInterfaceIndexAny,
                           regtype.toUtf8().constData(), domain.toUtf8().constData(),
                           appleBrowseReply, &ctx);
    if (err != kDNSServiceErr_NoError) {
        MDNS_WARN << "DNSServiceBrowse failed err=" << err;
        if (stats) stats->error = describeBrowseError(err);
        DNSServiceRefDeallocate(ctx.connection);
        return {};
    }
    ctx.children.append(browseRef);

    // How often the loop below re-reads `cancel`. Unlike the mjansson path this
    // backend has nothing to retransmit — mDNSResponder owns the queries — so
    // the slice exists purely for cancellation latency.
    constexpr qint64 kCancelPollMs = 250;

    const int fd = DNSServiceRefSockFD(ctx.connection);
    if (fd < 0) {
        // Warn as well as record: with a null `stats` this would otherwise
        // return an empty result set with no diagnostic anywhere.
        MDNS_WARN << "DNSServiceRefSockFD returned no usable socket";
        if (stats)
            stats->error = QStringLiteral("DNSServiceRefSockFD returned no usable socket");
    }
    // A no-op on Apple (the empty stub); kept so the site does not read as an
    // oversight if a non-Apple Bonjour backend ever exists.
    reportFdPressureIfHigh(fd, "Bonjour browse connection");
    QDeadlineTimer deadline(timeoutMs);

    // Stay subscribed for the whole window rather than taking an early snapshot.
    // The daemon's first replies are its cache — stale instances included — and
    // its own pruning of those arrives seconds later.
    while (!deadline.hasExpired() && fd >= 0) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            break;   // scan ended or app quitting — do not hold the pool thread
        if (ctx.permissionDenied)
            break;   // answer already known; waiting out the deadline only
                     // delays the user seeing the diagnostic
        const qint64 remaining = deadline.remainingTime();
        if (remaining <= 0) break;

        // Wait in slices: `cancel` is only read at the top of this loop, and on
        // a quiet LAN nothing wakes the wait, so a cancelled browse would stay
        // parked for up to 15 s holding the QThreadPool thread that
        // ~QCoreApplication's unconditional waitForDone() blocks on.
        const qint64 slice = qMin<qint64>(remaining, kCancelPollMs);

        const int ret = waitReadable(fd, static_cast<int>(slice));
        if (ret < 0) {
            if (errno == EINTR) continue;
            MDNS_WARN << "browse wait failed errno=" << errno;
            if (stats && stats->error.isEmpty())
                stats->error = QString("wait on socket failed (errno %1) — browse aborted early").arg(errno);
            break;
        }
        if (ret == 0) continue;
        const DNSServiceErrorType procErr = DNSServiceProcessResult(ctx.connection);
        if (procErr != kDNSServiceErr_NoError) {
            // The mDNSResponder connection died mid-browse (daemon restart,
            // kDNSServiceErr_ServiceNotRunning). Anything collected so far is
            // still returned, but the caller must know the browse was cut short
            // rather than simply finding nothing more.
            MDNS_WARN << "DNSServiceProcessResult failed err=" << procErr;
            if (stats && stats->error.isEmpty())
                stats->error = QString("mDNSResponder connection failed mid-browse (err %1)").arg(procErr);
            break;
        }
    }

    // Deallocating the shared connection tears down every child ref with it.
    // Only after that is it safe to free the callback contexts — the daemon can
    // still call back until the connection is gone.
    DNSServiceRefDeallocate(ctx.connection);
    qDeleteAll(ctx.callbackContexts);
    ctx.callbackContexts.clear();

    const qsizetype dropped = ctx.pending.size() - ctx.results.size();
    if (stats) {
        stats->instancesSeen = static_cast<int>(ctx.pending.size());
        stats->resolved = static_cast<int>(ctx.results.size());
        stats->dropped = static_cast<int>(dropped);
        stats->withdrawals = ctx.removesSeen;
        stats->elapsedMs = elapsed.elapsed();
        if (ctx.permissionDenied && stats->error.isEmpty()) {
            stats->error = describeBrowseError(kDNSServiceErr_NoAuth);
        }
    }

    if (ctx.permissionDenied) {
        MDNS_WARN
            << "Local Network permission DENIED — the browse could not run."
            << "This is not an empty network; the user must grant Local Network access.";
    }

    return ctx.results;
}

}  // namespace MdnsResolver

#endif  // Q_OS_DARWIN

// ---------------------------------------------------------------------------
// Backend selection
// ---------------------------------------------------------------------------

#include <QDebug>

namespace MdnsResolver {

bool browseInstanceResolved(const QByteArray& srvTarget, quint16 port, bool haveAddress)
{
    return !srvTarget.isEmpty() && port != 0 && haveAddress;
}

#ifdef Q_OS_IOS
// iOS never builds the mjansson path (it would need the multicast entitlement),
// and resolves ".local" through QHostInfo/Bonjour, so this is unreachable —
// present only so the TU links.
QString resolveHostname(const QString& /*hostname*/, int /*timeoutMs*/,
                        ResolveStats* stats, const std::atomic<bool>* /*cancel*/)
{
    if (stats)
        stats->error = QStringLiteral("mDNS A-record path is not compiled on iOS");
    return {};
}
#endif

namespace {
// Atomic because it is written from the main thread (the MCP diagnostic tool)
// and read from the browse worker: a genuine data race, whatever a torn enum
// read's odds.
std::atomic<BrowseBackend> g_backend{BrowseBackend::Auto};

// Resolves to a backend that ACTUALLY EXISTS on this platform. Reporting an
// uncompiled request as if it ran would make a comparison of one backend
// against itself look like a match.
BrowseBackend resolveBackend(BrowseBackend requested)
{
#ifdef Q_OS_DARWIN
  #ifdef Q_OS_IOS
    Q_UNUSED(requested);
    return BrowseBackend::Bonjour;       // mjansson is not compiled on iOS
  #else
    // macOS defaults to MJANSSON, deliberately: see BrowseBackend in the header.
    // Only the BROWSE moves; the hostname resolver stays on QHostInfo (see
    // HostnameResolver).
    if (requested == BrowseBackend::Auto)
        return BrowseBackend::Mjansson;
    return requested;                    // macOS has both
  #endif
#else
    // Bonjour does not exist off Apple, whatever was asked for.
    Q_UNUSED(requested);
    return BrowseBackend::Mjansson;
#endif
}
}  // namespace

void setBrowseBackend(BrowseBackend backend)
{
    g_backend.store(backend, std::memory_order_relaxed);
}

QString activeBrowseBackendName()
{
    return resolveBackend(g_backend.load(std::memory_order_relaxed)) == BrowseBackend::Bonjour
        ? QStringLiteral("bonjour") : QStringLiteral("mjansson");
}

namespace {
// Same race as g_backend: written by the MCP tool on the main thread, read by
// the lookup that WifiScaleDiscovery starts.
std::atomic<HostnameResolver> g_hostnameResolver{HostnameResolver::Auto};

// Same rule as resolveBackend(): report what CAN run here, never what was asked
// for. On iOS mjansson is not compiled, so a request for it is the system
// resolver.
HostnameResolver resolveHostnameResolver(HostnameResolver requested)
{
#ifdef Q_OS_IOS
    Q_UNUSED(requested);
    return HostnameResolver::System;
#else
    if (requested != HostnameResolver::Auto)
        return requested;
  #ifdef Q_OS_ANDROID
    // Android's getaddrinfo returns NXDOMAIN for ".local", so the direct query
    // is not a diagnostic option there — it is the only thing that works.
    return HostnameResolver::Mjansson;
  #else
    return HostnameResolver::System;
  #endif
#endif
}
}  // namespace

void setQueryPort(QueryPort port)
{
    g_queryPort.store(port, std::memory_order_relaxed);
}

QueryPort queryPort() { return g_queryPort.load(std::memory_order_relaxed); }

bool queryPortUsesMdnsPort()
{
    switch (g_queryPort.load(std::memory_order_relaxed)) {
        case QueryPort::Mdns:      return true;
        case QueryPort::Ephemeral: return false;
        case QueryPort::Auto:      break;
    }
    // See QueryPort in mdnsresolver.h for the measurement behind the Android exclusion.
#ifdef Q_OS_ANDROID
    return false;
#else
    return true;
#endif
}

QString queryPortName()
{
    // The REQUEST, unlike the two backend selectors, which report what ran. What
    // ran is the bound port, reported per call in ResolveStats/BrowseStats and
    // able to differ between two calls under one policy if a bind fails once.
    switch (g_queryPort.load(std::memory_order_relaxed)) {
        case QueryPort::Mdns:      return QStringLiteral("mdns");
        case QueryPort::Ephemeral: return QStringLiteral("ephemeral");
        case QueryPort::Auto:      break;
    }
    return QStringLiteral("auto");
}

void setHostnameResolver(HostnameResolver resolver)
{
    g_hostnameResolver.store(resolver, std::memory_order_relaxed);
}

QString activeHostnameResolverName()
{
    return useDirectHostnameResolver() ? QStringLiteral("mjansson")
                                       : QStringLiteral("system");
}

bool useDirectHostnameResolver()
{
    return resolveHostnameResolver(g_hostnameResolver.load(std::memory_order_relaxed))
        == HostnameResolver::Mjansson;
}

QVector<ServiceInstance> browseService(const QString& serviceType, int timeoutMs,
                                       const std::function<void(const ServiceInstance&)>& onResolved,
                                       BrowseStats* stats,
                                       const std::atomic<bool>* cancel)
{
    // Fresh stats per call: callers may reuse one object, and silently merging
    // two browses' counters would be worse than not reporting them at all.
    if (stats) *stats = BrowseStats{};

    const BrowseBackend backend = resolveBackend(g_backend.load(std::memory_order_relaxed));

    if (backend == BrowseBackend::Bonjour) {
#ifdef Q_OS_DARWIN
        return browseServiceBonjour(serviceType, timeoutMs, onResolved, stats, cancel);
#endif
    }

#ifndef Q_OS_IOS
    return browseServiceMjansson(serviceType, timeoutMs, onResolved, stats, cancel);
#else
    // Unreachable: iOS always resolves to Bonjour above.
    MDNS_WARN << "no browse backend available";
    return {};
#endif
}

}  // namespace MdnsResolver
