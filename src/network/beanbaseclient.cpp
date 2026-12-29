#include "beanbaseclient.h"
#include <QMutex>
#include "beanbase_blob.h"
#include "core/beanbaselogging.h"
#include "core/pagefetchfailure.h"
#include "core/photoscaling.h"

#include <QDebug>
#include <QDateTime>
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
constexpr auto kVisualizerBaseUrl = "https://visualizer.coffee";

constexpr int kCanonicalDebounceMs = 350;

// Matches shotserver/aiprovider. Surfaces as TimeoutError (Qt 6.12 qnetworkreplyhttpimpl.cpp:2143).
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
// Eight roasters' product pages measured 120-690 KB on 2026-12-10, with the
// description starting as late as 483 KB.
constexpr qsizetype kMaxProductPageBytes = 4 * 1024 * 1024;

QNetworkRequest productRequest(const QUrl& url) {
    QNetworkRequest request(url);
    request.setTransferTimeout(kTransferTimeoutMs);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    // Metropolis returned 429 for Qt HTTP/2 even with RFC window sizes.
    // Negotiate HTTP/1.1 for storefront pages only. Keep TLS and redirect checks.
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    request.setRawHeader("Accept", "text/html, application/xhtml+xml;q=0.9, */*;q=0.5");
    request.setRawHeader("User-Agent", "Decenza/1.0 (espresso app)");
    return request;
}

// Empty/null values are dropped by the caller. elevation is a single display
// string here.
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
    {"url", "link"},
};

// Asked only about a URL already proven dead. The availability API answers
// the one question that matters — is there a good capture, and where. The CDX server returns the whole capture history and would need
// paging and filtering to say the same thing.
constexpr auto kArchiveBaseUrl = "https://archive.org";

// Result-ordering probes run in parallel but not unboundedly: a broad search
// must not open a socket per row on a tablet.
constexpr int kMaxLinkProbesInFlight = 4;

// A product photo is typically 100 KB–2 MB; the cap keeps the whole cache a
// bounded, evictable convenience.
constexpr qint64 kBagImageMaxBytes = BeanImageKey::MaxPhotoBytes;
constexpr qint64 kBagImageCacheCapBytes = 30 * 1024 * 1024;

// A reply's body, read as it arrives and cut off at a cap. The transfer
// timeout bounds silence, not bytes, and Qt buffers a body whether or not it
// is read (qnetworkreplyhttpimpl.cpp:1218-1219 in 6.12.1), so without this a
// large or endless response grows in memory.
struct CappedBody {
    QByteArray bytes;        // at most the cap
    bool truncated = false;  // the transfer was aborted at the cap

    bool complete(const QNetworkReply* reply) const {
        return !truncated && reply->error() == QNetworkReply::NoError;
    }
    // abort() leaves OperationCanceledError on a reply whose answer was fine, so a cut-short
    // transfer is judged by its HTTP status.
    bool succeeded(const QNetworkReply* reply) const {
        if (!truncated)
            return reply->error() == QNetworkReply::NoError;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        return status >= 200 && status < 300;
    }
};

// Every reply this client creates goes through here, before the caller
// connects its own finished handler: slots run in connection order
// (qobject.cpp:3080-3082 in 6.12.1), and the last bytes are taken here. A
// cap of 0 is for a request whose answer is its status alone. The reply
// deletes itself, because a caller's handler is bound to its client and never
// runs if that client is deleted first.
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
        reply->abort();  // finished() is emitted before this returns (qnetworkreplyhttpimpl.cpp:278-298 in 6.12.1)
    };
    QObject::connect(reply, &QIODevice::readyRead, reply, take);
    QObject::connect(reply, &QNetworkReply::finished, reply, take);
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return body;
}

