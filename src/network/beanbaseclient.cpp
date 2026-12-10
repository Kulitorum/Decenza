#include "beanbaseclient.h"
#include "beanbase_blob.h"
#include "core/beanbaselogging.h"
#include "core/pagefetchfailure.h"
#include "core/photoscaling.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaEnum>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkInformation>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

namespace {
// Visualizer's official canonical search API (open-source: miharekar/visualizer,
// Api::CanonicalCoffeeBagsController — unauthenticated, substring + multi-word
// matching, documented in openapi.yaml). The search response carries the
// canonical UUID we store locally AND send on shot PATCH, plus the full
// descriptive block, so one request is enough.
constexpr auto kVisualizerBaseUrl = "https://visualizer.coffee";

// Canonical search: type-ahead cadence. The endpoint is rate-limited
// (50 req/min per IP); debounce + session cache keep a single user well under it.
constexpr int kCanonicalDebounceMs = 350;

// Stalled-connection guard on every request (matches shotserver/aiprovider).
// Surfaces as TimeoutError (Qt 6.12 qnetworkreplyhttpimpl.cpp:2143), where our
// own abort() is OperationCanceledError.
constexpr int kTransferTimeoutMs = 15000;

// The availability API gives up after 5 s by default and answers an empty
// envelope with an `error`; its `timeout` parameter raises that. Measured
// 2026-12-10: a page that timed out twice at the default returned a capture at
// timeout=30. Our own wait stays longer than the archive's, so it answers first.
constexpr int kArchiveLookupTimeoutSec = 20;
constexpr int kArchiveLookupTransferTimeoutMs = (kArchiveLookupTimeoutSec + 5) * 1000;
// Asks after the first that did not answer. A second query is usually fast:
// 3.2 s, then 0.2 s, for the same page in one test.
constexpr int kArchiveLookupRetries = 2;
constexpr qsizetype kMaxCanonicalSearchResponseBytes = 2 * 1024 * 1024;
constexpr qsizetype kMaxArchiveAnswerBytes = 256 * 1024;
// Text extraction runs regex passes on the main thread, so the page is cut
// short; the photo search also reads schema.org data, which sits anywhere.
constexpr qsizetype kMaxPageTextBytes = 512 * 1024;
constexpr qsizetype kMaxProductPageBytes = 4 * 1024 * 1024;

// Visualizer API column -> our blob key (the vocabulary downstream consumers —
// popup, advisor block, uploads — expect). Empty/null values are dropped by the
// caller. elevation is a single display string here.
constexpr struct { const char* apiKey; const char* blobKey; } kAttrMap[] = {
    {"roast_level", "degree"},
    {"country", "origin"},
    {"region", "region"},
    {"farmer", "producer"},
    {"variety", "variety"},
    {"processing", "process"},
    {"harvest_time", "harvest"},
    {"tasting_notes", "tastingNotes"},
    {"elevation", "elevation"},
    // The roaster's product page. Consumers: the details popup's open-page
    // button and ensureBagImage's photo resolution.
    {"url", "link"},
};

// Internet Archive availability API. Asked only about a URL already proven
// dead, and answers the one question that matters — is there a good capture,
// and where. The CDX server returns the whole capture history and would need
// paging and filtering to say the same thing.
constexpr auto kArchiveBaseUrl = "https://archive.org";

// Result-ordering probes run in parallel but not unboundedly: a broad search
// must not open a socket per row on a tablet.
constexpr int kMaxLinkProbesInFlight = 4;

// Bag image cache limits: a product photo is typically 100 KB–2 MB; the cap
// keeps the whole cache a bounded, evictable convenience.
constexpr qint64 kBagImageMaxBytes = BeanImageKey::MaxPhotoBytes;
constexpr qint64 kBagImageCacheCapBytes = 30 * 1024 * 1024;

// A reply's body, read as it arrives and cut off at a cap. The transfer
// timeout bounds silence, not bytes, and Qt buffers a body whether or not it
// is read, so without this a large or endless response grows in memory.
struct CappedBody {
    QByteArray bytes;        // at most the cap
    bool truncated = false;  // the transfer was aborted at the cap

    // abort() leaves OperationCanceledError on a reply whose answer was fine,
    // so a cut-short transfer is judged by its HTTP status.
    bool succeeded(const QNetworkReply* reply) const {
        if (!truncated)
            return reply->error() == QNetworkReply::NoError;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        return status >= 200 && status < 300;
    }
};

// Call before connecting the caller's own finished handler: slots run in
// connection order, and the last bytes are taken here. A cap of 0 is for a
// request whose answer is its status alone.
std::shared_ptr<CappedBody> readCapped(QNetworkReply* reply, qint64 maxBytes) {
    auto body = std::make_shared<CappedBody>();
    const auto take = [reply, body, maxBytes]() {
        if (body->truncated || !reply->isOpen())
            return;
        body->bytes.append(reply->read(maxBytes + 1 - body->bytes.size()));
        if (body->bytes.size() <= maxBytes)
            return;
        body->bytes.truncate(qsizetype(maxBytes));
        body->truncated = true;
        reply->abort();  // emits finished() before returning
    };
    QObject::connect(reply, &QIODevice::readyRead, reply, take);
    QObject::connect(reply, &QNetworkReply::finished, reply, take);
    return body;
}

QNetworkRequest canonicalSearchRequest(const QString& visualizerBaseUrl, const QString& query) {
    QUrl url(QStringLiteral("%1/api/canonical_coffee_bags").arg(visualizerBaseUrl));
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("q"), query);
    url.setQuery(urlQuery);
    QNetworkRequest request{url};
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(kTransferTimeoutMs);
    return request;
}

// The only URLs this client sends a request to. Private and loopback hosts
// pass on purpose: some users self-host what a bag's link points at.
bool isHttpUrl(const QUrl& url) {
    return url.isValid() && !url.host().isEmpty()
        && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
}
}  // namespace

