#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QDateTime>
#include <QFile>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>
#include "backgroundimagecatalog.h"

class Settings;
class QTemporaryDir;
class ProfileStorage;

// Media type for catalog items
enum class MediaType {
    Video,
    Image
};

// Represents a video category from the categories manifest
struct VideoCategory {
    QString id;
    QString name;

    bool isValid() const { return !id.isEmpty(); }
};

// Represents a single media item from the catalog (video or image)
struct VideoItem {
    int id = 0;
    MediaType type = MediaType::Video;
    QString path;           // Relative path (e.g., "1234567_Author_30s.mp4" or "7654321_Author.jpg")
    QString originalName;   // Personal upload name; independent of its stored file path
    QString absoluteUrl;    // Full URL if provided directly
    int durationSeconds = 0;  // For videos; images use global setting
    QString author;
    QString authorUrl;
    QString sourceUrl;      // Pexels URL or other source
    QString sha256;
    qint64 bytes = 0;

    bool isValid() const { return !path.isEmpty() || !absoluteUrl.isEmpty(); }
    bool isImage() const { return type == MediaType::Image; }
    bool isVideo() const { return type == MediaType::Video; }
};

// Represents a cached video file
struct CachedVideo {
    QString localPath;
    QString sha256;
    qint64 bytes = 0;
    QDateTime lastAccessed;
    int catalogId = 0;
};

// Internal-only description for ShotServer. The opaque ticket is the only
// identifier sent to QML; the resolved local path never crosses QtRO.
struct ScreensaverMediaTicket {
    QString path;
    QString contentType;
    qint64 size = 0;
    bool personal = false;
};

class ScreensaverVideoManager : public QObject, public BackgroundImageCatalog {
    Q_OBJECT

