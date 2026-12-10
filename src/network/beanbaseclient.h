#pragma once
#include "ai/operationlog.h"
#include "core/beanimagekey.h"

#include <QObject>
#include <QString>
#include <QHash>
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
class Settings;

// Client for bean lookup via Visualizer's official canonical search API (keyless
// — see search()). The returned `id` is Visualizer's canonical UUID, the
// identity we store locally AND send back on shot PATCH so the same bag id lands
// in both systems.
//
// Endpoint (base https://visualizer.coffee — open-source miharekar/visualizer,
// Api::CanonicalCoffeeBagsController, unauthenticated, documented in openapi.yaml):
//   GET /api/canonical_coffee_bags?q=…
// The response carries every descriptive field per result, so search is a SINGLE
// request — there is no second enrichment round-trip (fetchCanonicalDetails
// re-emits the attributes already on the entry).
//
// The 350 ms debounce is plain type-ahead coalescing with a session-lifetime
// response cache; together they keep usage within the API's rate limit
// (50 req/min per IP, 200/10 min).
class BeanBaseClient : public QObject {
    Q_OBJECT

    // Compile-time QML registration, so qmllint, qmlcachegen and the language server can
    // follow MainController's property through to this class. A runtime qmlRegister* call is
    // invisible to all three. Full rationale in src/controllers/maincontroller.h.
    QML_ELEMENT
    QML_UNCREATABLE("BeanBaseClient is created in C++ and reached via MainController")

public:
    explicit BeanBaseClient(QNetworkAccessManager* networkManager,
                            Settings* settings, QObject* parent = nullptr);

    // UI search path (the Beans-page bar): Visualizer's canonical search API.
    // Keyless, substring + multi-word matching, and the returned `id` is
    // Visualizer's canonical UUID — the identity we store locally AND send back
    // on shot PATCH (`shot[canonical_coffee_bag_id]`) so the same bag id lands in
    // both systems. Results arrive via searchResults(query, entries) with
    // {id, visualizerCanonicalId, source:"visualizer", roasterName, roastName,
    // canonicalRoasterId} plus the descriptive blob (degree, origin, region,
    // producer, variety, process, harvest, tastingNotes, elevation). Debounced
    // 350 ms, latest-wins, session-cached (debounce + cache keep usage under the
    // endpoint's 50 req/min limit).
    Q_INVOKABLE void search(const QString& query);

    // Post-pick attribute enrichment. The search response already carried every
    // descriptive field on the entry, so this is a local re-emit — NO network
    // round-trip: it pulls the blob keys off `entry` and emits
    // canonicalDetails(canonicalId, attrs) on a later event-loop turn (so a
    // consumer that connects after invoking it still gets the signal). Silent
    // when the entry has no descriptive values — enrichment is best-effort.
    Q_INVOKABLE void fetchCanonicalDetails(const QVariantMap& entry);