BeanBaseClient::BeanBaseClient(QNetworkAccessManager* networkManager,
                               Settings* settings, QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
    , m_visualizerBaseUrl(QString::fromLatin1(kVisualizerBaseUrl))
    , m_archiveBaseUrl(QString::fromLatin1(kArchiveBaseUrl))
{
    // settings retained in the signature for call-site stability; the canonical
    // (Visualizer) path is keyless, so no Settings access is needed here.
    Q_UNUSED(settings);

    m_canonicalDebounceTimer.setSingleShot(true);
    m_canonicalDebounceTimer.setInterval(kCanonicalDebounceMs);
    connect(&m_canonicalDebounceTimer, &QTimer::timeout, this, [this]() {
        // Copy before clearing: doSendCanonicalSearch takes a const ref, and
        // passing the member directly would alias the string we clear.
        const QString q = m_pendingCanonicalQuery;
        m_pendingCanonicalQuery.clear();
        if (!q.isEmpty())
            doSendCanonicalSearch(q);
    });
}

// Each handler is bound to this client and stops running if the client is
// deleted first (a cancelled per-search client on a shared manager), which
// left the reply on the manager for good.
QNetworkReply* BeanBaseClient::deleteWhenFinished(QNetworkReply* reply) {
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return reply;
}

void BeanBaseClient::search(const QString& query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;

    const QString normalized = trimmed.toLower();
    const auto cached = m_canonicalCache.constFind(normalized);
    if (cached != m_canonicalCache.constEnd()) {
        emit searchResults(trimmed, cached.value());
        return;
    }

    // Latest-wins: tell the displaced query's consumer it will never get an
    // answer, so nothing waits forever.
    if (!m_pendingCanonicalQuery.isEmpty()
        && m_pendingCanonicalQuery.compare(trimmed, Qt::CaseInsensitive) != 0)
        emit searchFailed(m_pendingCanonicalQuery, QStringLiteral("superseded"));
    m_pendingCanonicalQuery = trimmed;
    m_canonicalDebounceTimer.start();
}

void BeanBaseClient::doSendCanonicalSearch(const QString& query) {
    if (!m_networkManager) {
        emit searchFailed(query, QStringLiteral("network"));
        return;
    }
    if (m_activeCanonicalReply) {
        // Already being asked: its answer reaches every listener. Superseding
        // it would fail both callers and send the same request again.
        if (m_activeCanonicalQuery.compare(query, Qt::CaseInsensitive) == 0)
            return;
        // Supersede the in-flight request. abort() emits finished() SYNCHRONOUSLY
        // (same-thread direct connection), so detach the pointer FIRST: the
        // handler then sees wasActive == false and stays silent, leaving this the
        // single terminal signal ("superseded") for the displaced query. Aborting
        // before clearing would let the handler also emit a spurious "network".
        QNetworkReply* superseded = m_activeCanonicalReply;
        m_activeCanonicalReply.clear();
        emit searchFailed(m_activeCanonicalQuery, QStringLiteral("superseded"));
        superseded->abort();
    }

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(canonicalSearchRequest(m_visualizerBaseUrl, query)));
    m_activeCanonicalReply = reply;
    m_activeCanonicalQuery = query;
    const auto body = readCapped(reply, kMaxCanonicalSearchResponseBytes);
    connect(reply, &QNetworkReply::finished, this, [this, reply, query, body]() {
            const bool wasActive = m_activeCanonicalReply == reply;
            if (wasActive)
                m_activeCanonicalReply.clear();
            if (body->truncated) {
                if (wasActive)
                    emit searchFailed(query, QStringLiteral("responseTooLarge"));
                return;
            }
            if (reply->error() == QNetworkReply::OperationCanceledError) {
                // Our own supersede-abort already emitted. An abort that was
                // not ours has not. (A transfer timeout is TimeoutError and is
                // reported below.)
                if (wasActive)
                    emit searchFailed(query, QStringLiteral("network"));
                return;
            }

            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::NoError && status == 200) {
                bool parsedOk = false;
                const QVariantList entries = parseCanonicalCoffeeBags(body->bytes, &parsedOk);
                if (!parsedOk) {
                    // 200 with a non-JSON body — the API contract drifted, not a
                    // missing bean. Surface as parse so the bar's copy stays honest.
                    emit searchFailed(query, QStringLiteral("parse"));
                    return;
                }
                m_canonicalCache.insert(query.toLower(), entries);
                emit searchResults(query, entries);
            } else {
                // Non-200 (incl. HTTP 429 rate limit) — a reach failure, not an empty
                // result; the bar must not render "No matches".
                emit searchFailed(query, QStringLiteral("network"));
            }
    });
}

void BeanBaseClient::fetchCanonicalDetails(const QVariantMap& entry) {
    const QString canonicalId = entry.value(QStringLiteral("id")).toString();
    if (canonicalId.isEmpty())
        return;

    // The /api search already carried every descriptive field on the entry, so
    // enrichment is a local re-emit with no network round-trip.
    // canonicalRoasterId rides along only when there is descriptive data.
    QVariantMap attrs;
    for (const auto& m : kAttrMap) {
        if (qstrcmp(m.blobKey, "link") == 0)
            continue;  // the product page is not a descriptive attribute
        const QString v = entry.value(QLatin1String(m.blobKey)).toString();
        if (!v.isEmpty())
            attrs.insert(QLatin1String(m.blobKey), v);
    }
    if (attrs.isEmpty())
        return;  // Nothing to enrich; the MCP gather's grace timer covers it.

    const QString roasterId = entry.value(QStringLiteral("canonicalRoasterId")).toString();
    if (!roasterId.isEmpty())
        attrs.insert(QStringLiteral("canonicalRoasterId"), roasterId);

    // Deferred so the emit stays asynchronous: consumers (the MCP gather, QML
    // Connections) connect canonicalDetails before — or right after — invoking
    // this, and a synchronous emit could fire before a just-after connect.
    QPointer<BeanBaseClient> self(this);
    QMetaObject::invokeMethod(this, [self, canonicalId, attrs]() {
        if (self)
            emit self->canonicalDetails(canonicalId, attrs);
    }, Qt::QueuedConnection);
}

QString BeanBaseClient::imageCacheDir() const {
    if (!m_imageCacheDir.isEmpty())
        return m_imageCacheDir;
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/bagimages");
}

// Photos the user added: app data, never evicted, and looked up before the cache.
QString BeanBaseClient::keptPhotoDir() const {
    if (!m_imageCacheDir.isEmpty())
        return m_imageCacheDir + QStringLiteral("/kept");
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/bagphotos");
}

QString BeanBaseClient::keptPhotoPath(const QString& key) const {
    const QString path = keptPhotoDir() + QLatin1Char('/') + key;
    return QFile::exists(path) ? path : QString();
}

namespace {
// Magic numbers for the formats a roaster's product photo is actually in.
// Enough to tell a picture from the HTML a soft-404 serves; not a decoder.
bool looksLikeImage(const QByteArray& bytes) {
    static const QList<QByteArray> kSignatures{
        QByteArrayLiteral("\x89PNG\r\n\x1a\n"),  // PNG
        QByteArrayLiteral("\xff\xd8\xff"),          // JPEG
        QByteArrayLiteral("GIF87a"), QByteArrayLiteral("GIF89a"),
        QByteArrayLiteral("BM"),                      // BMP
    };
    for (const QByteArray& signature : kSignatures) {
        if (bytes.startsWith(signature))
            return true;
    }
    // WebP is RIFF with WEBP at offset 8 — bare "RIFF" is also WAV and AVI.
    if (bytes.size() >= 12 && bytes.startsWith(QByteArrayLiteral("RIFF"))
        && bytes.mid(8, 4) == QByteArrayLiteral("WEBP"))
        return true;
    // SVG needs an actual <svg element. Accepting a bare "<?xml" prolog let
    // through the XML error bodies S3/GCS-backed CDNs return for a missing
    // object — the very soft-404 shape this check exists to reject.
    const QByteArray head = bytes.left(512).toLower();
    return head.contains(QByteArrayLiteral("<svg"));
}

// The canonical id doubles as the cache filename. Ids are Visualizer UUIDs,
// but the value round-trips through blobs, backups, and device migration —
// refuse anything that isn't a plain filename component so a crafted id can
// never escape the cache directory.
bool isSafeCacheFilename(const QString& id) {
    return !id.isEmpty() && !id.contains(QLatin1Char('/'))
        && !id.contains(QLatin1Char('\\')) && !id.contains(QLatin1String(".."));
}
}  // namespace

QString BeanBaseClient::bagImagePath(const QString& canonicalId) const {
    if (!isSafeCacheFilename(canonicalId))
        return {};
    const QString kept = keptPhotoPath(canonicalId);
    if (!kept.isEmpty())
        return kept;
    const QString path = imageCacheDir() + QLatin1Char('/') + canonicalId;
    return QFile::exists(path) ? path : QString();
}

void BeanBaseClient::ensureBagImage(const QString& canonicalId,
                                    const QString& roastName,
                                    const QString& productUrl) {
    startBagImageResolve(canonicalId, roastName, productUrl, /*force=*/false);
}

void BeanBaseClient::lookupBagImage(const QString& canonicalId) {
    const QString existing = bagImagePath(canonicalId);
    if (!existing.isEmpty())
        emitCachedImage(canonicalId, existing);
}

// Deferred so a consumer that connects right after invoking still hears it
// (same rationale as fetchCanonicalDetails).
void BeanBaseClient::emitCachedImage(const QString& canonicalId, const QString& path) {
    QPointer<BeanBaseClient> self(this);
    QMetaObject::invokeMethod(this, [self, canonicalId, path]() {
        if (self)
            emit self->bagImageReady(canonicalId, path);
    }, Qt::QueuedConnection);
}