// A remote header reduced to a short token: no remote prose reaches the log
// (LOGGING.md, AI operation outcomes).
QString headerToken(const QByteArray& value) {
    QString out;
    for (const QChar c : QString::fromLatin1(value.left(40)))
        if (c.isLetterOrNumber() || QStringLiteral("._-/").contains(c))
            out += c;
    return out.isEmpty() ? QStringLiteral("none") : out;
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

BeanBaseClient::BeanBaseClient(QNetworkAccessManager* networkManager, QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
    , m_visualizerBaseUrl(QString::fromLatin1(kVisualizerBaseUrl))
    , m_archiveBaseUrl(QString::fromLatin1(kArchiveBaseUrl))
{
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
        // abort() emits finished() SYNCHRONOUSLY, so detach the pointer FIRST: the
        // handler then stays silent, leaving "superseded" the single terminal
        // signal for the displaced query.
        QNetworkReply* superseded = m_activeCanonicalReply;
        m_activeCanonicalReply.clear();
        emit searchFailed(m_activeCanonicalQuery, QStringLiteral("superseded"));
        superseded->abort();
    }

    QNetworkReply* reply = m_networkManager->get(canonicalSearchRequest(m_visualizerBaseUrl, query));
    m_activeCanonicalReply = reply;
    m_activeCanonicalQuery = query;
    const auto body = readCapped(reply, kMaxCanonicalSearchResponseBytes);
    connect(reply, &QNetworkReply::finished, this, [this, reply, query, body]() {
            // A superseded reply was answered when it was superseded.
            if (m_activeCanonicalReply != reply)
                return;
            m_activeCanonicalReply.clear();
            if (body->truncated) {
                emit searchFailed(query, QStringLiteral("responseTooLarge"));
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

    QVariantMap attrs;
    for (const auto& m : kAttrMap) {
        if (qstrcmp(m.blobKey, "link") == 0)
            continue;  // the product page is not a descriptive attribute
        const QString v = entry.value(QLatin1String(m.blobKey)).toString();
        if (!v.isEmpty())
            attrs.insert(QLatin1String(m.blobKey), v);
    }
    if (attrs.isEmpty())
        return;

    const QString roasterId = entry.value(QStringLiteral("canonicalRoasterId")).toString();
    if (!roasterId.isEmpty())
        attrs.insert(QStringLiteral("canonicalRoasterId"), roasterId);

    // Deferred: a consumer may connect
    // canonicalDetails right after invoking this.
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
    // SVG needs an actual <svg element: a bare "<?xml" prolog also matches the
    // XML error bodies S3/GCS-backed CDNs return for a missing object.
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
    if (QFile::exists(path)) return path;
    const auto scan = scanPhotoDir() + '/' + canonicalId;
    return QFile::exists(scan) ? scan : QString();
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

// Deferred so a consumer that connects right after invoking still hears it.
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
        if (!existing.startsWith(scanPhotoDir() + '/')) return;
    }

    if (!force && m_imageAttempted.contains(canonicalId))
        return;
    m_imageAttempted.insert(canonicalId);

    if (!productUrl.isEmpty()) {
        fetchProductPage(canonicalId, productUrl);
        return;
    }

    // Manual bags (add-bag-detail-editing) use a "bag-<rowid>" cache key with no
    // canonical entry to recover a URL from, so no URL means no image.
    if (canonicalId.startsWith(QLatin1String("bag-")))
        return;

    // Legacy blob without `link` (captured only since the url→link mapping).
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
    // The attempt guard keeps a failed download from retrying all session.
    if (!isSafeCacheFilename(imageKey) || imageUrl.trimmed().isEmpty())
        return;
    const auto existing = bagImagePath(imageKey);
    if (!existing.isEmpty() && !existing.startsWith(scanPhotoDir() + '/'))
        return;
    m_imageAttempted.insert(imageKey);
    downloadBagImage(imageKey, imageUrl.trimmed());
}

void BeanBaseClient::refreshBagImage(const QString& canonicalId,
                                     const QString& roastName,
                                     const QString& productUrl) {
    // The attempt guard describes the old page. A failed refresh keeps the
    // existing file: it is replaced only once the new bytes are on disk.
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

    QNetworkReply* reply = m_networkManager->get(canonicalSearchRequest(m_visualizerBaseUrl, query));
    const auto body = readCapped(reply, kMaxCanonicalSearchResponseBytes);
    connect(reply, &QNetworkReply::finished, this, [this, reply, canonicalId, body]() {
        m_linkRecoveryInFlight.remove(canonicalId);
        if (!body->complete(reply)) {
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
                if (m_imageAwaitingLink.remove(canonicalId))
                    fetchProductPage(canonicalId, link);
            }
            emit bagLinkRecoveryFinished(canonicalId, link);
            return;
        }
        emit bagLinkRecoveryFinished(canonicalId, {});
    });
}

struct BeanBaseClient::ProductTransfer {
    QNetworkReply* reply;
    std::shared_ptr<CappedBody> body;
};

// Validation, the editor and photo resolution can ask for the same URL
// before the first response arrives. Read its bytes once for every consumer.
std::shared_ptr<BeanBaseClient::ProductTransfer> BeanBaseClient::productTransfer(
        const QString& url, bool statusOnly) {
    if (const auto pending = m_productTransfers.value(url))
        return pending;
    auto* reply = m_networkManager->get(productRequest(QUrl(url)));
    const auto body = readCapped(reply, statusOnly ? 0 : kMaxProductPageBytes);
    auto transfer = std::make_shared<ProductTransfer>(ProductTransfer{reply, body});
    // A bulk ranking probe discards the body, so it cannot supply a page.
    if (!statusOnly)
        m_productTransfers.insert(url, transfer);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, statusOnly, body]() {
        rememberRateLimit(url, reply);
        if (statusOnly)
            return;
        m_productTransfers.remove(url);
        if (!body->succeeded(reply))
            return;
        const QString type = reply->header(QNetworkRequest::ContentTypeHeader).toString();
        if (type.isEmpty() || type.startsWith("text/") || type.contains("html", Qt::CaseInsensitive)
                || type.contains("xml", Qt::CaseInsensitive)) {
            const auto source = reply->url().toString();
            // Image and validation callers need no full-page text normalization.
            m_recentPages.insert(url, new ProductPage{body->bytes, {}, extractProductImage(body->bytes), source},
                                 qMax<qsizetype>(1024 * 1024, body->bytes.size()));
        }
    });
    return transfer;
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
    if (m_linkValidated.contains(guard) || rateLimited(productUrl)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    const QUrl url(productUrl);
    if (!isHttpUrl(url)) {
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    m_linkValidated.insert(guard);
    if (const auto* page = recentPage(productUrl)) {
        if (page->originGone)
            emit bagLinkArchived(canonicalId, page->snapshot);
        else if (page->snapshot.isEmpty() && !isArchiveUrl(page->source))
            emit bagLinkResolved(canonicalId, page->source);
        emit bagLinkValidationFinished(canonicalId);
        return;
    }
    m_linkValidationInFlight.insert(guard);

    const auto transfer = productTransfer(productUrl);
    auto* reply = transfer->reply;
    const auto body = transfer->body;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, canonicalId, productUrl, guard, body]() {
        m_linkValidationInFlight.remove(guard);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // Confirmed gone: ask the archive before giving up. A transient roaster
        // failure (timeout, DNS, 5xx: status 0 or >= 500) emits no verdict
        // below, so a later session retries rather than losing a link to a blip.
        if (status == 404 || status == 410) {
            BEANBASE_INFO_STDERR("Link", QStringLiteral("Stored URL is gone (%1): %2")
                .arg(status).arg(AIOperationLog::safeUrl(productUrl)));
            // The 404 is the proof, so the bag is dead unless the archive can
            // upgrade it; `answered` is ignored (see queryArchiveSnapshot). Dead
            // is emitted after asking, so a recoverable bag does not flash dead
            // and write its blob twice.
            queryArchiveSnapshot(canonicalId, productUrl,
                                 [this, canonicalId, productUrl](const QString& snapshot, bool /*answered*/) {
                                     BEANBASE_INFO_STDERR("Link", (snapshot.isEmpty()
                                         ? QStringLiteral("No archived copy, reporting the link dead: %1")
                                         : QStringLiteral("Archived copy found, reporting the capture: %1"))
                                         .arg(AIOperationLog::safeUrl(productUrl)));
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
        // Emitted even when unchanged, so the consumer can mark the bag checked
        // without rewriting.
        const QString resolved = reply->url().toString();
        emit bagLinkResolved(canonicalId, resolved.isEmpty() ? productUrl : resolved);
        emit bagLinkValidationFinished(canonicalId);
    });
}

BeanBaseClient::ProductPage* BeanBaseClient::recentPage(const QString& url) const {
    auto* page = m_recentPages.object(url);
    return page && !page->expires.hasExpired() ? page : nullptr;
}

void BeanBaseClient::fetchProductPage(const QString& canonicalId, const QString& productUrl) {
    if (const auto* page = recentPage(productUrl)) {
        if (!page->image.isEmpty())
            downloadBagImage(canonicalId, page->image, archiveAssetForm(page->source, page->image));
        return;
    }
    // A snapshot is fetched in its `id_` form, so og:image already names the
    // roaster's own asset instead of an `im_` proxy. Measured on one capture:
    // 56 KB against 304 KB for the rewritten form.
    const QString fetchUrl = archiveRawForm(productUrl);
    const QUrl url(fetchUrl);
    if (rateLimited(productUrl) || !isHttpUrl(url))
        return;
    const auto transfer = productTransfer(fetchUrl);
    auto* reply = transfer->reply;
    const auto body = transfer->body;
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
        const auto* page = recentPage(productUrl);
        const QString imageUrl = page ? page->image : extractProductImage(body->bytes);
        if (imageUrl.isEmpty())
            return;
        // Roaster asset hosts routinely outlive the pages that named them, so
        // the original is tried first and the archive's copy only stands in.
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

    QNetworkReply* reply = m_networkManager->get(request);
    const auto body = readCapped(reply, kBagImageMaxBytes);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, canonicalId, fallbackImageUrl, body]() {
        // A photo over the cap is aborted mid-transfer and counts as no photo.
        const QByteArray bytes = body->complete(reply) ? body->bytes : QByteArray();
        // A parked domain or a CDN soft-404 answers 200 with an HTML body, and
        // a cached file is never resolved again. Either the header or the bytes
        // suffices: requiring both would drop real photos from CDNs that label
        // them application/octet-stream, which are far commoner than error
        // pages labelled image/jpeg.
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
            // An oversized or empty body is an expected miss and stays silent.
            // Bytes that are not a picture mean the URL points at something
            // else, and the bag will show a placeholder forever.
            if (!bytes.isEmpty())
                BEANBASE_WARN_STDERR("Image", QStringLiteral("Refusing unusable image: %1, %2 bytes")
                                                  .arg(headerToken(contentType.toLatin1())).arg(bytes.size()));
            return;
        }

        writeBagImage(canonicalId, bytes);
    });
}