    // Catalog state
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QString catalogUrl READ catalogUrl WRITE setCatalogUrl NOTIFY catalogUrlChanged)
    Q_PROPERTY(bool isRefreshing READ isRefreshing NOTIFY isRefreshingChanged)
    Q_PROPERTY(QDateTime lastUpdatedUtc READ lastUpdatedUtc NOTIFY catalogUpdated)
    Q_PROPERTY(int itemCount READ itemCount NOTIFY catalogUpdated)

    // Category state
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString selectedCategoryId READ selectedCategoryId WRITE setSelectedCategoryId NOTIFY selectedCategoryIdChanged)
    Q_PROPERTY(QString selectedCategoryName READ selectedCategoryName NOTIFY selectedCategoryIdChanged)
    Q_PROPERTY(bool isFetchingCategories READ isFetchingCategories NOTIFY isFetchingCategoriesChanged)

    // Cache state
    Q_PROPERTY(bool cacheEnabled READ cacheEnabled WRITE setCacheEnabled NOTIFY cacheEnabledChanged)
    Q_PROPERTY(bool streamingFallbackEnabled READ streamingFallbackEnabled WRITE setStreamingFallbackEnabled NOTIFY streamingFallbackEnabledChanged)
    Q_PROPERTY(qint64 cacheUsedBytes READ cacheUsedBytes NOTIFY cacheUsedBytesChanged)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY downloadProgressChanged)
    Q_PROPERTY(bool isDownloading READ isDownloading NOTIFY isDownloadingChanged)

    // Current video info (for credits display)
    Q_PROPERTY(QString currentVideoAuthor READ currentVideoAuthor NOTIFY currentVideoChanged)
    Q_PROPERTY(QString currentVideoSourceUrl READ currentVideoSourceUrl NOTIFY currentVideoChanged)
    Q_PROPERTY(bool currentItemIsImage READ currentItemIsImage NOTIFY currentVideoChanged)
    Q_PROPERTY(QString currentMediaDate READ currentMediaDate NOTIFY currentVideoChanged)

    // Image display settings
    Q_PROPERTY(int imageDisplayDuration READ imageDisplayDuration WRITE setImageDisplayDuration NOTIFY imageDisplayDurationChanged)

    // Credits list for all videos
    Q_PROPERTY(QVariantList creditsList READ creditsList NOTIFY catalogUpdated)

    // Personal media state
    Q_PROPERTY(int personalMediaCount READ personalMediaCount NOTIFY personalMediaChanged)
    Q_PROPERTY(bool hasPersonalMedia READ hasPersonalMedia NOTIFY personalMediaChanged)
    Q_PROPERTY(bool isPersonalCategory READ isPersonalCategory NOTIFY selectedCategoryIdChanged)
    Q_PROPERTY(bool showDateOnPersonal READ showDateOnPersonal WRITE setShowDateOnPersonal NOTIFY showDateOnPersonalChanged)

    // Screensaver type (videos, pipes, etc.)
    Q_PROPERTY(QString screensaverType READ screensaverType WRITE setScreensaverType NOTIFY screensaverTypeChanged)
    Q_PROPERTY(QStringList availableScreensaverTypes READ availableScreensaverTypes CONSTANT)
    Q_PROPERTY(double pipesSpeed READ pipesSpeed WRITE setPipesSpeed NOTIFY pipesSpeedChanged)
    Q_PROPERTY(double pipesCameraSpeed READ pipesCameraSpeed WRITE setPipesCameraSpeed NOTIFY pipesCameraSpeedChanged)

    // Screen dimming (after delay)
    Q_PROPERTY(int dimPercent READ dimPercent WRITE setDimPercent NOTIFY dimPercentChanged)
    Q_PROPERTY(int dimDelayMinutes READ dimDelayMinutes WRITE setDimDelayMinutes NOTIFY dimDelayMinutesChanged)

    // Flip clock settings
    Q_PROPERTY(bool flipClockUse3D READ flipClockUse3D WRITE setFlipClockUse3D NOTIFY flipClockUse3DChanged)

    // Shot map settings
    Q_PROPERTY(QString shotMapShape READ shotMapShape WRITE setShotMapShape NOTIFY shotMapShapeChanged)
    Q_PROPERTY(QString shotMapTexture READ shotMapTexture WRITE setShotMapTexture NOTIFY shotMapTextureChanged)
    Q_PROPERTY(bool shotMapShowClock READ shotMapShowClock WRITE setShotMapShowClock NOTIFY shotMapShowClockChanged)
    Q_PROPERTY(bool shotMapShowProfiles READ shotMapShowProfiles WRITE setShotMapShowProfiles NOTIFY shotMapShowProfilesChanged)
    Q_PROPERTY(bool shotMapShowTerminator READ shotMapShowTerminator WRITE setShotMapShowTerminator NOTIFY shotMapShowTerminatorChanged)

    // Show clock settings (per screensaver type)
    Q_PROPERTY(bool videosShowClock READ videosShowClock WRITE setVideosShowClock NOTIFY videosShowClockChanged)
    Q_PROPERTY(bool pipesShowClock READ pipesShowClock WRITE setPipesShowClock NOTIFY pipesShowClockChanged)
    Q_PROPERTY(bool attractorShowClock READ attractorShowClock WRITE setAttractorShowClock NOTIFY attractorShowClockChanged)

    // Overlay items — global, shared across every background (Clock above is the
    // one legacy exception that stays per-type). Water Level/Shot Plan/Battery
    // render in a compact row using the same item components as the persistent
    // StatusBar (icon+value for Water Level/Battery, a text sentence for Shot
    // Plan); the Link Button opens a URL without waking the machine.
    Q_PROPERTY(bool overlayShowWaterLevel READ overlayShowWaterLevel WRITE setOverlayShowWaterLevel NOTIFY overlayShowWaterLevelChanged)
    Q_PROPERTY(bool overlayShowShotPlan READ overlayShowShotPlan WRITE setOverlayShowShotPlan NOTIFY overlayShowShotPlanChanged)
    Q_PROPERTY(bool overlayShowBattery READ overlayShowBattery WRITE setOverlayShowBattery NOTIFY overlayShowBatteryChanged)
    Q_PROPERTY(bool overlayLinkButtonEnabled READ overlayLinkButtonEnabled WRITE setOverlayLinkButtonEnabled NOTIFY overlayLinkButtonEnabledChanged)
    Q_PROPERTY(QString overlayLinkButtonLabel READ overlayLinkButtonLabel WRITE setOverlayLinkButtonLabel NOTIFY overlayLinkButtonLabelChanged)
    Q_PROPERTY(QString overlayLinkButtonUrl READ overlayLinkButtonUrl WRITE setOverlayLinkButtonUrl NOTIFY overlayLinkButtonUrlChanged)

    // Hardware video decoder availability (false when only emulator/software decoders found)
    Q_PROPERTY(bool hasHardwareVideoDecoder READ hasHardwareVideoDecoder CONSTANT)

    // Rate limiting (after cache clear)
    Q_PROPERTY(bool isRateLimited READ isRateLimited NOTIFY rateLimitedChanged)
    Q_PROPERTY(int rateLimitMinutesRemaining READ rateLimitMinutesRemaining NOTIFY rateLimitedChanged)

    // Whether the screensaver page is currently shown. QML writes true when
    // entering goToScreensaver() and false when waking. Observed by C++
    // subsystems that want to throttle background work while the user is away
    // (e.g. BLE scan-reconnect loops for absent scale / refractometer, which
    // otherwise keep the radio busy and have nothing useful to do during the
    // unattended hours).
    Q_PROPERTY(bool screensaverActive READ screensaverActive WRITE setScreensaverActive NOTIFY screensaverActiveChanged)