void BeanBaseClient::startBagImageResolve(const QString& canonicalId,
                                          const QString& roastName,
                                          const QString& productUrl,
                                          bool force) {
    if (!isSafeCacheFilename(canonicalId)) {
        // A corrupt canonical id, not an expected miss — the caller believes
        // this bag has a photo and will wait forever for a signal that is
        // never coming, so say so rather than bailing mutely.
        BEANBASE_WARN_STDERR("Image", QStringLiteral("Refusing unsafe cache key %1").arg(canonicalId));
        return;
    }

    // A photo the user added wins over the shop's, so not even a refresh fetches one.
    const QString existing = force ? keptPhotoPath(canonicalId) : bagImagePath(canonicalId);
    if (!existing.isEmpty()) {
        emitCachedImage(canonicalId, existing);
        return;
    }

    if (!force && m_imageAttempted.contains(canonicalId))
        return;
    m_imageAttempted.insert(canonicalId);

    if (!productUrl.isEmpty()) {
        fetchProductPage(canonicalId, productUrl);
        return;
    }

    // Manual bags (add-bag-detail-editing) use a "bag-<rowid>" cache key —
    // there is no canonical entry to recover a URL from, so no URL means no
    // image, full stop.
    if (canonicalId.startsWith(QLatin1String("bag-")))
        return;

    // Legacy blob without `link` (captured only since the url→link mapping):
    // recover the product URL first, then continue the image chain from it.
    m_imageAwaitingLink.insert(canonicalId);
    recoverBagLink(canonicalId, roastName);
}

void BeanBaseClient::replaceBagImageFromUrl(const QString& imageKey, const QString& imageUrl) {
    if (!isSafeCacheFilename(imageKey) || imageUrl.trimmed().isEmpty())
        return;
    if (!keptPhotoPath(imageKey).isEmpty())
        return;
    // No cache-hit short-circuit: replacing the entry is the point. The attempt
    // guard is re-armed so a failed download doesn't retry all session.
    m_imageAttempted.insert(imageKey);
    downloadBagImage(imageKey, imageUrl.trimmed());
}

void BeanBaseClient::cacheBagImageFromUrl(const QString& imageKey, const QString& imageUrl) {
    // Stage-2 extraction returned the product photo's URL directly (SPA pages
    // have no og:image for fetchProductPage to find) — download it into the
    // cache under the key, exactly like an og:image hit. Cache hits win; the
    // attempt guard is set so a failed download doesn't retry all session.
    if (!isSafeCacheFilename(imageKey) || imageUrl.trimmed().isEmpty())
        return;
    if (!bagImagePath(imageKey).isEmpty())
        return;
    m_imageAttempted.insert(imageKey);
    downloadBagImage(imageKey, imageUrl.trimmed());
}

void BeanBaseClient::refreshBagImage(const QString& canonicalId,
                                     const QString& roastName,
                                     const QString& productUrl) {
    // The product URL was user-edited (add-bag-detail-editing): the cached
    // pixels and the once-per-session attempt guard both describe the OLD
    // page. Clear the guard and force a re-resolve; downloadBagImage's atomic
    // rename replaces the file only once the new bytes are on disk, so the bag
    // is never photo-less in between and a failed refresh leaves what was
    // already there instead of a permanent placeholder.
    m_imageAttempted.remove(canonicalId);
    startBagImageResolve(canonicalId, roastName, productUrl, /*force=*/true);
}

void BeanBaseClient::recoverBagLink(const QString& canonicalId, const QString& roastName) {
    if (!isSafeCacheFilename(canonicalId)) {
        emit bagLinkRecoveryFinished(canonicalId, {});
        return;
    }
    if (m_linkAttempted.contains(canonicalId)) {
        if (m_linkRecoveryInFlight.contains(canonicalId))
            return;
        emit bagLinkRecoveryFinished(canonicalId, m_recoveredLinkById.value(canonicalId));
        return;
    }
    m_linkAttempted.insert(canonicalId);

    const QString query = roastName.trimmed();
    if (query.isEmpty()) {
        emit bagLinkRecoveryFinished(canonicalId, {});
        return;
    }
    m_linkRecoveryInFlight.insert(canonicalId);

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(canonicalSearchRequest(m_visualizerBaseUrl, query)));
    const auto body = readCapped(reply, kMaxCanonicalSearchResponseBytes);
    connect(reply, &QNetworkReply::finished, this, [this, reply, canonicalId, body]() {
        m_linkRecoveryInFlight.remove(canonicalId);
        if (body->truncated || reply->error() != QNetworkReply::NoError) {
            emit bagLinkRecoveryFinished(canonicalId, {});
            return;
        }
        const QVariantList entries = parseCanonicalCoffeeBags(body->bytes);
        for (const QVariant& v : entries) {
            const QVariantMap entry = v.toMap();
            if (entry.value(QStringLiteral("id")).toString() != canonicalId)
                continue;
            const QString link = entry.value(QStringLiteral("link")).toString();
            if (!link.isEmpty()) {
                if (m_recoveredLinkById.contains(canonicalId)
                    || m_recoveredLinkById.size() < 512)
                    m_recoveredLinkById.insert(canonicalId, link);
                emit bagLinkRecovered(canonicalId, link);
                // Continue a pending image resolution that was waiting on it.
                if (m_imageAwaitingLink.remove(canonicalId))
                    fetchProductPage(canonicalId, link);
            }
            emit bagLinkRecoveryFinished(canonicalId, link);
            return;
        }
        emit bagLinkRecoveryFinished(canonicalId, {});
    });
}