    // --- Bag image file cache (pixels never enter the database) ---
    // The canonical DB has no image column, but entries generally carry the
    // roaster's product-page URL. ensureBagImage() resolves a bag photo
    // best-effort: product page → og:image meta tag → download → file in the
    // app cache directory keyed by canonical id (size-capped, oldest-first
    // eviction by write time; evictable and re-resolvable, so it is a cache,
    // not data). When productUrl is empty (a blob linked before `link` was
    // captured, or an entry the API served without a url), the URL is first
    // recovered by re-searching the canonical API by roastName and matching
    // the id — the recovered URL is announced via bagLinkRecoveryFinished so
    // BagLinkController can backfill the blob. One attempt per canonical id per app
    // session; silent on every failure path (no og:image, network error, page
    // gone) — consumers keep their placeholder; only local disk faults warn.
    // Emits bagImageReady(canonicalId, filePath) on success, and re-emits it
    // (deferred) when the file already exists.
    Q_INVOKABLE QString bagImagePath(const QString& canonicalId) const;
    // The cache key for a bag's photo: its canonical id when linked (every bag
    // on that bean shares the photo), else "bag-<rowid>"; empty for an unsaved
    // bag. The one place this rule lives — QML calls bagImageKey().
    static QString imageKeyFor(qint64 bagId, const QString& beanBaseId)
    {
        return BeanImageKey::forBag(bagId, beanBaseId);
    }
    Q_INVOKABLE QString bagImageKey(qint64 bagId, const QString& beanBaseId) const
    {
        return imageKeyFor(bagId, beanBaseId);
    }
    Q_INVOKABLE void ensureBagImage(const QString& canonicalId,
                                    const QString& roastName,
                                    const QString& productUrl);
    // Cache-only: emits bagImageReady (deferred) when the file exists, and
    // nothing otherwise. Never touches the network.
    void lookupBagImage(const QString& canonicalId);
    // The user edited the bag's product URL: re-resolve from the new URL,
    // overwriting the cached image (add-bag-detail-editing). ensureBagImage()
    // alone would take its cache-hit branch and keep serving the stale pixels.
    //
    // Resolve-THEN-swap: the old file stays in place until the new bytes land
    // (downloadBagImage commits through QSaveFile, which replaces the target
    // atomically — and, unlike QFile::rename, will replace one that already
    // exists, which is what keeping the old file requires). Evicting
    // up front left the bag with NO photo for the length of a network round
    // trip, which a consumer that re-reads immediately — the web /beans grid
    // reloads the instant the save returns — renders as the photo vanishing on
    // save, and permanently if the new page has no og:image. A stale photo is
    // the lesser wrong, and it is what the user already had.
    Q_INVOKABLE void refreshBagImage(const QString& canonicalId,
                                     const QString& roastName,
                                     const QString& productUrl);
    // Recover the product URL for a blob that lacks `link`, independent of the
    // image state (a bag whose image is already cached still needs its reorder
    // URL). Re-searches the canonical API by roastName, matches the id, and
    // always ends in bagLinkRecoveryFinished (an empty link on a miss). One
    // attempt per id per session. ensureBagImage routes its legacy branch through this.
    Q_INVOKABLE void recoverBagLink(const QString& canonicalId, const QString& roastName);

    // Validate a bag's stored product URL once (pick-time). Follows redirects
    // and reports the outcome so the consumer can persist "the right data":
    //   • 200 (incl. via redirect) → bagLinkResolved(id, finalUrl): a stale
    //     Shopify handle alias is normalized to the durable canonical URL.
    //   • confirmed 404/410        → the Internet Archive is asked for a
    //     capture. A hit is bagLinkArchived(id, snapshotUrl), which becomes the
    //     bag's link; a confirmed no-capture is bagLinkDead(id), on which the
    //     consumer clears the dead link (and marks it so recovery never re-adds
    //     the same dead URL from the canonical API); an archive fault is
    //     neither, so a later session retries.
    //   • transient error (timeout/DNS/5xx) → neither, so it can retry later.
    // One GET per (canonical id, url) per session; BagCard additionally gates on a
    // persisted linkChecked marker so it is genuinely once-per-bag, not a
    // per-view probe. Independent of the image cache, so previewing a result
    // (which caches the photo) can't cause the validation to be skipped.
    Q_INVOKABLE void validateBagLink(const QString& canonicalId, const QString& productUrl);

    // Ask the Internet Archive for a capture of a URL already known to be
    // dead, and emit bagLinkArchived when it has one. Used two ways: by
    // validateBagLink's 404/410 arm before it gives up, and directly by a bag
    // already stamped linkDead whose pristine `canonical` snapshot still names
    // the original URL. Never called for a live URL — no URL reaches the
    // archive until the roaster has been asked first.
    //
    // Silent unless it finds a capture: this entry point only ever UPGRADES a
    // link. The bag is already marked dead by the 404 that sent it here, so a
    // miss and an archive failure need not be told apart — which is just as
    // well, since the availability API answers both with the same empty
    // envelope.
    Q_INVOKABLE void lookupArchivedLink(const QString& canonicalId, const QString& productUrl);