public:
    explicit ScreensaverVideoManager(QNetworkAccessManager* networkManager, Settings* settings, ProfileStorage* profileStorage, QObject* parent = nullptr);
    ~ScreensaverVideoManager();
    QNetworkAccessManager* networkAccessManager() const { return m_networkManager; }

    // Property getters
    bool enabled() const { return m_enabled; }
    QString catalogUrl() const { return m_catalogUrl; }
    bool isRefreshing() const { return m_isRefreshing; }
    QDateTime lastUpdatedUtc() const { return m_lastUpdatedUtc; }
    int itemCount() const { return static_cast<int>(m_catalog.size()); }

    // Category getters
    QVariantList categories() const;
    QString selectedCategoryId() const { return m_selectedCategoryId; }
    QString selectedCategoryName() const;
    bool isFetchingCategories() const { return m_isFetchingCategories; }

    bool cacheEnabled() const { return m_cacheEnabled; }
    bool streamingFallbackEnabled() const { return m_streamingFallbackEnabled; }
    qint64 cacheUsedBytes() const { return m_cacheUsedBytes; }
    double downloadProgress() const { return m_downloadProgress; }
    bool isDownloading() const { return m_isDownloading; }

    QString currentVideoAuthor() const { return m_currentVideoAuthor; }
    QString currentVideoSourceUrl() const { return m_currentVideoSourceUrl; }
    bool currentItemIsImage() const { return m_currentItemIsImage; }
    QString currentMediaDate() const { return m_currentMediaDate; }
    int imageDisplayDuration() const { return m_imageDisplayDuration; }

    QVariantList creditsList() const;

    // Personal media getters
    int personalMediaCount() const { return static_cast<int>(m_personalCatalog.size()); }
    bool hasPersonalMedia() const { return !m_personalCatalog.isEmpty(); }
    QString personalMediaDirectory() const { return m_cacheDir + "/personal"; }
    bool isPersonalCategory() const { return m_selectedCategoryId == "personal"; }
    bool showDateOnPersonal() const { return m_showDateOnPersonal; }

    // Screensaver type
    QString screensaverType() const { return m_screensaverType; }
    QStringList availableScreensaverTypes() const { return {"disabled", "videos", "pipes", "flipclock", "attractor", "shotmap"}; }
    int dimPercent() const { return m_dimPercent; }
    int dimDelayMinutes() const { return m_dimDelayMinutes; }
    double pipesSpeed() const { return m_pipesSpeed; }
    double pipesCameraSpeed() const { return m_pipesCameraSpeed; }
    bool flipClockUse3D() const { return m_flipClockUse3D; }
    bool videosShowClock() const { return m_videosShowClock; }
    bool pipesShowClock() const { return m_pipesShowClock; }
    bool attractorShowClock() const { return m_attractorShowClock; }
    QString shotMapShape() const { return m_shotMapShape; }
    QString shotMapTexture() const { return m_shotMapTexture; }
    bool shotMapShowClock() const { return m_shotMapShowClock; }
    bool shotMapShowProfiles() const { return m_shotMapShowProfiles; }
    bool shotMapShowTerminator() const { return m_shotMapShowTerminator; }

    bool overlayShowWaterLevel() const { return m_overlayShowWaterLevel; }
    bool overlayShowShotPlan() const { return m_overlayShowShotPlan; }
    bool overlayShowBattery() const { return m_overlayShowBattery; }
    bool overlayLinkButtonEnabled() const { return m_overlayLinkButtonEnabled; }
    QString overlayLinkButtonLabel() const { return m_overlayLinkButtonLabel; }
    QString overlayLinkButtonUrl() const { return m_overlayLinkButtonUrl; }

    // Overlay chips offered for a given screensaver type: excludes "clock" for
    // "flipclock" (redundant — the background already is a clock) and returns
    // an empty list for "disabled" (no overlay when the screen is off).
    Q_INVOKABLE QStringList overlayChipsForType(const QString& type) const;

    // Hardware video decoder detection
    bool hasHardwareVideoDecoder() const;

    // Rate limiting
    bool isRateLimited() const;
    int rateLimitMinutesRemaining() const;

    // Screensaver-active observation (set by QML, read by C++ subsystems)
    bool screensaverActive() const { return m_screensaverActive; }
    void setScreensaverActive(bool active);

    // Property setters
    void setEnabled(bool enabled);
    void setCatalogUrl(const QString& url);
    void setCacheEnabled(bool enabled);
    void setStreamingFallbackEnabled(bool enabled);
    void setSelectedCategoryId(const QString& categoryId);
    void setImageDisplayDuration(int seconds);
    void setShowDateOnPersonal(bool show);
    void setDimPercent(int percent);
    void setDimDelayMinutes(int minutes);
    void setScreensaverType(const QString& type);
    void setPipesSpeed(double speed);
    void setPipesCameraSpeed(double speed);
    void setFlipClockUse3D(bool use3D);
    void setVideosShowClock(bool show);
    void setPipesShowClock(bool show);
    void setAttractorShowClock(bool show);
    void setShotMapShape(const QString& shape);
    void setShotMapTexture(const QString& texture);
    void setShotMapShowClock(bool show);
    void setShotMapShowProfiles(bool show);
    void setShotMapShowTerminator(bool show);
    void setOverlayShowWaterLevel(bool show);
    void setOverlayShowShotPlan(bool show);
    void setOverlayShowBattery(bool show);
    void setOverlayLinkButtonEnabled(bool enabled);
    void setOverlayLinkButtonLabel(const QString& label);
    void setOverlayLinkButtonUrl(const QString& url);