void BeanBaseClient::validateBagLink(const QString& canonicalId, const QString& productUrl) {
    if (!isSafeCacheFilename(canonicalId)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    // Recovery is terminal. Validating a snapshot URL would churn the stored
    // link (the archive redirects to a neighbouring timestamp) and, on a
    // snapshot 404, leave the bag re-probing every session forever.
    if (isArchiveUrl(productUrl)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    const QString guard = linkGuardKey(canonicalId, productUrl);
    if (m_linkValidationInFlight.contains(guard))
        return;
    if (m_linkValidated.contains(guard)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    const QUrl url(productUrl);
    if (!isHttpUrl(url)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    m_linkValidated.insert(guard);
    m_linkValidationInFlight.insert(guard);

    QNetworkRequest request{url};
    request.setTransferTimeout(kTransferTimeoutMs);
    // Follow redirects so we learn the roaster's current canonical URL — a
    // renamed/aliased Shopify handle 301s to the live one.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(request));
    const auto body = readCapped(reply, 0);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, canonicalId, productUrl, guard, body]() {
        m_linkValidationInFlight.remove(guard);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // Confirmed gone → ask the archive before giving up. Only a confirmed
        // no-capture clears the link; an archive fault emits nothing, exactly
        // like a transient roaster failure (timeout, DNS, 5xx — status 0 or
        // ≥500), so a later session retries rather than losing a link to a blip.
        if (status == 404 || status == 410) {
            BEANBASE_INFO_STDERR("Link", QStringLiteral("Stored URL is gone (%1), asking the archive: %2")
                .arg(status).arg(AIOperationLog::safeUrl(productUrl)));
            // The 404 is the proof, so the bag is dead unless the archive can
            // UPGRADE it to a capture. `answered` is deliberately ignored: a
            // silent archive, an empty envelope and a 429 all mean the same
            // thing here — no replacement — and archive.org answers a genuine
            // absence and a bad day with the same empty envelope, so no code
            // could tell them apart. Emitting dead BEFORE asking would be the
            // same rule, but it would flash the bag dead and write the blob
            // twice on the recoverable path.
            queryArchiveSnapshot(canonicalId, productUrl,
                                 [this, canonicalId](const QString& snapshot, bool /*answered*/) {
                                     BEANBASE_INFO_STDERR("Link", snapshot.isEmpty()
                                         ? QStringLiteral("No archived copy - link marked dead")
                                         : QStringLiteral("Archived copy found - link replaced with the capture"));
                                     if (!snapshot.isEmpty())
                                         emit bagLinkArchived(canonicalId, snapshot);
                                     else
                                         emit bagLinkDead(canonicalId);
                                     emit bagLinkValidationFinished(canonicalId);
                                 });
            return;
        }
        if (!body->succeeded(reply)) {
            emit bagLinkValidationFinished(canonicalId);
            return;
        }
        // Resolved (possibly via redirect). Emit even when unchanged so the
        // consumer can mark the bag checked without rewriting; when the final
        // URL differs, the stale alias is normalized to the durable one.
        const QString resolved = reply->url().toString();
        emit bagLinkResolved(canonicalId, resolved.isEmpty() ? productUrl : resolved);
        emit bagLinkValidationFinished(canonicalId);
    });
}

void BeanBaseClient::fetchProductPage(const QString& canonicalId, const QString& productUrl) {
    // A snapshot is fetched in its `id_` form, which serves the ORIGINAL page
    // bytes: no archive toolbar, no URL rewriting, so og:image already names
    // the roaster's own asset instead of an `im_` proxy — the preference for
    // the original falls out of the fetch rather than needing logic here.
    // Measured on one capture: 56 KB against 304 KB for the rewritten form.
    const QString fetchUrl = archiveRawForm(productUrl);
    const QUrl url(fetchUrl);
    if (!isHttpUrl(url))
        return;
    QNetworkRequest request{url};
    request.setTransferTimeout(kTransferTimeoutMs);

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(request));
    const auto body = readCapped(reply, kMaxProductPageBytes);
    connect(reply, &QNetworkReply::finished, this, [this, reply, canonicalId, productUrl, body]() {
        if (!body->succeeded(reply)) {
            // A site refusing this device still has the page: read the photo from a capture.
            // queryArchiveSnapshot asks once per (bag, url) and never about a snapshot.
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (PageFetchFailure::isBlockedStatus(status)) {
                BEANBASE_WARN_STDERR("Image", QStringLiteral("Product page refused: %1")
                    .arg(blockedReplyDetails(reply, body->bytes)));
                queryArchiveSnapshot(canonicalId, productUrl,
                                     [this, canonicalId](const QString& snapshot, bool /*answered*/) {
                                         if (!snapshot.isEmpty())
                                             fetchProductPage(canonicalId, snapshot);
                                     });
            }
            return;
        }
        const QString imageUrl = extractProductImage(body->bytes);
        if (imageUrl.isEmpty())
            return;
        // Roaster asset hosts routinely outlive the product pages that named
        // them — the original is the higher-fidelity, lower-latency source, so
        // it is tried first. Only when it is gone does the archive's own copy
        // of the same asset stand in.
        const QString archivedAsset = archiveAssetForm(productUrl, imageUrl);
        downloadBagImage(canonicalId, imageUrl, archivedAsset);
    });
}

void BeanBaseClient::downloadBagImage(const QString& canonicalId, const QString& imageUrl,
                                     const QString& fallbackImageUrl) {
    const QUrl url(imageUrl);
    if (!isHttpUrl(url))
        return;
    QNetworkRequest request{url};
    request.setTransferTimeout(kTransferTimeoutMs);

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(request));
    const auto body = readCapped(reply, kBagImageMaxBytes);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, canonicalId, fallbackImageUrl, body]() {
        // A photo over the cap is aborted mid-transfer and counts as no photo.
        const QByteArray bytes = reply->error() == QNetworkReply::NoError ? body->bytes
                                                                         : QByteArray();
        // A parked domain or a CDN soft-404 answers 200 with an HTML body. Left
        // unchecked those bytes become the bag's photo, and because the file
        // then EXISTS the resolution never runs again — on disk, across
        // restarts. fetchPageText already checks its content type; this is the
        // path that did not.
        //
        // Either evidence suffices: the header, or the bytes themselves. A CDN
        // that mislabels a real photo (application/octet-stream is common) must
        // not lose the bag its picture. The converse is NOT covered — a server
        // that labels an error page image/jpeg still gets cached — because
        // requiring both would drop legitimate photos from the mislabelling
        // CDNs, which are far commoner than a lying one.
        const QString contentType =
            reply->header(QNetworkRequest::ContentTypeHeader).toString();
        const bool usable = !bytes.isEmpty()
                            && (contentType.startsWith(QLatin1String("image/"))
                                || looksLikeImage(bytes));
        if (!usable) {
            // Every unusable answer, not just a transport error, is what the
            // archived copy exists to rescue.
            if (!fallbackImageUrl.isEmpty()) {
                downloadBagImage(canonicalId, fallbackImageUrl);
                return;
            }
            // An oversized or empty body is an ordinary, expected miss and stays
            // silent like every other. Bytes that arrived fine and simply are
            // not a picture mean the URL points at something else — worth
            // saying, because the bag will show a placeholder forever.
            if (!bytes.isEmpty())
                BEANBASE_WARN_STDERR("Image", QStringLiteral("Refusing unusable image: %1, %2 bytes")
                                                  .arg(contentType).arg(bytes.size()));
            return;
        }

        writeBagImage(canonicalId, bytes);
    });
}

// File write + eviction off the main thread (disk-I/O rule). The write is
// atomic (QSaveFile: temp file, verified write, commit-or-discard) so a
// disk-full or crash mid-write can never leave a truncated file that satisfies
// bagImagePath() and suppresses re-resolution forever. The completion emits
// when a file is present at the path — after a refresh whose download failed
// that is the PREVIOUS photo, which is the intended outcome.
void BeanBaseClient::writeBagImage(const QString& key, const QByteArray& bytes) {
    const QString dir = imageCacheDir();
    const QString path = dir + QLatin1Char('/') + key;
    QPointer<BeanBaseClient> self(this);
    QThread* worker = QThread::create([bytes, dir, path]() { writeBagImageFile(bytes, dir, path, true); });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QThread::finished, this, [self, key]() {
        if (!self)
            return;
        const QString shown = self->bagImagePath(key);
        if (!shown.isEmpty())
            emit self->bagImageReady(key, shown);
    });
    worker->start();
}

bool BeanBaseClient::writeBagImageFile(const QByteArray& bytes, const QString& dir, const QString& path,
                                       bool evict) {
    if (!QDir().mkpath(dir)) {
        BEANBASE_WARN_STDERR("Image", QStringLiteral("Cannot create cache dir %1").arg(dir));
        return false;
    }
    // QSaveFile, not QFile+rename: it commits atomically OVER an
    // existing target. QFile::rename refuses a destination that already
    // exists, which a refresh always has now that the old photo is kept
    // until the new bytes land — so every refresh would "fail" its
    // write and silently keep serving the stale image.
    QSaveFile f(path);
    const bool ok = f.open(QIODevice::WriteOnly)
        && f.write(bytes) == bytes.size()
        && f.commit();
    if (!ok) {
        // A local disk fault (full disk, permissions) — unlike the
        // expected network/og:image misses, this is worth a log line.
        // QSaveFile discards its own temp file on a failed commit.
        BEANBASE_WARN_STDERR("Image", QStringLiteral("Write failed for %1 - %2")
                                          .arg(path, f.errorString()));
        return false;
    }
    if (!evict)
        return true;
    // Keep the cache a cache: evict oldest-written files beyond the
    // cap (Time|Reversed = oldest first), never the one just written.
    // A concurrent worker for another id could evict this file between
    // the emit and the QML load — cosmetic and self-healing (next
    // session re-resolves), so not worth serializing.
    QFileInfoList files = QDir(dir).entryInfoList(QDir::Files, QDir::Time | QDir::Reversed);
    qint64 total = 0;
    for (const QFileInfo& fi : files)
        total += fi.size();
    for (const QFileInfo& fi : files) {
        if (total <= kBagImageCacheCapBytes)
            break;
        if (fi.filePath() == path)
            continue;
        if (!QFile::remove(fi.filePath())) {
            BEANBASE_WARN_STDERR("Image", QStringLiteral("Eviction failed for %1").arg(fi.filePath()));
            continue;  // Don't credit the failed removal against the cap.
        }
        total -= fi.size();
    }
    return true;
}