    // --- Link state, for ordering Bean Base search results ---
    // Three states plus "unknown": "live" (the URL answers), "archived" (it is
    // gone but the Internet Archive has a capture), "none" (gone with no
    // capture, or no URL at all). "unknown" means not yet resolved, and orders
    // as live so results appear at once and only ever sink as answers arrive.
    // Session-cached per URL, so repeating a search costs nothing.
    Q_INVOKABLE QString linkState(const QString& url) const;
    // Resolve a URL's state, answering through linkStateResolved. A state
    // already known is answered without a request. Bounded: at most
    // kMaxLinkProbesInFlight run at once, the rest queue. An empty or non-http
    // URL is ignored and gets no answer.
    Q_INVOKABLE void probeLinkState(const QString& url);
    // Drop probes queued for a superseded result set (see the definition).
    Q_INVOKABLE void cancelQueuedLinkProbes();

    // Parse of the availability API's answer: the snapshot URL for a usable
    // capture, empty otherwise. `ok` distinguishes a well-formed answer (a
    // real miss) from an unparseable one (an archive fault) — the two must not
    // be conflated. Static + public for tests.
    static QString parseArchiveSnapshot(const QByteArray& json, bool* ok = nullptr);

    // Whether a URL points into the Wayback Machine. Recovery is terminal, so
    // an already-archived link is neither re-probed nor re-recovered. `host`
    // exists so a test can point the whole archive at a local server; every
    // production caller takes the default.
    static bool isArchiveUrl(const QString& url, const QString& host = archiveSnapshotHost());

    // Whether a failed page fetch is worth asking the archive about. Pure and
    // public because a plain-HTTP loopback stub cannot reach this decision:
    // parseArchiveSnapshot upgrades a capture URL to https, so the retry never
    // lands on the stub and `status` short-circuits the gate before the caller's
    // own flag is read — which made the network form of this test unfailable.
    static bool archiveRetryApplies(int httpStatus, bool archiveFallback);

    // The `id_` form of a snapshot URL: the ORIGINAL page bytes, with no
    // archive toolbar and no URL rewriting, so og:image already names the
    // roaster's own asset and the extraction text carries no archive chrome.
    // Returns the input unchanged when it is not a snapshot URL or already
    // carries a modifier. Static + public for tests.
    static QString archiveRawForm(const QString& snapshotUrl,
                                  const QString& host = archiveSnapshotHost());
    // The `im_` form for an asset: what the archive holds for `assetUrl` as
    // captured alongside `snapshotUrl`. The fallback for when the roaster's
    // own copy of the asset is gone. Empty when snapshotUrl is not a snapshot.
    static QString archiveAssetForm(const QString& snapshotUrl, const QString& assetUrl,
                                    const QString& host = archiveSnapshotHost());

    // The Wayback host snapshot URLs live on. A test seam only: it is a
    // process-wide default rather than per-instance because the three helpers
    // above are static, and they are static because they are pure string
    // rewrites the tests exercise directly.
    static QString archiveSnapshotHost();
    static void setArchiveSnapshotHost(const QString& host);

    // --- Blob edit helpers (add-bag-detail-editing) ---
    // Thin QML bridges over the header-only BeanBaseBlob helpers so the bag
    // editor and MCP bag action=update share ONE merge/revert implementation. Pure
    // string→string; no instance state.
    Q_INVOKABLE static QString mergeBeanDetails(const QString& blob, const QVariantMap& edits);
    Q_INVOKABLE static QString mergeEditorDetails(const QString& blob, const QVariantMap& details,
                                                  const QString& roasterName, const QString& coffeeName,
                                                  const QString& roastLevel);
    Q_INVOKABLE static QString revertToCanonical(const QString& blob);
    // Write `link` and drop the marks describing whatever URL it replaces —
    // see BeanBaseBlob::setBlobLink for why. A writer that is SETTING the marks
    // wants blobWithLinkVerdict below instead; between them they are every path
    // that writes `link`.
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
    // Apply AI-extracted page values to a blob: fill empty fields, correct
    // values that came from Bean Base, never touch a value the user typed. See
    // BeanBaseBlob::applyExtraction.
    // `current` carries the caller's own live values where they are not in the
    // blob yet (the bag editor's form fields); keys absent from it fall back to
    // the blob. Returns {"blob", "applied", "corrections"}.
    Q_INVOKABLE static QVariantMap applyExtraction(const QString& blob,
                                                   const QVariantMap& extracted,
                                                   const QVariantMap& current = {});

