#pragma once
#include "ai/operationlog.h"
#include "core/beanimagekey.h"

#include <QObject>
#include <QString>
#include <QHash>
#include <QCache>
#include <QDeadlineTimer>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QStringList>
#include <QVariantList>

#include <functional>
#include <memory>

#include <QtQmlIntegration/qqmlintegration.h>
class QNetworkAccessManager;
class QNetworkReply;

// The returned `id` is Visualizer's canonical UUID, stored locally AND sent back
// on shot PATCH so the same bag id lands in both systems.
//
// Endpoint (base https://visualizer.coffee — open-source miharekar/visualizer,
// Api::CanonicalCoffeeBagsController, unauthenticated, documented in openapi.yaml):
//   GET /api/canonical_coffee_bags?q=…
// The response carries every descriptive field, so search is a single request.
//
// The 350 ms debounce and a session-lifetime response cache keep usage within
// the API's rate limit (50 req/min per IP, 200/10 min).
class BeanBaseClient : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("BeanBaseClient is created in C++ and reached via MainController")

public:
    explicit BeanBaseClient(QNetworkAccessManager* networkManager, QObject* parent = nullptr);

    // Substring + multi-word matching. Entry shape: parseCanonicalCoffeeBags.
    // Debounced 350 ms, latest-wins, session-cached.
    Q_INVOKABLE void search(const QString& query);

    // No network: the search response already carried every field. Emits
    // canonicalDetails on a later event-loop turn, so a consumer that connects
    // after the call still gets it. Silent when the entry has no descriptive values.
    Q_INVOKABLE void fetchCanonicalDetails(const QVariantMap& entry);

    // --- Bag image file cache (pixels never enter the database) ---
    Q_INVOKABLE QString bagImagePath(const QString& canonicalId) const;
    // Canonical id when linked (every bag on that bean shares the photo), else
    // "bag-<rowid>"; empty for an unsaved bag.
    static QString imageKeyFor(qint64 bagId, const QString& beanBaseId)
    {
        return BeanImageKey::forBag(bagId, beanBaseId);
    }
    Q_INVOKABLE QString bagImageKey(qint64 bagId, const QString& beanBaseId) const
    {
        return imageKeyFor(bagId, beanBaseId);
    }
    // Product page → og:image → download → cache file keyed by canonical id
    // (size-capped, oldest-written evicted first). With no productUrl the URL is
    // first recovered via recoverBagLink. One attempt per id per session.
    // bagImageReady fires on success, and (deferred) when the file already exists.
    Q_INVOKABLE void ensureBagImage(const QString& canonicalId,
                                    const QString& roastName,
                                    const QString& productUrl);
    // Cache-only: emits bagImageReady (deferred) when the file exists, and
    // nothing otherwise. Never touches the network.
    void lookupBagImage(const QString& canonicalId);
    // For an edited product URL: overwrites the cached image. The old file
    // stays until the new bytes land, so a consumer that re-reads at once
    // (the web /beans grid) never sees the photo vanish.
    Q_INVOKABLE void refreshBagImage(const QString& canonicalId,
                                     const QString& roastName,
                                     const QString& productUrl);
    // For a blob that lacks `link`, independent of the image state (a bag whose
    // image is cached still needs its reorder URL). Re-searches by roastName and
    // matches the id; always ends in bagLinkRecoveryFinished (empty link on a
    // miss). One attempt per id per session.
    Q_INVOKABLE void recoverBagLink(const QString& canonicalId, const QString& roastName);

    // Pick-time; follows redirects:
    //   • 200 (incl. via redirect) → bagLinkResolved(id, finalUrl): a stale
    //     Shopify handle alias is normalized to the durable canonical URL.
    //   • confirmed 404/410        → the Internet Archive is asked for a
    //     capture. A hit is bagLinkArchived(id, snapshotUrl), which becomes the
    //     bag's link; anything else is bagLinkDead(id), on which the consumer
    //     marks the link dead and keeps the URL.
    //   • transient error (timeout/DNS/5xx) → neither, so it can retry later.
    // One GET per (canonical id, url) per session; BagLinkController also gates
    // on a persisted linkChecked marker, so it is once-per-bag. Independent of
    // the image cache, so previewing a result can't cause it to be skipped.
    Q_INVOKABLE void validateBagLink(const QString& canonicalId, const QString& productUrl);

    // Used by validateBagLink's 404/410 arm, and directly by a bag already
    // stamped linkDead whose pristine `canonical` snapshot still names the
    // original URL. Never called for a live URL: no URL reaches the archive
    // until the roaster has been asked first. Only ever upgrades a link, and
    // always ends in bagArchiveLookupFinished.
    Q_INVOKABLE void lookupArchivedLink(const QString& canonicalId, const QString& productUrl);

    // --- Link state, for ordering Bean Base search results ---
    // "live" (the URL answers), "archived" (gone, but the Internet Archive has
    // a capture), "none" (gone with no capture, or no URL). "unknown" (not yet
    // resolved) orders as live so results appear at once and only ever sink as
    // answers arrive. Cached per URL for this client's life.
    Q_INVOKABLE QString linkState(const QString& url) const;
    // A known state is answered without a request, and so is a URL this client
    // will not request (not http(s), or no host), as "unknown". At most
    // kMaxLinkProbesInFlight run at once, the rest queue. An empty URL gets no
    // answer.
    Q_INVOKABLE void probeLinkState(const QString& url, bool forDetails = false);
    // For a superseded result set.
    Q_INVOKABLE void cancelQueuedLinkProbes();

    // Empty when there is no usable capture. `ok` distinguishes a well-formed
    // answer (a real miss) from an unparseable one (an archive fault).
    // Public for tests.
    static QString parseArchiveSnapshot(const QByteArray& json, bool* ok = nullptr);

    // Recovery is terminal, so an already-archived link is neither re-probed
    // nor re-recovered. `host` is for tests.
    static bool isArchiveUrl(const QString& url, const QString& host = archiveSnapshotHost());

    // Whether a failed page fetch is worth asking the archive about. Pure and
    // public because a plain-HTTP loopback stub cannot reach this decision:
    // parseArchiveSnapshot upgrades a capture URL to https, so the retry never
    // lands on the stub.
    static bool archiveRetryApplies(int httpStatus, bool archiveFallback);

    // The `id_` form of a snapshot URL: the ORIGINAL page bytes, with no
    // archive toolbar and no URL rewriting, so og:image already names the
    // roaster's own asset and the extraction text carries no archive chrome.
    // Returns the input unchanged when it is not a snapshot URL or already
    // carries a modifier. Public for tests.
    static QString archiveRawForm(const QString& snapshotUrl,
                                  const QString& host = archiveSnapshotHost());
    // The `im_` form: what the archive holds for `assetUrl` as captured
    // alongside `snapshotUrl`, for when the roaster's own copy is gone. Empty
    // when snapshotUrl is not a snapshot.
    static QString archiveAssetForm(const QString& snapshotUrl, const QString& assetUrl,
                                    const QString& host = archiveSnapshotHost());

    static QString archiveSnapshotHost();

    // --- Blob edit helpers (add-bag-detail-editing) ---
    // QML bridges over BeanBaseBlob, so the bag editor and MCP bag
    // action=update share ONE merge/revert implementation.
    Q_INVOKABLE static QString mergeBeanDetails(const QString& blob, const QVariantMap& edits);
    Q_INVOKABLE static QString mergeEditorDetails(const QString& blob, const QVariantMap& details,
                                                  const QString& roasterName, const QString& coffeeName,
                                                  const QString& roastLevel);
    Q_INVOKABLE static QString revertToCanonical(const QString& blob);
    // Drops the marks describing whatever URL `link` replaces (see
    // BeanBaseBlob::setBlobLink). A writer SETTING the marks wants
    // blobWithLinkVerdict instead; between them they are every path that
    // writes `link`.
    Q_INVOKABLE static QString blobWithLink(const QString& blob, const QString& link);
    // The link check's verdict: `dead` buries the URL, otherwise it stands as
    // checked and alive. Separate from blobWithLink because setBlobLink DROPS
    // the marks and this one is SETTING them. Both refuse a corrupt blob, which
    // is why QML callers must pass the blob AS STORED and never a re-serialized
    // parse of it: a failed `JSON.parse` yields {}, which is valid JSON and
    // would sail past the guard, replacing the row with an empty object.
    Q_INVOKABLE static QString blobWithLinkVerdict(const QString& blob, const QString& link,
                                                   bool dead);
    // Pure, so a QML binding tracks its ARGUMENTS: reading fBeanBaseData and
    // fLink at the call site is what makes the binding re-evaluate, which a
    // binding over a Q_INVOKABLE alone would not do.
    Q_INVOKABLE static bool linkIsUsable(const QString& blob, const QString& link);
    Q_INVOKABLE static bool blobDiffersFromCanonical(const QString& blob);
    // Fill empty fields, correct values that came from Bean Base, never touch
    // a value the user typed (BeanBaseBlob::applyExtraction). `current` carries
    // live values not yet in the blob (the bag editor's form fields); absent
    // keys fall back to the blob. Returns {"blob", "applied", "corrections"}.
    Q_INVOKABLE static QVariantMap applyExtraction(const QString& blob,
                                                   const QVariantMap& extracted,
                                                   const QVariantMap& current = {});

    // For the "Get info" AI extraction: the same reduction Visualizer's scraper
    // performs (drop script/style/svg/img, strip tags, squish). Follows
    // redirects; emits pageTextReady/pageTextFailed.
    Q_INVOKABLE QString fetchPageText(const QString& url, qint64 bagId = 0);
    // Ends only the diagnostic narrative when the consumer stops waiting. It
    // deliberately leaves the existing network/cancellation policy in charge.
    Q_INVOKABLE void abandonPageOperation(const QString& operationId);
    // Public for tests.
    static QString extractPageText(const QByteArray& html);

    // og:image (property= or name=, og:image:secure_url variant, either
    // attribute order), else the first schema.org Product image in JSON-LD.
    // Protocol-relative URLs become https; empty when absent or not an absolute
    // http(s) URL. Public for tests.
    static QString extractProductImage(const QByteArray& html);

    // Stage-2 extraction photo (add-recipe-wizard-tea): the model returned the
    // photo's URL directly (no og:image on JS-rendered shops). A cache hit is
    // left alone.
    Q_INVOKABLE void cacheBagImageFromUrl(const QString& imageKey, const QString& imageUrl);
    // REPLACES an existing entry: after a product URL change the cached pixels
    // describe the old page, and the stage-2 photo is the only one an SPA shop
    // will ever yield. The write is atomic, so the old photo survives until the
    // new bytes land.
    Q_INVOKABLE void replaceBagImageFromUrl(const QString& imageKey, const QString& imageUrl);
    // Replaces any cached photo under `key`. `done` gets "" or a reason
    // ("invalidImage", "writeFailed", "invalidRequest"); keepAlive is held until then.
    void storeBagImageFile(const QString& key, const QString& filePath,
                           std::shared_ptr<void> keepAlive,
                           std::function<void(const QString&)> done, bool fallback = false);

    // Parses {data:[…]} into entries: {id, visualizerCanonicalId,
    // source:"visualizer", roasterName (from canonical_roaster_name), roastName
    // (from name), canonicalRoasterId} plus the descriptive blob, remapped onto
    // our blob keys by kAttrMap. Empty/null values are dropped. Public for
    // tests; an empty list on malformed JSON (parsedOk reports parse success).
    static QVariantList parseCanonicalCoffeeBags(const QByteArray& json, bool* parsedOk = nullptr);