void BeanBaseClient::storeBagImageFile(const QString& key, const QString& filePath,
                                       std::shared_ptr<void> keepAlive,
                                       std::function<void(const QString&)> done) {
    if (!isSafeCacheFilename(key)) {
        if (done) done(QStringLiteral("invalidRequest"));
        return;
    }
    const QString dir = keptPhotoDir();
    const QString path = dir + QLatin1Char('/') + key;
    auto reason = std::make_shared<QString>();
    QPointer<BeanBaseClient> self(this);
    // Decode, scale and write off the main thread; keepAlive holds the staged upload until then.
    QThread* worker = QThread::create([filePath, dir, path, reason, keepAlive]() {
        const QByteArray bytes = PhotoScaling::scaledForKeeping(
            filePath, BeanImageKey::ImportLongSidePx, BeanImageKey::MaxImportBytes, kBagImageMaxBytes);
        if (bytes.isEmpty())
            *reason = QStringLiteral("invalidImage");
        else if (!writeBagImageFile(bytes, dir, path, false))
            *reason = QStringLiteral("writeFailed");
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QThread::finished, this, [self, key, path, reason, done]() {
        if (!self) return;
        if (reason->isEmpty()) {
            self->m_imageAttempted.insert(key);
            emit self->bagImageReady(key, path);
        }
        if (done) done(*reason);
    });
    worker->start();
}

QString BeanBaseClient::mergeEditorDetails(const QString& blob, const QVariantMap& details,
                                          const QString& roasterName, const QString& coffeeName,
                                          const QString& roastLevel) {
    return BeanBaseBlob::mergeEditorDetails(blob, details, roasterName, coffeeName, roastLevel);
}

QString BeanBaseClient::mergeBeanDetails(const QString& blob, const QVariantMap& edits) {
    return BeanBaseBlob::mergeBeanDetails(blob, edits);
}

QVariantMap BeanBaseClient::applyExtraction(const QString& blob, const QVariantMap& extracted,
                                            const QVariantMap& current) {
    const auto out = BeanBaseBlob::applyExtraction(blob, extracted, current);
    return {{QStringLiteral("blob"), out.blob},
            {QStringLiteral("applied"), out.applied},
            {QStringLiteral("corrections"), out.corrections}};
}

bool BeanBaseClient::linkIsUsable(const QString& blob, const QString& link) {
    return BeanBaseBlob::linkIsUsable(blob, link);
}

QString BeanBaseClient::blobWithLink(const QString& blob, const QString& link) {
    return BeanBaseBlob::blobWithLink(blob, link);
}

QString BeanBaseClient::blobWithLinkVerdict(const QString& blob, const QString& link, bool dead) {
    return BeanBaseBlob::blobWithLinkVerdict(blob, link, dead);
}

QString BeanBaseClient::revertToCanonical(const QString& blob) {
    return BeanBaseBlob::revertToCanonical(blob);
}

bool BeanBaseClient::blobDiffersFromCanonical(const QString& blob) {
    return BeanBaseBlob::differsFromCanonical(blob);
}

void BeanBaseClient::abandonPageOperation(const QString& operationId) {
    if (auto operation = AIOperationLog::find(operationId))
        operation->finish(QStringLiteral("superseded"), QStringLiteral("consumerStoppedWaiting"));
}

QString BeanBaseClient::fetchPageText(const QString& url, qint64 bagId) {
    const auto operation = AIOperationLog::begin(QStringLiteral("bagExtraction"), true, bagId);
    operation->service = AIOperationLog::safeUrl(url);
    operation->stage = QStringLiteral("localFetch");
    // Failure reasons: stable codes ("invalidUrl", "notAWebPage", "emptyPage", "blocked")
    // the QML layer translates; transport failures pass Qt's errorString.
    const QUrl parsed(url);
    if (!isHttpUrl(parsed)) {
        // The http(s)-only gate matters: the URL is user-entered and the text
        // goes to a third-party AI provider — a file:// URL must never be read.
        operation->finish(QStringLiteral("rejected"), QStringLiteral("invalidUrl"));
        QPointer<BeanBaseClient> self(this);
        QMetaObject::invokeMethod(this, [self, url, operation]() {
            if (self)
                emit self->pageTextFailed(url, QStringLiteral("invalidUrl"), operation->id);
        }, Qt::QueuedConnection);
        return operation->id;
    }
    // An archive snapshot is read in its `id_` form: the original page bytes,
    // free of the archive's own toolbar markup, which would otherwise reach the
    // AI as page text. `url` is still what is echoed back on the signals, so
    // the caller matches on the URL it asked for.
    //
    // A URL that is already a snapshot has nowhere further to fall back to, so
    // it asks the archive nothing.
    requestPageText(archiveRawForm(url), url, !isArchiveUrl(url), false, operation);
    return operation->id;
}

// static
QString BeanBaseClient::blockedReplyDetails(QNetworkReply* reply, const QByteArray& body) {
    // Tells a Cloudflare bot check (it scores the device's address or connection)
    // from a shop's rate limit; both answer 429. No remote prose reaches the log
    // (LOGGING.md, AI operation outcomes): headers are reduced to tokens, the body
    // to a yes/no.
    const auto token = [](const QByteArray& value) {
        QString out;
        for (const QChar c : QString::fromLatin1(value.left(40)))
            if (c.isLetterOrNumber() || QStringLiteral("._-/").contains(c))
                out += c;
        return out.isEmpty() ? QStringLiteral("none") : out;
    };
    const QByteArray retryAfter = reply->rawHeader("Retry-After").trimmed();
    bool numeric = false;
    const int retrySec = retryAfter.toInt(&numeric);
    const QByteArray head = body.left(64 * 1024);
    const bool challengePage = head.contains("challenge-platform") || head.contains("cf-chl")
                               || head.contains("cf_chl");
    QString transport = QStringLiteral("unknown");
    if (const auto* info = QNetworkInformation::instance()) {
        if (const char* key = QMetaEnum::fromType<QNetworkInformation::TransportMedium>().valueToKey(
                int(info->transportMedium())))
            transport = QString::fromLatin1(key);
    }
    return QStringLiteral("host=%1 status=%2 server=%3 cloudflare=%4 mitigated=%5 retryAfterSec=%6 "
                          "challengePage=%7 http2=%8 transport=%9")
        .arg(reply->url().host(),
             QString::number(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()),
             token(reply->rawHeader("Server")),
             reply->hasRawHeader("cf-ray") ? QStringLiteral("yes") : QStringLiteral("no"),
             token(reply->rawHeader("cf-mitigated")),
             retryAfter.isEmpty() ? QStringLiteral("none")
                                  : numeric ? QString::number(retrySec) : QStringLiteral("date"),
             challengePage ? QStringLiteral("yes") : QStringLiteral("no"),
             reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool() ? QStringLiteral("yes")
                                                                                : QStringLiteral("no"),
             transport);
}

// static
bool BeanBaseClient::archiveRetryApplies(int httpStatus, bool archiveFallback) {
    // A delisted page (404/410), or one the site refuses this device (403/429):
    // the page exists, so a capture is the best copy the device can read, and it
    // needs no AI provider. A timeout, DNS error or 5xx leaves the page's own
    // error standing: answering a broken connection from a capture would hide it.
    return archiveFallback
        && (httpStatus == 404 || httpStatus == 410 || PageFetchFailure::isBlockedStatus(httpStatus));
}

void BeanBaseClient::failBlockedPage(const QString& reportUrl, const AIOperationLog::Ptr& operation) {
    // Same hand-off as an empty page: a consumer may continue this operation
    // with the provider's own fetch during delivery.
    emit pageTextFailed(reportUrl, QString(PageFetchFailure::kBlocked), operation->id);
    if (!operation->providerInvoked)
        operation->finish(QStringLiteral("failed"), QStringLiteral("pageBlocked_noProviderContinuation"));
}

void BeanBaseClient::requestPageText(const QString& fetchUrl, const QString& reportUrl,
                                     bool archiveFallback, bool originBlocked,
                                     const AIOperationLog::Ptr& operation) {
    QNetworkRequest request{QUrl(fetchUrl)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kTransferTimeoutMs);
    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(request));
    const auto body = readCapped(reply, kMaxPageTextBytes);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, reportUrl, archiveFallback, originBlocked, operation, body]() {
        const bool fetched = body->succeeded(reply);
        operation->network(isArchiveUrl(reply->url().toString()) ? QStringLiteral("archiveReplay")
                                                                : QStringLiteral("localFetch"),
                           reply->url().toString(),
                           reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                           fetched ? int(QNetworkReply::NoError) : int(reply->error()));
        if (!fetched) {
            const QString pageError = reply->errorString();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // A capture of a blocked page that cannot be read still ends as
            // `blocked`, so the provider's own fetch of the page stays on offer.
            const bool blocked = originBlocked || PageFetchFailure::isBlockedStatus(status);
            if (PageFetchFailure::isBlockedStatus(status))
                BEANBASE_WARN_STDERR("Extract", QStringLiteral("Page refused: %1")
                    .arg(blockedReplyDetails(reply, body->bytes)));
            if (archiveRetryApplies(status, archiveFallback)) {
                fetchArchiveAvailability(
                    reportUrl, [this, reportUrl, pageError, blocked, operation](const QString& snapshot, bool answered) {
                        if (!snapshot.isEmpty()) {
                            // reportUrl, not the snapshot: the caller gates
                            // completion on the URL it sent. `false`: a snapshot
                            // that is itself gone ends the line, never a chain.
                            requestPageText(archiveRawForm(snapshot), reportUrl, false, blocked, operation);
                            return;
                        }
                        // No capture of a blocked page: the provider's own fetch may still read it.
                        if (blocked) {
                            failBlockedPage(reportUrl, operation);
                            return;
                        }
                        // No capture: the page's own error. An archive that never
                        // answered, even after retries, may answer later, so the
                        // user is told to try again rather than that it is gone.
                        operation->stage = QStringLiteral("archiveLookup");
                        operation->finish(QStringLiteral("failed"), answered
                            ? QStringLiteral("pageFailed_lookupReturnedNoCapture")
                            : QStringLiteral("pageFailed_lookupUnanswered"));
                        emit pageTextFailed(reportUrl,
                                            answered ? pageError
                                                     : QString(PageFetchFailure::kArchiveUnavailable),
                                            operation->id);
                    }, operation);
                return;
            }
            if (blocked) {
                failBlockedPage(reportUrl, operation);
                return;
            }
            operation->finish(QStringLiteral("failed"), QStringLiteral("pageFetchFailed"));
            emit pageTextFailed(reportUrl, pageError, operation->id);
            return;
        }
        // A PDF/image/zip URL would decode to replacement-character soup that
        // passes the length gate and earns a confident "nothing found on the
        // page" — reject non-text content as a FORMAT failure instead.
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        if (!contentType.isEmpty()
            && !contentType.startsWith(QLatin1String("text/"))
            && !contentType.contains(QLatin1String("html"), Qt::CaseInsensitive)
            && !contentType.contains(QLatin1String("xml"), Qt::CaseInsensitive)) {
            operation->finish(QStringLiteral("failed"), QStringLiteral("notAWebPage"));
            emit pageTextFailed(reportUrl, QStringLiteral("notAWebPage"), operation->id);
            return;
        }
        const QString text = extractPageText(body->bytes);
        // Visualizer treats < 100 chars as "blocked or empty" and falls back
        // to a scraping proxy; we have no proxy, so it is simply a failure.
        if (text.size() < 100) {
            operation->stage = QStringLiteral("pageInterpretation");
            // Existing direct consumers may hand this operation to the provider's
            // URL reader during signal delivery. Only a stopped ladder fails here.
            emit pageTextFailed(reportUrl, QString(PageFetchFailure::kEmptyPage), operation->id);
            if (!operation->providerInvoked)
                operation->finish(QStringLiteral("failed"), QStringLiteral("emptyPage_noProviderContinuation"));
            return;
        }
        operation->stage = QStringLiteral("pageInterpretation");
        emit pageTextReady(reportUrl, text, operation->id);
        if (!operation->providerInvoked)
            operation->finish(QStringLiteral("superseded"), QStringLiteral("noProviderContinuation"));
    });
}