namespace {
// Serialize the two worker completions. A page image can finish before or after
// the front photo. A missing decoder or tracking pixel must not hide the scan.
QMutex scanPhotoMutex;
bool usableProductPhoto(const QString& path)
{
    const auto image = PhotoScaling::readWithin(path, {256, 256}, BeanImageKey::MaxPhotoBytes);
    return !image.isNull() && qMax(image.width(), image.height()) >= 128;
}
} // namespace

// The write is atomic (QSaveFile) so a disk-full or crash mid-write never leaves a truncated file that
// satisfies bagImagePath() and suppresses re-resolution forever. The completion
// emits whatever file is at the path — after a failed refresh write, the
// PREVIOUS photo, as intended.
void BeanBaseClient::writeBagImage(const QString& key, const QByteArray& bytes) {
    const QString dir = imageCacheDir();
    const QString path = dir + QLatin1Char('/') + key;
    QPointer<BeanBaseClient> self(this);
    const auto scan = scanPhotoDir() + '/' + key;
    QThread* worker = QThread::create([bytes, dir, path, scan]() {
        QMutexLocker lock(&scanPhotoMutex);
        if (writeBagImageFile(bytes, dir, path, true) && QFile::exists(scan)) {
            if (usableProductPhoto(path)) QFile::remove(scan);
            else QFile::remove(path);
        }
    });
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
    // QSaveFile commits atomically over an existing target (renameOverwrite,
    // qsavefile.cpp:413), which a refresh usually has; QFile::rename refuses
    // one (qfile.cpp:643). Both read in 6.12.1.
    QSaveFile f(path);
    const bool ok = f.open(QIODevice::WriteOnly)
        && f.write(bytes) == bytes.size()
        && f.commit();
    if (!ok) {
        // A local disk fault, unlike the expected network misses, is logged.
        // QSaveFile discards its own temp file on a failed commit.
        BEANBASE_WARN_STDERR("Image", QStringLiteral("Write failed for %1 - %2")
                                          .arg(path, f.errorString()));
        return false;
    }
    if (!evict)
        return true;
    // Time|Reversed = oldest first. A concurrent worker for another id could evict this file between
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
                                       std::function<void(const QString&)> done, bool fallback) {
    if (!isSafeCacheFilename(key)) {
        if (done) done(QStringLiteral("invalidRequest"));
        return;
    }
    if (fallback && !keptPhotoPath(key).isEmpty()) {
        if (done) done({});
        return;
    }
    const QString dir = fallback ? scanPhotoDir() : keptPhotoDir();
    const QString path = dir + QLatin1Char('/') + key;
    auto reason = std::make_shared<QString>();
    QPointer<BeanBaseClient> self(this);
    // keepAlive holds the staged upload until the worker ends.
    const auto product = imageCacheDir() + '/' + key;
    QThread* worker = QThread::create([filePath, dir, path, reason, keepAlive, fallback, product]() {
        QMutexLocker lock(fallback ? &scanPhotoMutex : nullptr);
        if (fallback && QFile::exists(product) && usableProductPhoto(product)) return;
        const QByteArray bytes = PhotoScaling::scaledForKeeping(
            filePath, BeanImageKey::ImportLongSidePx, BeanImageKey::MaxImportBytes, kBagImageMaxBytes);
        if (bytes.isEmpty())
            *reason = QStringLiteral("invalidImage");
        else if (!writeBagImageFile(bytes, dir, path, false))
            *reason = QStringLiteral("writeFailed");
        else if (fallback && QFile::exists(product))
            QFile::remove(product);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QThread::finished, this, [self, key, fallback, reason, done]() {
        if (!self) return;
        if (reason->isEmpty()) {
            if (!fallback) self->m_imageAttempted.insert(key);
            emit self->bagImageReady(key, self->bagImagePath(key));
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
    if (auto* page = recentPage(url); page && page->readableText().size() >= 100) {
        // Like a network reply, deliver after the caller has registered its operation id.
        QMetaObject::invokeMethod(this, [this, url, operation, text = page->text]() {
            operation->stage = QStringLiteral("pageInterpretation");
            emit pageTextReady(url, text, operation->id);
            if (!operation->providerInvoked)
                operation->finish(QStringLiteral("superseded"), QStringLiteral("noProviderContinuation"));
        }, Qt::QueuedConnection);
        return operation->id;
    }
    if (rateLimited(url)) {
        if (isArchiveUrl(url))
            QMetaObject::invokeMethod(this, [this, url, operation]() { failBlockedPage(url, operation); }, Qt::QueuedConnection);
        else
            requestArchivedText(url, {}, true, operation);
        return operation->id;
    }
    // A snapshot is read in its `id_` form so no archive toolbar markup reaches
    // the AI; the signals still echo `url`. A URL that is already a snapshot
    // has nowhere further to fall back to.
    requestPageText(archiveRawForm(url), url, !isArchiveUrl(url), false, operation);
    return operation->id;
}

// static
QString BeanBaseClient::blockedReplyDetails(QNetworkReply* reply, const QByteArray& body) {
    // Tells a Cloudflare bot check (it scores the device's address or connection)
    // from a shop's rate limit; both answer 429. Headers are reduced to tokens,
    // the body to a yes/no.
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
             headerToken(reply->rawHeader("Server")),
             reply->hasRawHeader("cf-ray") ? QStringLiteral("yes") : QStringLiteral("no"),
             headerToken(reply->rawHeader("cf-mitigated")),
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

void BeanBaseClient::requestArchivedText(const QString& reportUrl, const QString& pageError,
                                         bool blocked, const AIOperationLog::Ptr& operation) {
    fetchArchiveAvailability(
        reportUrl, [this, reportUrl, pageError, blocked, operation](const QString& snapshot, bool answered) {
            if (!snapshot.isEmpty()) {
                // reportUrl, not the snapshot: the caller gates
                // completion on the URL it sent. `false`: a snapshot
                // that is itself gone ends the line, never a chain.
                requestPageText(archiveRawForm(snapshot), reportUrl, false, blocked, operation, snapshot);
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
}

bool BeanBaseClient::rateLimited(const QString& url) const {
    const auto* deadline = m_retryAfter.object(url);
    return deadline && !deadline->hasExpired();
}

void BeanBaseClient::rememberRateLimit(const QString& url, QNetworkReply* reply) {
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 429)
        return;
    const auto value = reply->rawHeader("Retry-After").trimmed();
    bool numeric = false;
    const int seconds = value.toInt(&numeric);
    const qint64 delay = numeric ? 1000LL * seconds :
        QDateTime::currentDateTimeUtc().msecsTo(QDateTime::fromString(QString::fromLatin1(value), Qt::RFC2822Date));
    if (delay > 0)
        m_retryAfter.insert(url, new QDeadlineTimer(delay));
}

void BeanBaseClient::requestPageText(const QString& fetchUrl, const QString& reportUrl,
                                     bool archiveFallback, bool originBlocked,
                                     const AIOperationLog::Ptr& operation, const QString& snapshot) {
    const bool replayForMissingPage = !archiveFallback && !originBlocked && !isArchiveUrl(reportUrl);
    const auto failReplay = [this, reportUrl, operation] {
        operation->finish(QStringLiteral("failed"), QStringLiteral("archiveReplayFailed"));
        emit pageTextFailed(reportUrl, QString(PageFetchFailure::kArchiveUnavailable), operation->id);
    };
    if (rateLimited(fetchUrl)) {
        if (replayForMissingPage) failReplay();
        else failBlockedPage(reportUrl, operation);
        return;
    }
    const auto transfer = productTransfer(fetchUrl);
    auto* reply = transfer->reply;
    const auto body = transfer->body;
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, fetchUrl, reportUrl, archiveFallback, originBlocked, operation, body,
             snapshot, replayForMissingPage, failReplay]() {
        const bool fetched = body->succeeded(reply);
        // A replay after 404/410 must never send the provider back to the
        // known missing original. A blocked shop may still work remotely.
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
            if (replayForMissingPage) {
                failReplay();
                return;
            }
            if (archiveRetryApplies(status, archiveFallback)) {
                requestArchivedText(reportUrl, pageError, blocked, operation);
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
        auto* page = recentPage(fetchUrl);
        const QString text = page ? page->readableText() : extractPageText(body->bytes);
        if (page && reportUrl != fetchUrl) {
            auto* copy = new ProductPage(*page);
            if (!isArchiveUrl(reportUrl)) {
                copy->snapshot = snapshot.isEmpty() ? fetchUrl : snapshot;
                copy->originGone = replayForMissingPage;
                if (replayForMissingPage)
                    m_linkStateByUrl.insert(reportUrl, QStringLiteral("archived"));
                else
                    m_linkStateByUrl.remove(reportUrl);
            }
            m_recentPages.insert(reportUrl, copy, 1024 * 1024);
        }
        // Visualizer treats < 100 chars as "blocked or empty" and falls back
        // to a scraping proxy; we have no proxy, so it is simply a failure.
        if (text.size() < 100) {
            operation->stage = QStringLiteral("pageInterpretation");
            if (replayForMissingPage) {
                operation->finish(QStringLiteral("failed"), QStringLiteral("archiveEmpty"));
                emit pageTextFailed(reportUrl, QString(PageFetchFailure::kArchiveEmpty), operation->id);
                return;
            }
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
    // Cap what we hand to the model: 48k chars (~12k tokens). Menu-heavy
    // Shopify pages put the navigation first: Yunnan Sourcing's product page
    // is 21.7k chars with the description at 14.8k-17.5k, so a 20k cap loses
    // it. The tail past the description is reviews and footer, safe to lose.
    constexpr qsizetype kMaxChars = 48000;
    if (text.size() > kMaxChars)
        text.truncate(kMaxChars);
    return text;
}

// A Wayback snapshot URL: scheme://<host>/web/<timestamp>[<modifier>]/<original
// url>. The modifier (id_, im_, if_, cs_, js_ …) selects what the archive
// serves; with none it rewrites the page for browsing.
namespace {
QRegularExpression archiveSnapshotRe(const QString& host) {
    return QRegularExpression(
        QStringLiteral("^(https?://%1/web/)(\\d{4,14})([a-z]{2}_)?/(.+)$")
            .arg(QRegularExpression::escape(host)),
        QRegularExpression::CaseInsensitiveOption);
}
}  // namespace

QString BeanBaseClient::s_archiveSnapshotHost = QStringLiteral("web.archive.org");
QString BeanBaseClient::archiveSnapshotHost() { return s_archiveSnapshotHost; }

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
    // presence is what makes this an ANSWER rather than merely some JSON: an
    // archive error body, a proxy interstitial, or a renamed envelope in a
    // future API version would all parse.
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
        // unarchived.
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

    QNetworkReply* reply = m_networkManager->get(request);
    const auto body = readCapped(reply, kMaxArchiveAnswerBytes);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, productUrl, operation, retriesLeft, body, ownedDone = std::move(done)]() mutable {
        if (operation)
            operation->network(QStringLiteral("archiveLookup"), reply->url().toString(),
                               reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                               int(reply->error()));
        bool answered = false;
        QString snapshot;
        if (body->complete(reply))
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
// Some shops rate-limit HEAD even when GET works. For ranking, stop once
// status is known. For an editor suggestion, retain the parsed page briefly.

QString BeanBaseClient::linkState(const QString& url) const {
    const QString key = url.trimmed();
    if (key.isEmpty())
        return QStringLiteral("none");
    if (isArchiveUrl(key))
        return QStringLiteral("archived");
    return m_linkStateByUrl.value(key, QStringLiteral("unknown"));
}

void BeanBaseClient::cancelQueuedLinkProbes() {
    // Queued probes belong to the query that enqueued them; left in place they
    // drain ahead of the rows the user is now looking at. In-flight requests
    // are left alone, their answers still cached.
    //
    // Every dropped entry still ANSWERS: the bag editor's suggestion probe
    // shares the queue and waits on linkStateResolved.
    const QStringList dropped = std::exchange(m_linkStateQueued, {});
    for (const QString& url : dropped) {
        m_detailProbes.remove(url);
        emit linkStateResolved(url, QStringLiteral("unknown"));
    }
}

void BeanBaseClient::probeLinkState(const QString& url, bool forDetails) {
    const QString key = url.trimmed();
    if (key.isEmpty())
        return;
    // A probe already running or queued answers for this call too.
    if (m_linkStateInFlight.contains(key) || m_linkStateQueued.contains(key))
        return;
    // Nothing to send: a URL this client will not request stays unknown, an
    // archive URL is its own answer, a known state is kept, and an
    // unresolvable URL is asked once. Each still ANSWERS: a search counts every
    // link it asked about as pending until this signal, the suggestion probe
    // waits on it, and a caller whose own copy of the states is empty (a web
    // client that just connected) cannot tell that we already know.
    if (rateLimited(key) || !isHttpUrl(QUrl(key)) || isArchiveUrl(key) || m_linkStateByUrl.contains(key)
        || m_linkStateUnresolvable.contains(key)) {
        answerLinkStateLater(key);
        return;
    }

    if (const auto* page = recentPage(key)) {
        if (page->snapshot.isEmpty() && !isArchiveUrl(page->source))
            m_linkStateByUrl.insert(key, QStringLiteral("live"));
        answerLinkStateLater(key);
        return;
    }
    if (forDetails) m_detailProbes.insert(key);
    if (m_linkStateInFlight.size() >= kMaxLinkProbesInFlight) {
        m_linkStateQueued.append(key);
        return;
    }
    startLinkStateProbe(key);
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

void BeanBaseClient::startLinkStateProbe(const QString& url) {
    m_linkStateInFlight.insert(url);

    const auto transfer = productTransfer(url, !m_detailProbes.remove(url));
    auto* reply = transfer->reply;
    const auto body = transfer->body;
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, body]() {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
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
    // EVERY probe answers, including one with no verdict, or a consumer waiting
    // for a specific state waits forever.
    const QPointer<BeanBaseClient> guard(this);
    emit linkStateResolved(url, state.isEmpty() ? QStringLiteral("unknown") : state);
    if (!guard)
        return;
    while (!m_linkStateQueued.isEmpty() && m_linkStateInFlight.size() < kMaxLinkProbesInFlight) {
        startLinkStateProbe(m_linkStateQueued.takeFirst());
    }
}

namespace {
QString absoluteImageUrl(const QString& raw) {
    const QString url = raw.trimmed();
    if (url.startsWith(QLatin1String("//")))
        return QStringLiteral("https:") + url;
    if (url.startsWith(QLatin1String("http")))
        return url;
    return {};
}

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