signals:
    // query is echoed back so a consumer can discard stale results.
    void searchResults(const QString& query, const QVariantList& entries);
    // status tokens ("network" | "parse" | "superseded" | "responseTooLarge")
    // that the QML layer maps to a localized string.
    void searchFailed(const QString& query, const QString& status);

    void canonicalDetails(const QString& canonicalId, const QVariantMap& attrs);

    void bagImageReady(const QString& canonicalId, const QString& filePath);
    // text is tags stripped, whitespace squished, length-capped. url is echoed
    // back so stale results are discardable.
    void pageTextReady(const QString& url, const QString& text, const QString& operationId);
    void pageTextFailed(const QString& url, const QString& error, const QString& operationId);
    // `link` is empty on a miss.
    void bagLinkRecoveryFinished(const QString& canonicalId, const QString& link);

    // `link` equals the input when nothing changed, so the consumer can stamp
    // "checked" without a rewrite. bagLinkDead fires only after a confirmed 404/410.
    void bagLinkResolved(const QString& canonicalId, const QString& link);
    void bagLinkDead(const QString& canonicalId);
    // Completion includes transient faults that intentionally have no verdict.
    void bagLinkValidationFinished(const QString& canonicalId);
    // An empty snapshot never changes bag data, but the caller can release its waiter.
    void bagArchiveLookupFinished(const QString& canonicalId, const QString& snapshotUrl,
                                  bool answered);

    // `link` is the snapshot URL, which becomes the bag's link.
    void bagLinkArchived(const QString& canonicalId, const QString& link);

    // Every probeLinkState() call with a non-empty URL is answered, so no
    // consumer is left waiting; calls made while one probe runs share its
    // answer. "unknown" (no verdict) is reported as itself rather than as
    // "none": an inconclusive probe is not evidence that a page is gone.
    void linkStateResolved(const QString& url, const QString& state);

