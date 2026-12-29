#pragma once

#include <QLatin1StringView>
#include <QString>

// Local product-page fetch failures that the selected AI provider may still read
// with its own server-side web fetch: a script-rendered page that came back
// empty, or a site that refused the device (HTTP 403/429, a bot or rate block —
// the provider fetches from another address). A bad URL or a site that is down
// would fail there too, so those never spend a provider call.
namespace PageFetchFailure {
inline constexpr QLatin1StringView kEmptyPage{"emptyPage"};
inline constexpr QLatin1StringView kBlocked{"blocked"};
// A delisted page whose archived copy could not be looked up: the archive did
// not answer, even after retries. Worth trying again later.
inline constexpr QLatin1StringView kArchiveUnavailable{"archiveUnavailable"};
inline constexpr QLatin1StringView kArchiveEmpty{"archiveEmpty"};

inline bool providerFetchMayRead(const QString& code)
{
    return code == kEmptyPage || code == kBlocked;
}

inline bool isBlockedStatus(int httpStatus)
{
    return httpStatus == 403 || httpStatus == 429;
}
} // namespace PageFetchFailure