public slots:
    // Screen wake lock (prevents screen from turning off)
    void setKeepScreenOn(bool on);

    // Restore screen brightness (after disabled mode wake)
    void restoreScreenBrightness();

    // Set real screen dimming via platform brightness API (0=no dim, 100=minimum brightness)
    void setScreenDimming(int dimPercent);

    // Category management
    void refreshCategories();

    // Catalog management
    void refreshCatalog();

    // Get next video to play (returns local file URL if cached, or streaming URL)
    QString getNextVideoSource();

    // Select through the canonical manager policy and mint a bounded opaque
    // ticket for serving the selected cached file to a paired browser.
    QVariantMap getNextMediaTicket();
    bool resolveMediaTicket(
        const QString& ticket, ScreensaverMediaTicket* result,
        const QDateTime& nowUtc = QDateTime::currentDateTimeUtc()) const;
    bool markMediaTicketPlayed(const QString& ticket);
    bool markMediaTicketCorrupt(const QString& ticket);
    static constexpr qint64 mediaTicketLifetimeSeconds() { return 24 * 60 * 60; }

    // Mark current video as played (for LRU tracking)
    void markVideoPlayed(const QString& source);

    // Mark a cached video as corrupt / unplayable. Deletes the local file,
    // drops the cache-index entry, and triggers a background re-download so
    // a clean copy is fetched on the next download cycle. No-op if `source`
    // doesn't resolve to a cached catalog video (e.g. personal media, which
    // has its own delete path, or an already-evicted entry).
    void markVideoCorrupt(const QString& source);

    // Cache management
    void clearCache();
    void clearCacheWithRateLimit();  // Clears cache and enables rate limiting
    void startBackgroundDownload();
    void stopBackgroundDownload();

    // Personal media management (called from web upload and backup restore)
    void reloadPersonalMedia();
    bool addPersonalMedia(const QString& filePath, const QString& originalName = QString(), const QDateTime& mediaDate = QDateTime());
    static bool personalMediaTypeForFile(const QString& filePath, MediaType* type = nullptr);