    // Fetch a roaster product page and reduce it to plain text for the
    // "Get info" AI extraction — the same reduction Visualizer's scraper
    // performs (drop script/style/svg/img, strip tags, squish). Follows
    // redirects; emits pageTextReady/pageTextFailed.
    Q_INVOKABLE QString fetchPageText(const QString& url, qint64 bagId = 0);
    // Ends only the diagnostic narrative when the consumer stops waiting. It
    // deliberately leaves the existing network/cancellation policy in charge.
    Q_INVOKABLE void abandonPageOperation(const QString& operationId);
    // The HTML -> squished-plain-text reduction. Static + public for tests.
    static QString extractPageText(const QByteArray& html);

    // The product photo URL in product-page HTML: og:image (property= or name=,
    // og:image:secure_url variant, either attribute order), else the first
    // schema.org Product image in JSON-LD. Protocol-relative URLs become https;
    // empty when absent or not an absolute http(s) URL. Static + public for tests.
    static QString extractProductImage(const QByteArray& html);

    // Stage-2 extraction photo (add-recipe-wizard-tea): the model returned
    // the product photo's URL directly (no og:image on JS-rendered shops).
    // Downloads it into the same cache the og:image pipeline fills; a cache
    // hit is left alone. Emits bagImageReady on success like every other path.
    Q_INVOKABLE void cacheBagImageFromUrl(const QString& imageKey, const QString& imageUrl);
    // Same, but REPLACES an existing cache entry. cacheBagImageFromUrl lets a
    // cache hit win, which is right when warming a bag that has no photo yet
    // and wrong when the user just changed the product URL — the cached pixels
    // describe the old page and the stage-2 photo is the only one this shop
    // will ever yield (an SPA has no og:image to re-scrape). The write itself
    // is atomic, so the old photo survives until the new bytes land.
    Q_INVOKABLE void replaceBagImageFromUrl(const QString& imageKey, const QString& imageUrl);
    // A photo the user imported (a staged upload file) becomes the bag's photo
    // under `key`, replacing any cached one. `done` gets "" or a reason
    // ("invalidImage", "writeFailed", "invalidRequest"); keepAlive is held until then.
    void storeBagImageFile(const QString& key, const QString& filePath,
                           std::shared_ptr<void> keepAlive,
                           std::function<void(const QString&)> done);

    // Test seam: redirect requests at a local fake server. Production code
    // never calls this; the default is the live service.
    void setVisualizerBaseUrl(const QString& baseUrl) { m_visualizerBaseUrl = baseUrl; }
    // Test seam: the Internet Archive availability API's host.
    void setArchiveBaseUrl(const QString& baseUrl) { m_archiveBaseUrl = baseUrl; }
    // Test seam: cache directory override (default: CacheLocation/bagimages);
    // added photos then go to its "kept" subfolder.
    void setImageCacheDir(const QString& dir) { m_imageCacheDir = dir; }