// static
QString BeanBaseClient::extractPageText(const QByteArray& html) {
    QString text = QString::fromUtf8(html);
    // Element bodies that are never prose, then every remaining tag — the
    // same reduction Visualizer's scraper applies before AI extraction.
    static const QRegularExpression kBlockRe(
        QStringLiteral("<(script|style|svg)\\b[^>]*>.*?</\\1\\s*>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression kTagRe(QStringLiteral("<[^>]+>"));
    static const QRegularExpression kSpaceRe(QStringLiteral("\\s+"));
    text.remove(kBlockRe);
    text.replace(kTagRe, QStringLiteral(" "));
    // The handful of entities that actually occur in shop prose.
    text.replace(QLatin1String("&amp;"), QLatin1String("&"));
    text.replace(QLatin1String("&lt;"), QLatin1String("<"));
    text.replace(QLatin1String("&gt;"), QLatin1String(">"));
    text.replace(QLatin1String("&quot;"), QLatin1String("\""));
    text.replace(QLatin1String("&#39;"), QLatin1String("'"));
    text.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
    text = text.replace(kSpaceRe, QStringLiteral(" ")).trimmed();
    // Cap what we hand to the model. 48k (~12k tokens) — the old 20k cap
    // truncated from the WRONG end on menu-heavy Shopify pages: Yunnan
    // Sourcing's product page squishes to 21.7k chars with ~14.8k of nav
    // cruft first, leaving the actual product description at 14.8k–17.5k
    // (verified add-recipe-wizard-tea). The tail past the description is
    // reviews/footer noise, safe to lose.
    constexpr qsizetype kMaxChars = 48000;
    if (text.size() > kMaxChars)
        text.truncate(kMaxChars);
    return text;
}

// A Wayback snapshot URL: scheme://<host>/web/<timestamp>[<modifier>]/<original
// url>. The modifier (id_, im_, if_, cs_, js_ …) selects what the archive
// serves; with none it rewrites the page for browsing.
namespace {
QString g_archiveSnapshotHost = QStringLiteral("web.archive.org");

QRegularExpression archiveSnapshotRe(const QString& host) {
    return QRegularExpression(
        QStringLiteral("^(https?://%1/web/)(\\d{4,14})([a-z]{2}_)?/(.+)$")
            .arg(QRegularExpression::escape(host)),
        QRegularExpression::CaseInsensitiveOption);
}
}  // namespace

QString BeanBaseClient::archiveSnapshotHost() { return g_archiveSnapshotHost; }
void BeanBaseClient::setArchiveSnapshotHost(const QString& host) { g_archiveSnapshotHost = host; }

bool BeanBaseClient::isArchiveUrl(const QString& url, const QString& host) {
    return archiveSnapshotRe(host).match(url.trimmed()).hasMatch();
}

QString BeanBaseClient::archiveRawForm(const QString& snapshotUrl, const QString& host) {
    const auto m = archiveSnapshotRe(host).match(snapshotUrl.trimmed());
    if (!m.hasMatch())
        return snapshotUrl;
    // Already carries a modifier — leave it. Re-applying would produce
    // `…<ts>im_id_/…`, which the archive does not serve.
    if (!m.captured(3).isEmpty())
        return snapshotUrl;
    return m.captured(1) + m.captured(2) + QStringLiteral("id_/") + m.captured(4);
}

QString BeanBaseClient::archiveAssetForm(const QString& snapshotUrl, const QString& assetUrl,
                                        const QString& host) {
    const auto m = archiveSnapshotRe(host).match(snapshotUrl.trimmed());
    if (!m.hasMatch() || assetUrl.trimmed().isEmpty())
        return {};
    // A capture whose og:image was already absolute-to-the-archive needs no
    // wrapping; doing it anyway yields `…im_/https://web.archive.org/…im_/…`.
    if (isArchiveUrl(assetUrl, host))
        return assetUrl.trimmed();
    return m.captured(1) + m.captured(2) + QStringLiteral("im_/") + assetUrl.trimmed();
}

QString BeanBaseClient::parseArchiveSnapshot(const QByteArray& json, bool* ok) {
    auto fault = [ok]() {
        if (ok)
            *ok = false;
        return QString();
    };

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return fault();

    // `archived_snapshots` is the availability API's own envelope, and its
    // presence is what makes this an ANSWER rather than merely some JSON. Well-
    // formedness alone is not enough: an archive error body ({"error": …}), a
    // proxy interstitial, or a renamed envelope in a future API version would
    // all parse. The envelope check is what keeps those out of the hit path;
    // a wrong verdict no longer costs the URL itself, which is retained either
    // way, but it would still hand the bag a snapshot that is not one.
    const QJsonValue snapshots = doc.object().value(QStringLiteral("archived_snapshots"));
    if (!snapshots.isObject())
        return fault();
    // The envelope the archive sends when its own lookup timed out: empty
    // `archived_snapshots` plus an `error`. It is not a "no capture" answer.
    if (doc.object().contains(QStringLiteral("error"))
        && !snapshots.toObject().contains(QStringLiteral("closest")))
        return fault();

    if (ok)
        *ok = true;

    const QJsonObject closest = snapshots.toObject().value(QStringLiteral("closest")).toObject();
    if (!closest.value(QStringLiteral("available")).toBool())
        return {};
    // status is a string in this API ("200"), not a number.
    if (closest.value(QStringLiteral("status")).toString() != QLatin1String("200"))
        return {};

    QString url = closest.value(QStringLiteral("url")).toString().trimmed();
    if (!isArchiveUrl(url)) {
        // The archive has just SAID a good capture exists. Failing our own
        // parse of its URL means this code is out of date, not that the page is
        // unarchived — and reporting a miss here would stamp dead a bag whose
        // capture demonstrably exists.
        BEANBASE_WARN_STDERR("Archive", QStringLiteral("Availability API reported a capture at an unparseable URL %1").arg(AIOperationLog::safeUrl(url)));
        return fault();
    }
    // The API answers in http even for an https capture; the app never stores
    // an http URL it could have stored as https.
    if (url.startsWith(QLatin1String("http://")))
        url.replace(0, 4, QStringLiteral("https"));
    return url;
}

void BeanBaseClient::fetchArchiveAvailability(const QString& productUrl,
                                             std::function<void(const QString&, bool)> done,
                                             const AIOperationLog::Ptr& operation) {
    fetchArchiveAvailabilityAttempt(productUrl, std::move(done), operation, kArchiveLookupRetries);
}

void BeanBaseClient::fetchArchiveAvailabilityAttempt(const QString& productUrl,
                                                    std::function<void(const QString&, bool)> done,
                                                    const AIOperationLog::Ptr& operation,
                                                    int retriesLeft) {
    QUrl url(QStringLiteral("%1/wayback/available").arg(m_archiveBaseUrl));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("url"), productUrl);
    query.addQueryItem(QStringLiteral("timeout"), QString::number(kArchiveLookupTimeoutSec));
    url.setQuery(query);

    QNetworkRequest request{url};
    request.setTransferTimeout(kArchiveLookupTransferTimeoutMs);

    QNetworkReply* reply = deleteWhenFinished(m_networkManager->get(request));
    const auto body = readCapped(reply, kMaxArchiveAnswerBytes);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, productUrl, operation, retriesLeft, body, ownedDone = std::move(done)]() mutable {
        if (operation)
            operation->network(QStringLiteral("archiveLookup"), reply->url().toString(),
                               reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                               int(reply->error()));
        bool answered = false;
        QString snapshot;
        if (reply->error() == QNetworkReply::NoError)
            snapshot = parseArchiveSnapshot(body->bytes, &answered);
        // A fault is never a "no capture" verdict: ask again, at once — but not
        // into a rate limit, which an immediate retry only extends.
        const bool rateLimited =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 429;
        if (!answered && !rateLimited && retriesLeft > 0) {
            fetchArchiveAvailabilityAttempt(productUrl, std::move(ownedDone), operation, retriesLeft - 1);
            return;
        }
        ownedDone(snapshot, answered);
    });
}