public:
    // adoptPreparedPersonalMedia() accepts a file only from the personal root or
    // from a subdirectory named with one of these prefixes.
    static constexpr QLatin1StringView ImportStagePrefix{".import-"};
    static constexpr QLatin1StringView RestoreStagePrefix{".restore-"};
public slots:
    // A worker's private import stage under personalRoot.
    static std::shared_ptr<QTemporaryDir> createImportStage(const QString& personalRoot);
    // Finalizes a worker-copied file already staged in personalMediaDirectory().
    bool adoptPreparedPersonalMedia(const QString& filePath, const QString& originalName,
                                    const QDateTime& mediaDate = QDateTime(),
                                    int durationSeconds = -1);
    bool hasPersonalMediaWithName(const QString& originalName) const;
    QVariantList getPersonalMediaList() const;
    // Background picker projection. The token is process-secret derived and is
    // valid only while the image remains in the manager's personal/cache roots.
    // `includeLocalPath` is for the native in-process facade only; replicated
    // state always uses the path-free form.
    QVariantList backgroundPickerImages(bool includeLocalPath = false) const override;
    QString resolveBackgroundImageToken(const QString& token) const override;
    QString backgroundImageTokenForPath(const QString& path) const override;
    QObject* ownerObject() const override { return const_cast<ScreensaverVideoManager*>(this); }
    bool backgroundImageCacheEnabled() const override { return cacheEnabled(); }
    void watchBackgroundImageChanges(QObject* context,
                                     std::function<void()> callback) override;
    bool deletePersonalMedia(int mediaId);
    void clearPersonalMedia();

    // Read-only: catalog (stock) images that are already downloaded to disk.
    // Does NOT trigger any download — coverage grows over time as
    // startBackgroundDownload()'s rate-limited queue progresses. Same item
    // shape as getPersonalMediaList() ({id, type, filename, path, bytes,
    // author}) so callers (e.g. the background-image picker) can merge both
    // lists uniformly. Videos are never included.
    QVariantList getCachedCatalogImages() const;