    // Parses the /api/canonical_coffee_bags JSON ({data:[…]}) into entries:
    // {id, visualizerCanonicalId, source:"visualizer", roasterName (from
    // canonical_roaster_name), roastName (from name), canonicalRoasterId} plus
    // the descriptive blob, remapping Visualizer column names onto our blob keys
    // (roast_level→degree, country→origin, farmer→producer, processing→process,
    // harvest_time→harvest, tasting_notes→tastingNotes; region/variety/elevation
    // kept). Empty/null values are dropped. Static + public for tests; degrades
    // to an empty list on malformed JSON (parsedOk reports parse success).
    static QVariantList parseCanonicalCoffeeBags(const QByteArray& json, bool* parsedOk = nullptr);

signals:
    // query is echoed back so a consumer can discard stale results.
    void searchResults(const QString& query, const QVariantList& entries);
    // status tokens ("network" | "parse" | "superseded" | "responseTooLarge")
    // that the QML layer maps to a localized string.
    void searchFailed(const QString& query, const QString& status);

    // Best-effort attribute enrichment for a previously selected entry.
    void canonicalDetails(const QString& canonicalId, const QVariantMap& attrs);

    // A bag photo landed in (or already existed in) the file cache.
    void bagImageReady(const QString& canonicalId, const QString& filePath);
    // "Get info" page fetch (add-bag-detail-editing): the product page's
    // plain text (tags stripped, whitespace squished, length-capped), ready
    // for AI extraction. url is echoed back so stale results are discardable.
    void pageTextReady(const QString& url, const QString& text, const QString& operationId);
    void pageTextFailed(const QString& url, const QString& error, const QString& operationId);
    // recoverBagLink() ended; `link` is the recovered product URL, empty on a
    // miss. BagLinkController backfills the stored blob from it.
    void bagLinkRecoveryFinished(const QString& canonicalId, const QString& link);
    // Emitted beside it on a hit. Nothing in the app listens.
    void bagLinkRecovered(const QString& canonicalId, const QString& link);

    // Outcome of validateBagLink(). resolved carries the final URL the stored
    // link resolved to (following redirects) — equal to the input when nothing
    // changed, so the consumer can stamp "checked" without a rewrite; dead
    // fires only on a confirmed 404/410 so the consumer clears the link.
    void bagLinkResolved(const QString& canonicalId, const QString& link);
    void bagLinkDead(const QString& canonicalId);
    // Completion includes transient faults that intentionally have no verdict.
    void bagLinkValidationFinished(const QString& canonicalId);
    // Completion for the explicit lookupArchivedLink() path. An empty
    // snapshot never changes bag data, but the caller can release its waiter.
    void bagArchiveLookupFinished(const QString& canonicalId, const QString& snapshotUrl,
                                  bool answered);

    // The dead link had a capture: `link` is the snapshot URL, which becomes
    // the bag's link. Distinct from bagLinkRecovered, whose consumer ignores it
    // when the blob already holds a link — which is exactly the state here, the
    // dead URL still being in the blob at that moment.
    void bagLinkArchived(const QString& canonicalId, const QString& link);