void BeanBaseClient::queryArchiveSnapshot(const QString& canonicalId, const QString& productUrl,
                                          std::function<void(const QString&, bool)> done) {
    const QString target = productUrl.trimmed();
    const QUrl parsed(target);
    // Not askable: no answer, and no verdict either — the caller must not read
    // an unasked question as "no capture".
    if (!isSafeCacheFilename(canonicalId) || !isHttpUrl(parsed) || isArchiveUrl(target)
        || m_archiveAttempted.contains(linkGuardKey(canonicalId, target))) {
        done({}, false);
        return;
    }
    m_archiveAttempted.insert(linkGuardKey(canonicalId, target));
    fetchArchiveAvailability(target, std::move(done));
}

void BeanBaseClient::lookupArchivedLink(const QString& canonicalId, const QString& productUrl) {
    queryArchiveSnapshot(canonicalId, productUrl,
                         [this, canonicalId](const QString& snapshot, bool answered) {
                             if (!snapshot.isEmpty())
                                 emit bagLinkArchived(canonicalId, snapshot);
                             emit bagArchiveLookupFinished(canonicalId, snapshot, answered);
                         });
}

// --- Per-URL link state, for ordering search results ---
//
// A HEAD is enough to tell a live product page from a gone one, and costs a
// fraction of the page. Some storefronts answer HEAD with 405/501, so those
// two retry once as a GET rather than being reported as dead.

QString BeanBaseClient::linkState(const QString& url) const {
    const QString key = url.trimmed();
    if (key.isEmpty())
        return QStringLiteral("none");
    if (isArchiveUrl(key))
        return QStringLiteral("archived");
    return m_linkStateByUrl.value(key, QStringLiteral("unknown"));
}

void BeanBaseClient::cancelQueuedLinkProbes() {
    // Queued probes belong to the query that enqueued them. Left in place they
    // drain ahead of the rows the user is now looking at — head-of-line
    // blocking on exactly the data the ordering needs first. In-flight requests
    // are left alone; their answers are still cached and still useful.
    //
    // Every dropped entry still ANSWERS. The queue is shared with the bag
    // editor's suggestion probe, which waits on linkStateResolved before it can
    // offer a page the user has already paid to find; dropping it silently
    // stranded exactly the case this signal's every-probe-answers contract
    // exists to prevent.
    const QStringList dropped = std::exchange(m_linkStateQueued, {});
    for (const QString& url : dropped)
        emit linkStateResolved(url, QStringLiteral("unknown"));
}

void BeanBaseClient::probeLinkState(const QString& url) {
    const QString key = url.trimmed();
    const QUrl parsed(key);
    if (!isHttpUrl(parsed))
        return;
    // A probe already running or queued answers for this call too.
    if (m_linkStateInFlight.contains(key) || m_linkStateQueued.contains(key))
        return;
    // Nothing to send: an archive URL is its own answer, a known state is
    // kept, and an unresolvable URL is asked once. Each still ANSWERS — the
    // suggestion probe waits on the signal, and a caller whose own copy of the
    // states is empty (a web client that just connected) cannot tell that we
    // already know.
    if (isArchiveUrl(key) || m_linkStateByUrl.contains(key)
        || m_linkStateUnresolvable.contains(key)) {
        answerLinkStateLater(key);
        return;
    }

    if (m_linkStateInFlight.size() >= kMaxLinkProbesInFlight) {
        m_linkStateQueued.append(key);
        return;
    }
    startLinkStateProbe(key, /*useGet=*/false);
}

// Deferred so a consumer that connects right after calling probeLinkState()
// still hears the answer.
void BeanBaseClient::answerLinkStateLater(const QString& url) {
    QPointer<BeanBaseClient> self(this);
    QMetaObject::invokeMethod(this, [self, url]() {
        if (self)
            emit self->linkStateResolved(url, self->linkState(url));
    }, Qt::QueuedConnection);
}

