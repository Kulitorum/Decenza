#pragma once

#include <QString>

/**
 * Android's Wi-Fi `WifiManager.MulticastLock`, reference-counted across every
 * part of the app that needs to RECEIVE multicast.
 *
 * The Wi-Fi driver drops multicast and broadcast frames that are not addressed
 * to this device unless such a lock is held. That filter is invisible: the
 * socket opens, the group join succeeds, queries go out normally, and nothing
 * ever arrives. A no-op on every other platform.
 *
 * Shared rather than per-feature because nothing holds one app-wide: ShotServer
 * holds a Holder only while it runs, and `shotServer/enabled` defaults to
 * false. Each multicast reader takes its own — see MdnsResolver.
 *
 * Necessary but NOT sufficient for a 5353 query socket on Android: with the
 * lock held, 5353 still receives zero records from any host (see
 * MdnsResolver::QueryPort). Treating the lock as that fix is what briefly broke
 * every ".local" lookup on Android.
 *
 * COST. The lock disables a hardware filter, so the CPU wakes for multicast
 * traffic addressed to the whole LAN. Hence a Holder lives for one browse or
 * one lookup, and the underlying lock is released when the last Holder goes
 * away.
 *
 * Safe from any thread — the mDNS workers that use it are not the main thread.
 */
namespace MulticastLock {

/**
 * Holds the lock for its lifetime. Nesting and overlap are expected: several
 * browses and lookups run concurrently, and the underlying Android lock is
 * taken on the first Holder and released with the last.
 *
 * Construction never throws and never blocks on anything but the internal
 * mutex. If the lock cannot be taken — no context, no WifiManager — that is
 * logged once and the Holder is inert, because a discovery that runs without
 * the lock is still better than one that does not run.
 */
class Holder {
public:
    Holder();
    ~Holder();
    Holder(const Holder&) = delete;
    Holder& operator=(const Holder&) = delete;
    Holder(Holder&&) = delete;
    Holder& operator=(Holder&&) = delete;
};

/** Always false off Android. */
bool isHeld();

#ifdef DECENZA_TESTING
int holderCount();
#endif

}  // namespace MulticastLock