    // A probed URL's state settled: "live", "archived", "none", or "unknown"
    // when the probe reached no verdict. Every probeLinkState() call for an
    // http(s) URL is answered — a consumer waiting on this must never be left
    // waiting — though calls made while one probe runs share its answer.
    // "unknown" is reported as itself rather than as "none", because an
    // inconclusive probe is not evidence that a page is gone.
    void linkStateResolved(const QString& url, const QString& state);

private:
#ifdef DECENZA_TESTING
    friend class tst_BeanSearchService;
    friend class tst_BeanBaseClient;
#endif
    void doSendCanonicalSearch(const QString& query);
    // Shared body of ensureBagImage/refreshBagImage. force=true skips the
    // cached-file short-circuit and the once-per-session attempt guard, so a
    // refresh actually re-fetches where an ensure would no-op.
    void startBagImageResolve(const QString& canonicalId, const QString& roastName,
                              const QString& productUrl, bool force);
    void fetchProductPage(const QString& canonicalId, const QString& productUrl);
    void emitCachedImage(const QString& canonicalId, const QString& path);
    // Shared body of the archive entry points. `done(snapshot, answered)`: a
    // non-empty snapshot is a hit; empty with answered=true is the API's own
    // "nothing here"; empty with answered=false means it never answered.
    //
    // `answered` is honest but nearly unusable for a verdict: archive.org
    // returns the same empty `archived_snapshots` envelope for a URL it never
    // archived and for one it cannot look up right now. Only the extraction
    // log still reads it, to say which of the two it looked like. No caller
    // decides a bag's fate on it — the link check's own 404 does that.
    void queryArchiveSnapshot(const QString& canonicalId, const QString& productUrl,
                              std::function<void(const QString&, bool)> done);
    // The availability request itself, with no guard of its own. Three callers
    // gate it differently and ask the same question: queryArchiveSnapshot once
    // per (bag, url), the link-state probe once per url, and the extraction
    // fallback not at all — a user who presses Get info twice asked twice.
    void fetchArchiveAvailability(const QString& productUrl,
                                  std::function<void(const QString&, bool)> done,
                                  const AIOperationLog::Ptr& operation = {});
    void fetchArchiveAvailabilityAttempt(const QString& productUrl,
                                         std::function<void(const QString&, bool)> done,
                                         const AIOperationLog::Ptr& operation, int retriesLeft);
    // The page-text GET itself. `reportUrl` is what the signals echo, so the
    // caller matches on the URL it asked for however the fetch was redirected
    // through the archive. `archiveFallback` is false on the retry, which is
    // what bounds the recursion at one extra fetch.
    // For the log: who refused a 403/429 and over which connection.
    static QString blockedReplyDetails(QNetworkReply* reply, const QByteArray& body);
    void failBlockedPage(const QString& reportUrl, const AIOperationLog::Ptr& operation);
    void requestPageText(const QString& fetchUrl, const QString& reportUrl, bool archiveFallback,
                         bool originBlocked, const AIOperationLog::Ptr& operation);
    void answerLinkStateLater(const QString& url);
    static QNetworkReply* deleteWhenFinished(QNetworkReply* reply);
    void startLinkStateProbe(const QString& url, bool useGet);
    void finishLinkStateProbe(const QString& url, const QString& state);
    // fallbackImageUrl is tried whenever the first URL yields nothing usable
    // (unreachable, empty, oversized, or not a picture) — the archive's own
    // copy of an asset whose roaster-hosted original is gone. Empty for every
    // non-archived page, which is the common case.
    void writeBagImage(const QString& key, const QByteArray& bytes);
    static bool writeBagImageFile(const QByteArray& bytes, const QString& dir, const QString& path, bool evict);
    void downloadBagImage(const QString& canonicalId, const QString& imageUrl,
                          const QString& fallbackImageUrl = QString());
    QString imageCacheDir() const;
    QString keptPhotoDir() const;
    QString keptPhotoPath(const QString& key) const;

    QNetworkAccessManager* m_networkManager = nullptr;  // Non-owning
    QString m_visualizerBaseUrl;
    QString m_archiveBaseUrl;

    // Canonical (Visualizer) debounce state — coalesces type-ahead; see search().
    QTimer m_canonicalDebounceTimer;
    QString m_pendingCanonicalQuery;
    QPointer<QNetworkReply> m_activeCanonicalReply;
    QString m_activeCanonicalQuery;  // Query of the in-flight canonical reply.

    // Session cache: normalized query -> parsed entries.
    QHash<QString, QVariantList> m_canonicalCache;

    // Image cache state: directory override (tests) and the one-attempt-per-
    // session guards that keep failed resolutions from retrying every view.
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
        // Canonical ids are UUIDs and urls are http(s), so neither part can
        // contain the separator and no two distinct inputs share a key.
        return canonicalId + QLatin1Char('\n') + url.trimmed();
    }

    // Link state per URL, for result ordering. Session-lifetime.
    QHash<QString, QString> m_linkStateByUrl;
    QSet<QString> m_linkStateInFlight;
    QStringList m_linkStateQueued;
    QSet<QString> m_linkStateUnresolvable;  // asked, no verdict — do not ask again this session
    // Ids whose image resolution is waiting on link recovery (legacy blobs).
    QSet<QString> m_imageAwaitingLink;
};