void BeanBaseClient::startLinkStateProbe(const QString& url, bool useGet) {
    m_linkStateInFlight.insert(url);

    QNetworkRequest request{QUrl(url)};
    request.setTransferTimeout(kTransferTimeoutMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = deleteWhenFinished(useGet ? m_networkManager->get(request)
                                                     : m_networkManager->head(request));
    const auto body = readCapped(reply, 0);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, useGet, body]() {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        // A storefront that refuses HEAD is not a dead page.
        if (!useGet && (status == 405 || status == 501)) {
            m_linkStateInFlight.remove(url);
            startLinkStateProbe(url, /*useGet=*/true);
            return;
        }
        if (status == 404 || status == 410) {
            fetchArchiveAvailability(url, [this, url](const QString& snapshot, bool answered) {
                // An unanswered archive leaves the state unknown rather than
                // claiming the entry has nothing — a row is never labelled
                // worse than what is actually known about it.
                if (!snapshot.isEmpty())
                    finishLinkStateProbe(url, QStringLiteral("archived"));
                else if (answered)
                    finishLinkStateProbe(url, QStringLiteral("none"));
                else
                    finishLinkStateProbe(url, QString());
            });
            return;
        }
        // Anything else — including a transient failure — leaves the entry
        // ordered as live, which is where an unresolved row already sits.
        finishLinkStateProbe(url, body->succeeded(reply) ? QStringLiteral("live") : QString());
    });
}

void BeanBaseClient::finishLinkStateProbe(const QString& url, const QString& state) {
    m_linkStateInFlight.remove(url);
    if (!state.isEmpty()) {
        m_linkStateByUrl.insert(url, state);
    } else {
        // Unresolvable stays "unknown" to every reader — but remember that we
        // asked, or an offline device re-sends the probe every time a caller
        // asks about this URL again.
        m_linkStateUnresolvable.insert(url);
    }
    // EVERY probe answers, including the one with no verdict. A consumer that
    // waits for a specific state otherwise waits forever — which is exactly
    // what stranded an AI-suggested page the user had already paid for,
    // silently, when its probe came back inconclusive.
    const QPointer<BeanBaseClient> guard(this);
    emit linkStateResolved(url, state.isEmpty() ? QStringLiteral("unknown") : state);
    if (!guard)
        return;
    while (!m_linkStateQueued.isEmpty() && m_linkStateInFlight.size() < kMaxLinkProbesInFlight) {
        const QString next = m_linkStateQueued.takeFirst();
        if (!m_linkStateByUrl.contains(next) && !m_linkStateInFlight.contains(next))
            startLinkStateProbe(next, /*useGet=*/false);
    }
}

namespace {
// An absolute http(s) image URL, protocol-relative normalized to https; empty otherwise.
QString absoluteImageUrl(const QString& raw) {
    const QString url = raw.trimmed();
    if (url.startsWith(QLatin1String("//")))
        return QStringLiteral("https:") + url;
    if (url.startsWith(QLatin1String("http")))
        return url;
    return {};
}

// schema.org `image`: a URL, an ImageObject ({url} or {contentUrl}), or a list of either.
QString schemaImageUrl(const QJsonValue& image) {
    if (image.isString())
        return absoluteImageUrl(image.toString());
    if (image.isObject()) {
        const QJsonObject o = image.toObject();
        const QString url = absoluteImageUrl(o.value(QLatin1String("url")).toString());
        return url.isEmpty() ? absoluteImageUrl(o.value(QLatin1String("contentUrl")).toString()) : url;
    }
    if (image.isArray()) {
        for (const QJsonValue& v : image.toArray()) {
            const QString url = schemaImageUrl(v);
            if (!url.isEmpty())
                return url;
        }
    }
    return {};
}

bool isSchemaProduct(const QJsonObject& o) {
    const QJsonValue type = o.value(QLatin1String("@type"));
    if (type.isArray())
        return type.toArray().contains(QJsonValue(QStringLiteral("Product")));
    return type.toString() == QLatin1String("Product");
}

// The first Product's image in a JSON-LD value: an object, a list, or an @graph.
QString jsonLdProductImage(const QJsonValue& value) {
    if (value.isArray()) {
        for (const QJsonValue& v : value.toArray()) {
            const QString url = jsonLdProductImage(v);
            if (!url.isEmpty())
                return url;
        }
        return {};
    }
    if (!value.isObject())
        return {};
    const QJsonObject o = value.toObject();
    if (isSchemaProduct(o)) {
        const QString url = schemaImageUrl(o.value(QLatin1String("image")));
        if (!url.isEmpty())
            return url;
    }
    return jsonLdProductImage(o.value(QLatin1String("@graph")));
}
} // namespace

QString BeanBaseClient::extractProductImage(const QByteArray& html) {
    const QString text = QString::fromUtf8(html);
    // Any <meta …> tag declaring og:image (property= or name=, secure_url
    // variant), in either attribute order; take its content attribute.
    static const QRegularExpression kTagRe(
        QStringLiteral("<meta\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kPropRe(
        QStringLiteral("(?:property|name)\\s*=\\s*[\"']og:image(?::secure_url)?[\"']"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kContentRe(
        QStringLiteral("content\\s*=\\s*[\"']([^\"']+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);

    auto it = kTagRe.globalMatch(text);
    while (it.hasNext()) {
        const QString tag = it.next().captured(0);
        if (!kPropRe.match(tag).hasMatch())
            continue;
        const auto content = kContentRe.match(tag);
        if (!content.hasMatch())
            continue;
        const QString url = absoluteImageUrl(content.captured(1));
        if (!url.isEmpty())
            return url;
    }

    // No og:image: the schema.org Product data that shops publish for search
    // engines names the photo too (WooCommerce does; #2322's Lantern page).
    static const QRegularExpression kJsonLdRe(
        QStringLiteral("<script\\b[^>]*type\\s*=\\s*[\"']application/ld\\+json[\"'][^>]*>(.*?)</script>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    auto scripts = kJsonLdRe.globalMatch(text);
    while (scripts.hasNext()) {
        const QJsonDocument doc = QJsonDocument::fromJson(scripts.next().captured(1).toUtf8());
        const QString url = jsonLdProductImage(doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object()));
        if (!url.isEmpty())
            return url;
    }
    return {};
}

QVariantList BeanBaseClient::parseCanonicalCoffeeBags(const QByteArray& json, bool* parsedOk) {
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    const bool ok = (parseError.error == QJsonParseError::NoError && doc.isObject());
    if (parsedOk)
        *parsedOk = ok;
    if (!ok)
        return {};

    QVariantList out;
    const QJsonArray data = doc.object().value(QStringLiteral("data")).toArray();
    for (const QJsonValue& value : data) {
        const QJsonObject bag = value.toObject();
        const QString id = bag.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;

        QVariantMap entry;
        entry[QStringLiteral("id")] = id;
        entry[QStringLiteral("visualizerCanonicalId")] = id;
        entry[QStringLiteral("source")] = QStringLiteral("visualizer");

        const QString roaster = bag.value(QStringLiteral("canonical_roaster_name")).toString();
        if (!roaster.isEmpty())
            entry[QStringLiteral("roasterName")] = roaster;
        const QString name = bag.value(QStringLiteral("name")).toString();
        if (!name.isEmpty())
            entry[QStringLiteral("roastName")] = name;
        const QString roasterId = bag.value(QStringLiteral("canonical_roaster_id")).toString();
        if (!roasterId.isEmpty())
            entry[QStringLiteral("canonicalRoasterId")] = roasterId;

        for (const auto& m : kAttrMap) {
            const QString v = bag.value(QLatin1String(m.apiKey)).toString();  // null -> ""
            if (!v.isEmpty())
                entry[QLatin1String(m.blobKey)] = v;
        }
        out.append(entry);
    }
    return out;
}