signals:
    void enabledChanged();
    void catalogUrlChanged();
    void isRefreshingChanged();
    void catalogUpdated();
    void catalogError(const QString& message);

    void categoriesChanged();
    void selectedCategoryIdChanged();
    void isFetchingCategoriesChanged();
    void categoriesError(const QString& message);

    void cacheEnabledChanged();
    void streamingFallbackEnabledChanged();
    void cacheUsedBytesChanged();
    void downloadProgressChanged();
    void isDownloadingChanged();

    void currentVideoChanged();
    void videoReady(const QString& localPath);
    void downloadError(const QString& message);
    void imageDisplayDurationChanged();
    void personalMediaChanged();
    void showDateOnPersonalChanged();
    void dimPercentChanged();
    void dimDelayMinutesChanged();
    void screensaverTypeChanged();
    void pipesSpeedChanged();
    void pipesCameraSpeedChanged();
    void flipClockUse3DChanged();
    void videosShowClockChanged();
    void pipesShowClockChanged();
    void attractorShowClockChanged();
    void shotMapShapeChanged();
    void shotMapTextureChanged();
    void shotMapShowClockChanged();
    void shotMapShowProfilesChanged();
    void shotMapShowTerminatorChanged();
    void overlayShowWaterLevelChanged();
    void overlayShowShotPlanChanged();
    void overlayShowBatteryChanged();
    void overlayLinkButtonEnabledChanged();
    void overlayLinkButtonLabelChanged();
    void overlayLinkButtonUrlChanged();
    void rateLimitedChanged();
    void screensaverActiveChanged();

private slots:
    void onCategoriesReplyFinished();
    void onCatalogReplyFinished();
    void onDownloadProgress(qint64 received, qint64 total);
    void onDownloadFinished();
    void processDownloadQueue();

private:
    // Category parsing
    void parseCategories(const QByteArray& data);
    QString buildCatalogUrlForCategory(const QString& categoryId) const;

    // Catalog parsing
    void parseCatalog(const QByteArray& data);
    VideoItem parseVideoItem(const QJsonObject& obj);
    QString derivePathFromLocalPath(const QString& localPath);

    // URL helpers
    QString getBaseUrl() const;
    QString buildVideoUrl(const VideoItem& item) const;

    // Cache management
    void loadCacheIndex();
    // Returns false if the index could not be fully written — callers on the
    // migration path must not repoint m_cacheDir when it fails.
    bool saveCacheIndex();
    void updateCacheUsedBytes();
    QString getCachePath(const VideoItem& item) const;
    bool isVideoCached(const VideoItem& item) const;
    bool verifySha256(const QString& filePath, const QString& expectedHash) const;

    // Download management
    void downloadVideo(const VideoItem& item);
    void queueAllVideosForDownload();

    // Video selection
    int selectNextVideoIndex();
    QString validatedSelectedMediaPath(const QString& source, QString* contentType) const;

    // Storage management
    QString getExternalCachePath() const;
    QString getFallbackCachePath() const;
    void updateCacheDirectory();
    void migrateCacheToExternal();
    // Moves fromRoot/personal into toRoot/personal, merging catalogs. Media whose
    // name is already there, or whose file will not move, stays behind.
    void movePersonalMedia(const QString& fromRoot, const QString& toRoot);

    // Personal media management
    void loadPersonalCatalog();
    void savePersonalCatalog();
    int generatePersonalMediaId() const;
    // Adds media files copied straight into personalMediaDirectory(), preparing
    // each the way an upload is, on a worker thread. Deliberately undocumented:
    // the upload button is the supported path, this only rescues hand copies.
    void adoptUnlistedPersonalMedia();

private:
#ifdef DECENZA_TESTING
    friend class tst_ScreensaverMediaTickets;
    friend class ThemeServiceTest;
    friend class tst_BackupOperationPolicy;