private:
#ifdef DECENZA_TESTING
    friend class tst_BeanSearchService;
    friend class tst_BeanBaseClient;
    friend struct ArchiveStub;
#endif
    // Static because the archive helpers above are. Tests, as friends, point
    // it at a local server.
    static QString s_archiveSnapshotHost;
    void doSendCanonicalSearch(const QString& query);
    // force skips the cached-file short-circuit and the once-per-session guard.
    void startBagImageResolve(const QString& canonicalId, const QString& roastName,
                              const QString& productUrl, bool force);
    void fetchProductPage(const QString& canonicalId, const QString& productUrl);
    void emitCachedImage(const QString& canonicalId, const QString& path);
    // Shared body of the archive entry points. `done(snapshot, answered)`: a
    // non-empty snapshot is a hit; empty with answered=true is the API's own
    // "nothing here"; empty with answered=false means it never answered.
    //
    // `answered` cannot settle a bag's fate: archive.org returns the same
    // empty `archived_snapshots` envelope for a URL it never archived and for
    // one it cannot look up right now, so the link check's own 404 does that.
    void queryArchiveSnapshot(const QString& canonicalId, const QString& productUrl,
                              std::function<void(const QString&, bool)> done);
    // The availability request itself, with no guard of its own. Three callers
    // gate it differently and ask the same question: queryArchiveSnapshot once
    // per (bag, url), the link-state probe once per url, and the extraction
    // fallback not at all — a user who presses Get info twice asked twice.
    // The last two read `answered`: it picks the page-text failure message,
    // and whether a probed link ends "none" or "unknown".
    void fetchArchiveAvailability(const QString& productUrl,
                                  std::function<void(const QString&, bool)> done,
                                  const AIOperationLog::Ptr& operation = {});
    void fetchArchiveAvailabilityAttempt(const QString& productUrl,
                                         std::function<void(const QString&, bool)> done,
                                         const AIOperationLog::Ptr& operation, int retriesLeft);
    // For the log: who refused a 403/429 and over which connection.
    static QString blockedReplyDetails(QNetworkReply* reply, const QByteArray& body);
    void failBlockedPage(const QString& reportUrl, const AIOperationLog::Ptr& operation);
    // The page-text GET itself. `reportUrl` is what the signals echo, so the
    // caller matches on the URL it asked for however the fetch was redirected
    // through the archive. `archiveFallback` is false on the retry, which is
    // what bounds the recursion at one extra fetch.
    void requestPageText(const QString& fetchUrl, const QString& reportUrl, bool archiveFallback,
                         bool originBlocked, const AIOperationLog::Ptr& operation,
                         const QString& snapshot = {});
    void answerLinkStateLater(const QString& url);
    void startLinkStateProbe(const QString& url);
    struct ProductTransfer;
    QHash<QString, std::shared_ptr<ProductTransfer>> m_productTransfers;
    std::shared_ptr<ProductTransfer> productTransfer(const QString& url, bool statusOnly = false);
    struct ProductPage {
        QByteArray html;
        QString text;
        const QString& readableText() {
            if (!html.isEmpty()) {
                text = extractPageText(html);
                html.clear();
            }
            return text;
        }
        QString image;
        QString source;
        QDeadlineTimer expires{120000};
        QString snapshot{};
        bool originGone = false;
    };
    // Charge at least 1 MiB per page, at most eight entries or 8 MiB of HTML.
    QCache<QString, ProductPage> m_recentPages{8 * 1024 * 1024};
    QCache<QString, QDeadlineTimer> m_retryAfter{64};
    bool rateLimited(const QString& url) const;
    void rememberRateLimit(const QString& url, QNetworkReply* reply);
    void requestArchivedText(const QString& reportUrl, const QString& pageError, bool blocked,
                             const AIOperationLog::Ptr& operation);
    QSet<QString> m_detailProbes;
    ProductPage* recentPage(const QString& url) const;
    void finishLinkStateProbe(const QString& url, const QString& state);
    void writeBagImage(const QString& key, const QByteArray& bytes);
    static bool writeBagImageFile(const QByteArray& bytes, const QString& dir, const QString& path, bool evict);
    // fallbackImageUrl (the archive's copy of an asset whose roaster original
    // is gone) is tried when the first URL yields nothing usable. Empty for
    // every non-archived page.
    void downloadBagImage(const QString& canonicalId, const QString& imageUrl,
                          const QString& fallbackImageUrl = QString());
    QString imageCacheDir() const;
    QString keptPhotoDir() const;
    QString scanPhotoDir() const { return keptPhotoDir() + QStringLiteral("/scans"); }
    QString keptPhotoPath(const QString& key) const;

    QNetworkAccessManager* m_networkManager = nullptr;  // Non-owning
    QString m_visualizerBaseUrl;
    QString m_archiveBaseUrl;

    QTimer m_canonicalDebounceTimer;
    QString m_pendingCanonicalQuery;
    QPointer<QNetworkReply> m_activeCanonicalReply;
    QString m_activeCanonicalQuery;

    // Keyed by normalized query.
    QHash<QString, QVariantList> m_canonicalCache;

    // Directory override (tests), then the one-attempt-per-session guards that
    // keep failed resolutions from retrying every view.
    QString m_imageCacheDir;
    QSet<QString> m_imageAttempted;
    QSet<QString> m_linkAttempted;
    QSet<QString> m_linkRecoveryInFlight;
    QHash<QString, QString> m_recoveredLinkById;
    // Both guards ask "have we already asked THIS question", and the question
    // is about a URL, not a bag: keyed on the id alone they also refuse a
    // different URL on the same bag, which is exactly what a revert or an
    // accepted AI suggestion produces. `linkGuardKey` builds the composite.
    QSet<QString> m_linkValidated;   // validateBagLink: one GET per (id, url) per session
    QSet<QString> m_linkValidationInFlight;
    QSet<QString> m_archiveAttempted;  // queryArchiveSnapshot: one query per (id, url) per session
    static QString linkGuardKey(const QString& canonicalId, const QString& url) {
        // Neither an id nor an http(s) URL contains a newline, so no two
        // distinct inputs share a key.
        return canonicalId + QLatin1Char('\n') + url.trimmed();
    }

    // Session-lifetime.
    QHash<QString, QString> m_linkStateByUrl;
    QSet<QString> m_linkStateInFlight;
    QStringList m_linkStateQueued;
    QSet<QString> m_linkStateUnresolvable;  // asked, no verdict — do not ask again this session
    // Ids whose image resolution is waiting on link recovery (legacy blobs).
    QSet<QString> m_imageAwaitingLink;
};