#endif

    Settings* m_settings;
    ProfileStorage* m_profileStorage;
    QNetworkAccessManager* m_networkManager;

    // Category state
    QList<VideoCategory> m_categories;
    QString m_selectedCategoryId;
    bool m_isFetchingCategories = false;
    QNetworkReply* m_categoriesReply = nullptr;

    // Screensaver lifecycle (set by QML in goToScreensaver / wake handlers)
    bool m_screensaverActive = false;

    // Catalog state
    bool m_enabled = true;
    QString m_catalogUrl;
    QString m_lastETag;
    bool m_isRefreshing = false;
    QDateTime m_lastUpdatedUtc;
    QList<VideoItem> m_catalog;
    QNetworkReply* m_catalogReply = nullptr;

    // Cache state
    bool m_cacheEnabled = true;
    bool m_streamingFallbackEnabled = true;
    qint64 m_cacheUsedBytes = 0;
    QString m_cacheDir;
    QByteArray m_backgroundImageTokenSecret;
    QMap<QString, CachedVideo> m_cacheIndex;  // video path -> CachedVideo

    // Download state
    bool m_isDownloading = false;
    double m_downloadProgress = 0.0;
    QList<int> m_downloadQueue;  // List of catalog indices to download
    int m_currentDownloadIndex = -1;
    int m_totalToDownload = 0;   // Total videos to download this session
    int m_downloadedCount = 0;   // Videos downloaded so far this session
    QNetworkReply* m_downloadReply = nullptr;
    QFile* m_downloadFile = nullptr;

    // Playback state
    int m_lastPlayedIndex = -1;
    QString m_currentVideoAuthor;
    QString m_currentVideoSourceUrl;
    QString m_currentMediaDate;
    bool m_currentItemIsImage = false;
    int m_imageDisplayDuration = 10;  // seconds to display each image

    struct TicketEntry {
        ScreensaverMediaTicket media;
        QString managerSource;
        QDateTime createdUtc;
    };
    QHash<QString, TicketEntry> m_mediaTickets;
    QStringList m_mediaTicketOrder;

    // Personal media state
    QList<VideoItem> m_personalCatalog;
    std::shared_ptr<std::atomic_bool> m_personalScanCancelled;
    bool m_personalScanInFlight = false;
    bool m_personalScanAgain = false;
    bool m_showDateOnPersonal = false;

    // Screen dimming
    int m_dimPercent = 0;        // 0 = disabled, 100 = fully black
    int m_dimDelayMinutes = 15;  // 0 = immediate

    // Screensaver type
    QString m_screensaverType = "videos";
    double m_pipesSpeed = 0.5;  // Default to slower speed
    double m_pipesCameraSpeed = 60.0;  // Seconds for full rotation (default 60s)
    bool m_flipClockUse3D = true;  // Default to 3D (perspective) mode
    bool m_videosShowClock = true;  // Default to showing clock on videos
    bool m_pipesShowClock = true;  // Default to showing clock on pipes
    bool m_attractorShowClock = false;
    QString m_shotMapShape = "flat";  // flat, globe
    QString m_shotMapTexture = "dark";  // dark, bright, satellite
    bool m_shotMapShowClock = true;
    bool m_shotMapShowProfiles = true;
    bool m_shotMapShowTerminator = true;

    bool m_overlayShowWaterLevel = false;
    bool m_overlayShowShotPlan = false;
    bool m_overlayShowBattery = false;
    bool m_overlayLinkButtonEnabled = false;
    QString m_overlayLinkButtonLabel;
    QString m_overlayLinkButtonUrl;

    // Rate limiting (after cache clear to prevent S3 abuse)
    QDateTime m_rateLimitedUntil;  // Rate limit active until this time
    QDateTime m_lastDownloadTime;  // When the last video finished downloading
    QTimer* m_rateLimitTimer = nullptr;  // Timer for delayed downloads
    static constexpr int RATE_LIMIT_MINUTES = 3;  // Minutes between downloads when rate limited

    // Constants
    static const QString BASE_URL;
    static const QString CATEGORIES_URL;
    static const QString DEFAULT_CATALOG_URL;
    static const QString DEFAULT_CATEGORY_ID;
};
