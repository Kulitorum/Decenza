#include "screensavervideomanager.h"

#include "screensaver/screensaverlogging.h"
#include "core/settings.h"
#include "core/settings_theme.h"
#include "core/profilestorage.h"
#include "core/personalmediapreparation.h"

#include <QStandardPaths>
#include <QDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDebug>
#include <QRandomGenerator>
#include <QFileInfo>
#include <QSet>
#include <QRegularExpression>
#include <QUuid>
#include <QCoreApplication>
#include <QPointer>
#include <QRunnable>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QSaveFile>
#include <algorithm>
#include <utility>

namespace {
constexpr QLatin1StringView kImportStagePrefix(".import-");
}

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#include <QCoreApplication>
#endif

#ifdef Q_OS_IOS
#include "iosbrightness.h"
#endif

// New unified S3 bucket structure
const QString ScreensaverVideoManager::BASE_URL =
    "https://decent-de1-media.s3.eu-north-1.amazonaws.com";

const QString ScreensaverVideoManager::CATEGORIES_URL =
    "https://decent-de1-media.s3.eu-north-1.amazonaws.com/categories.json";

const QString ScreensaverVideoManager::DEFAULT_CATALOG_URL =
    "https://decent-de1-media.s3.eu-north-1.amazonaws.com/catalogs/espresso.json";

const QString ScreensaverVideoManager::DEFAULT_CATEGORY_ID = "espresso";
namespace {
constexpr int kCatalogRequestTransferTimeoutMs = 30000;

// Personal media is stored as "<id>_<file name>".
QString personalStoredName(int id, const QString& fileName)
{
    return QString::number(id) + QLatin1Char('_') + fileName;
}

QString personalOriginalName(const VideoItem& item)
{
    if (!item.originalName.isEmpty())
        return item.originalName;
    // Catalogs written before original-name metadata used ID_filename.ext.
    const qsizetype underscorePos = item.path.indexOf('_');
    return underscorePos >= 0 ? item.path.mid(underscorePos + 1) : item.path;
}

QList<VideoItem> readPersonalCatalog(const QString& personalDir)
{
    QList<VideoItem> catalog;
    QFile file(personalDir + "/catalog.json");
    if (!file.open(QIODevice::ReadOnly))
        return catalog;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!doc.isArray())
        return catalog;

    const QJsonArray items = doc.array();
    for (const QJsonValue& val : items) {
        QJsonObject obj = val.toObject();
        VideoItem item;
        item.id = obj["id"].toInt();
        item.type = obj["type"].toString() == "image" ? MediaType::Image : MediaType::Video;
        item.path = obj["path"].toString();
        item.originalName = obj["original_name"].toString();
        item.durationSeconds = obj["duration_s"].toInt(30);
        item.author = obj["author"].toString();
        item.sourceUrl = obj["date"].toString();  // Load upload date from sourceUrl field
        item.bytes = obj["bytes"].toVariant().toLongLong();

        // Verify file exists
        if (QFile::exists(personalDir + "/" + item.path))
            catalog.append(item);
    }
    return catalog;
}

bool writePersonalCatalog(const QString& personalDir, const QList<VideoItem>& catalog)
{
    QDir().mkpath(personalDir);
    // Swapped in only once fully written: a failed write keeps the previous list.
    QSaveFile file(personalDir + "/catalog.json");
    if (!file.open(QIODevice::WriteOnly))
        return false;

    QJsonArray items;
    for (const VideoItem& item : catalog) {
        QJsonObject obj;
        obj["id"] = item.id;
        obj["type"] = item.isImage() ? "image" : "video";
        obj["path"] = item.path;
        if (!item.originalName.isEmpty())
            obj["original_name"] = item.originalName;
        obj["duration_s"] = item.durationSeconds;
        obj["author"] = item.author;
        obj["date"] = item.sourceUrl;  // Store upload date in sourceUrl field
        obj["bytes"] = item.bytes;
        items.append(obj);
    }
    const QByteArray json = QJsonDocument(items).toJson();
    if (file.write(json) != json.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}
}

ScreensaverVideoManager::ScreensaverVideoManager(QNetworkAccessManager* networkManager, Settings* settings, ProfileStorage* profileStorage, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_profileStorage(profileStorage)
    , m_networkManager(networkManager)
    , m_backgroundImageTokenSecret(QUuid::createUuid().toRfc4122())
{
    Q_ASSERT(networkManager);
    // Initialize cache directory - prefer external storage (Documents/Decenza) if configured
    updateCacheDirectory();

    // Listen for storage permission changes to migrate cache
    if (m_profileStorage) {
        connect(m_profileStorage, &ProfileStorage::configuredChanged, this, [this]() {
            if (m_profileStorage->isConfigured()) {
                migrateCacheToExternal();
            }
        });
    }

    QDir().mkpath(m_cacheDir);

    // Load settings
    m_enabled = m_settings->value("screensaver/enabled", true).toBool();
    m_catalogUrl = m_settings->value("screensaver/catalogUrl", DEFAULT_CATALOG_URL).toString();
    m_cacheEnabled = m_settings->value("screensaver/cacheEnabled", true).toBool();
    m_streamingFallbackEnabled = m_settings->value("screensaver/streamingFallback", true).toBool();
    m_lastETag = m_settings->value("screensaver/lastETag", "").toString();
    m_selectedCategoryId = m_settings->value("screensaver/categoryId", DEFAULT_CATEGORY_ID).toString();
    m_imageDisplayDuration = m_settings->value("screensaver/imageDisplayDuration", 10).toInt();
    m_showDateOnPersonal = m_settings->value("screensaver/showDateOnPersonal", false).toBool();
    m_screensaverType = m_settings->value("screensaver/type", "videos").toString();
    m_pipesSpeed = m_settings->value("screensaver/pipesSpeed", 0.5).toDouble();
    m_pipesCameraSpeed = m_settings->value("screensaver/pipesCameraSpeed", 60.0).toDouble();
    m_flipClockUse3D = m_settings->value("screensaver/flipClockUse3D", true).toBool();
    m_videosShowClock = m_settings->value("screensaver/videosShowClock", true).toBool();
    m_pipesShowClock = m_settings->value("screensaver/pipesShowClock", true).toBool();
    m_attractorShowClock = m_settings->value("screensaver/attractorShowClock", false).toBool();
    m_shotMapShape = m_settings->value("screensaver/shotMapShape", "flat").toString();
    m_shotMapTexture = m_settings->value("screensaver/shotMapTexture", "dark").toString();
    m_shotMapShowClock = m_settings->value("screensaver/shotMapShowClock", true).toBool();
    m_shotMapShowProfiles = m_settings->value("screensaver/shotMapShowProfiles", true).toBool();
    m_shotMapShowTerminator = m_settings->value("screensaver/shotMapShowTerminator", true).toBool();
    m_overlayShowWaterLevel = m_settings->value("screensaver/overlayShowWaterLevel", false).toBool();
    m_overlayShowShotPlan = m_settings->value("screensaver/overlayShowShotPlan", false).toBool();
    m_overlayShowBattery = m_settings->value("screensaver/overlayShowBattery", false).toBool();
    m_overlayLinkButtonEnabled = m_settings->value("screensaver/overlayLinkButtonEnabled", false).toBool();
    m_overlayLinkButtonLabel = m_settings->value("screensaver/overlayLinkButtonLabel", "").toString();
    m_overlayLinkButtonUrl = m_settings->value("screensaver/overlayLinkButtonUrl", "").toString();
    m_dimPercent = qBound(0, m_settings->value("screensaver/dimPercent", 0).toInt(), 100);
    m_dimDelayMinutes = qBound(0, m_settings->value("screensaver/dimDelayMinutes", 15).toInt(), 45);

    // Load rate limit state
    QString rateLimitStr = m_settings->value("screensaver/rateLimitedUntil", "").toString();
    if (!rateLimitStr.isEmpty()) {
        m_rateLimitedUntil = QDateTime::fromString(rateLimitStr, Qt::ISODate);
    }
    QString lastDownloadStr = m_settings->value("screensaver/lastDownloadTime", "").toString();
    if (!lastDownloadStr.isEmpty()) {
        m_lastDownloadTime = QDateTime::fromString(lastDownloadStr, Qt::ISODate);
    }

    // Timer for rate-limited downloads
    m_rateLimitTimer = new QTimer(this);
    m_rateLimitTimer->setSingleShot(true);
    connect(m_rateLimitTimer, &QTimer::timeout, this, &ScreensaverVideoManager::processDownloadQueue);

    // Media uploaded before storage access was granted stays in the fallback
    // root unless a running session saw the grant and migrated it.
    const QString fallbackCachePath = getFallbackCachePath();
    if (m_cacheDir != fallbackCachePath)
        movePersonalMedia(fallbackCachePath, m_cacheDir);

    // Load cache index and personal catalog
    loadCacheIndex();
    loadPersonalCatalog();
    updateCacheUsedBytes();

    // Playback reads m_catalog, which for the personal category is a copy taken
    // when the category was chosen; without this a new photo waited for a restart.
    connect(this, &ScreensaverVideoManager::personalMediaChanged, this, [this] {
        if (!isPersonalCategory())
            return;
        m_catalog = m_personalCatalog;
        m_lastPlayedIndex = -1;
        emit catalogUpdated();
    });
    adoptUnlistedPersonalMedia();

//             << "Personal media:" << m_personalCatalog.size()
//             << "Cache used:" << (m_cacheUsedBytes / 1024 / 1024) << "MB"
//             << "Enabled:" << m_enabled
//             << "Category:" << m_selectedCategoryId;

    // Fetch categories and catalog on startup if enabled
    if (m_enabled) {
        QTimer::singleShot(0, this, &ScreensaverVideoManager::refreshCategories);
    }
}

ScreensaverVideoManager::~ScreensaverVideoManager()
{
    if (m_personalScanCancelled)
        m_personalScanCancelled->store(true, std::memory_order_relaxed);
    stopBackgroundDownload();
    saveCacheIndex();
}

void ScreensaverVideoManager::setKeepScreenOn(bool on)
{
#ifdef Q_OS_ANDROID
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([on]() {
        constexpr int FLAG_KEEP_SCREEN_ON = 128;

        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("setKeepScreenOn: activity not valid"));
            return;
        }

        QJniObject window = activity.callObjectMethod(
            "getWindow", "()Landroid/view/Window;");
        if (!window.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("setKeepScreenOn: window not valid"));
            return;
        }

        if (on) {
            window.callMethod<void>("addFlags", "(I)V", FLAG_KEEP_SCREEN_ON);
        } else {
            window.callMethod<void>("clearFlags", "(I)V", FLAG_KEEP_SCREEN_ON);
        }

        QJniEnvironment env;
        if (env.checkAndClearExceptions()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("JNI exception in setKeepScreenOn( %1 )").arg(on));
        }
    });
#elif defined(Q_OS_IOS)
    // iOS equivalent of FLAG_KEEP_SCREEN_ON — disables the system idle timer so iOS
    // never auto-locks the screen. The app has its own screensaver that dims the display
    // via brightness control, so the system idle timer is redundant. Without this, iOS
    // will lock the screen and suspend the app, breaking smart charging and BLE comms.
    ios_setIdleTimerDisabled(on);
#else
    Q_UNUSED(on)
#endif
}

void ScreensaverVideoManager::restoreScreenBrightness()
{
    SCREENSAVER_LOG_STDERR("Video", QStringLiteral("Restoring screen brightness to system default"));
#ifdef Q_OS_ANDROID
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("restoreScreenBrightness: activity not valid"));
            return;
        }

        QJniObject window = activity.callObjectMethod(
            "getWindow", "()Landroid/view/Window;");
        if (!window.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("restoreScreenBrightness: window not valid"));
            return;
        }

        QJniObject layoutParams = window.callObjectMethod(
            "getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
        if (!layoutParams.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("restoreScreenBrightness: layoutParams not valid"));
            return;
        }

        layoutParams.setField<jfloat>("screenBrightness", -1.0f);
        window.callMethod<void>("setAttributes",
            "(Landroid/view/WindowManager$LayoutParams;)V",
            layoutParams.object());

        QJniEnvironment env;
        if (env.checkAndClearExceptions()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("JNI exception restoring screen brightness"));
        }
    });
#elif defined(Q_OS_IOS)
    ios_restoreScreenBrightness();
#endif
}

void ScreensaverVideoManager::setScreenDimming(int dimPercent)
{
    // Map dim percent to platform screen brightness:
    //   <=0   → system default (restore)
    //   1-99  → brightness 0.99 down to 0.01 (linear)
    //   100+  → clamped to 99, so 0.01 (minimum, not off)
    float brightness;
    if (dimPercent <= 0) {
        brightness = -1.0f;  // System default (Android), or restore saved (iOS)
    } else {
        int clamped = qMin(dimPercent, 99);
        brightness = 1.0f - (clamped / 100.0f);
        if (brightness < 0.01f)
            brightness = 0.01f;
    }

    SCREENSAVER_LOG_STDERR("Video", QStringLiteral("setScreenDimming: dim=%1% brightness=%2").arg(dimPercent).arg(brightness));

#ifdef Q_OS_ANDROID
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([brightness]() {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("setScreenDimming: activity not valid"));
            return;
        }

        QJniObject window = activity.callObjectMethod(
            "getWindow", "()Landroid/view/Window;");
        if (!window.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("setScreenDimming: window not valid"));
            return;
        }

        QJniObject layoutParams = window.callObjectMethod(
            "getAttributes", "()Landroid/view/WindowManager$LayoutParams;");
        if (!layoutParams.isValid()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("setScreenDimming: layoutParams not valid"));
            return;
        }

        layoutParams.setField<jfloat>("screenBrightness", brightness);
        window.callMethod<void>("setAttributes",
            "(Landroid/view/WindowManager$LayoutParams;)V",
            layoutParams.object());

        QJniEnvironment env;
        if (env.checkAndClearExceptions()) {
            SCREENSAVER_WARN_STDERR("Video", QStringLiteral("JNI exception setting screen brightness to %1").arg(brightness));
        }
    });
#elif defined(Q_OS_IOS)
    if (brightness < 0) {
        ios_restoreScreenBrightness();
    } else {
        ios_setScreenBrightness(brightness);
    }
#else
    Q_UNUSED(dimPercent)
#endif
}

// Property setters
void ScreensaverVideoManager::setScreensaverActive(bool active)
{
    if (m_screensaverActive == active) return;
    m_screensaverActive = active;
    emit screensaverActiveChanged();
}

void ScreensaverVideoManager::setEnabled(bool enabled)
{
    if (m_enabled != enabled) {
        m_enabled = enabled;
        m_settings->setValue("screensaver/enabled", enabled);
        emit enabledChanged();

        if (enabled && m_catalog.isEmpty()) {
            refreshCatalog();
        }
    }
}

void ScreensaverVideoManager::setCatalogUrl(const QString& url)
{
    if (m_catalogUrl != url) {
        m_catalogUrl = url;
        m_settings->setValue("screensaver/catalogUrl", url);
        m_lastETag.clear();  // Reset ETag when URL changes
        emit catalogUrlChanged();
    }
}

void ScreensaverVideoManager::setCacheEnabled(bool enabled)
{
    if (m_cacheEnabled != enabled) {
        m_cacheEnabled = enabled;
        m_settings->setValue("screensaver/cacheEnabled", enabled);
        emit cacheEnabledChanged();

        if (enabled && !m_catalog.isEmpty()) {
            startBackgroundDownload();
        } else {
            stopBackgroundDownload();
        }
    }
}

void ScreensaverVideoManager::setStreamingFallbackEnabled(bool enabled)
{
    if (m_streamingFallbackEnabled != enabled) {
        m_streamingFallbackEnabled = enabled;
        m_settings->setValue("screensaver/streamingFallback", enabled);
        emit streamingFallbackEnabledChanged();
    }
}

void ScreensaverVideoManager::setSelectedCategoryId(const QString& categoryId)
{
    if (m_selectedCategoryId != categoryId) {
        m_selectedCategoryId = categoryId;
        m_settings->setValue("screensaver/categoryId", categoryId);
        emit selectedCategoryIdChanged();

        // Stop any in-progress download from the old category
        if (m_isDownloading) {
            stopBackgroundDownload();
        }

        // When switching categories while rate limited, allow one immediate download
        // so there's always something to show in the new category
        bool allowImmediateDownload = false;
        if (isRateLimited()) {
            m_lastDownloadTime = QDateTime();
            m_settings->setValue("screensaver/lastDownloadTime", "");
            emit rateLimitedChanged();
            allowImmediateDownload = true;
        }

        // Handle personal category - use local catalog, no network fetch
        if (categoryId == "personal") {
//                     << m_personalCatalog.size() << "items";
            // Copy personal catalog to active catalog for playback
            m_catalog = m_personalCatalog;
            emit catalogUpdated();
            return;
        }

        // Update catalog URL based on new category
        QString newCatalogUrl = buildCatalogUrlForCategory(categoryId);
        if (!newCatalogUrl.isEmpty() && newCatalogUrl != m_catalogUrl) {
            m_catalogUrl = newCatalogUrl;
            m_lastETag.clear();  // Reset ETag when category changes
            m_settings->setValue("screensaver/catalogUrl", m_catalogUrl);
            m_settings->setValue("screensaver/lastETag", "");
            emit catalogUrlChanged();

//                     << "New catalog URL:" << m_catalogUrl;

            // Refresh catalog for new category (keep cache - media identified by sha256)
            // startBackgroundDownload() will be called after catalog loads
            refreshCatalog();
        } else if (allowImmediateDownload && m_cacheEnabled && !m_catalog.isEmpty()) {
            // Catalog URL unchanged (rare) but we need to trigger download for the immediate allowance
            startBackgroundDownload();
        }
    }
}

void ScreensaverVideoManager::setImageDisplayDuration(int seconds)
{
    if (seconds < 1) seconds = 1;
    if (seconds > 300) seconds = 300;  // Max 5 minutes

    if (m_imageDisplayDuration != seconds) {
        m_imageDisplayDuration = seconds;
        m_settings->setValue("screensaver/imageDisplayDuration", seconds);
        emit imageDisplayDurationChanged();
    }
}

void ScreensaverVideoManager::setShowDateOnPersonal(bool show)
{
    if (m_showDateOnPersonal != show) {
        m_showDateOnPersonal = show;
        m_settings->setValue("screensaver/showDateOnPersonal", show);
        emit showDateOnPersonalChanged();
    }
}

void ScreensaverVideoManager::setScreensaverType(const QString& type)
{
    if (m_screensaverType != type && availableScreensaverTypes().contains(type)) {
        m_screensaverType = type;
        m_settings->setValue("screensaver/type", type);
        emit screensaverTypeChanged();
    }
}

void ScreensaverVideoManager::setPipesSpeed(double speed)
{
    speed = qBound(0.1, speed, 2.0);  // Clamp between 0.1 and 2.0
    if (!qFuzzyCompare(m_pipesSpeed, speed)) {
        m_pipesSpeed = speed;
        m_settings->setValue("screensaver/pipesSpeed", speed);
        emit pipesSpeedChanged();
    }
}

void ScreensaverVideoManager::setPipesCameraSpeed(double speed)
{
    speed = qBound(10.0, speed, 300.0);  // Clamp between 10 and 300 seconds
    if (!qFuzzyCompare(m_pipesCameraSpeed, speed)) {
        m_pipesCameraSpeed = speed;
        m_settings->setValue("screensaver/pipesCameraSpeed", speed);
        emit pipesCameraSpeedChanged();
    }
}

void ScreensaverVideoManager::setFlipClockUse3D(bool use3D)
{
    if (m_flipClockUse3D != use3D) {
        m_flipClockUse3D = use3D;
        m_settings->setValue("screensaver/flipClockUse3D", use3D);
        emit flipClockUse3DChanged();
    }
}

void ScreensaverVideoManager::setVideosShowClock(bool show)
{
    if (m_videosShowClock != show) {
        m_videosShowClock = show;
        m_settings->setValue("screensaver/videosShowClock", show);
        emit videosShowClockChanged();
    }
}

void ScreensaverVideoManager::setPipesShowClock(bool show)
{
    if (m_pipesShowClock != show) {
        m_pipesShowClock = show;
        m_settings->setValue("screensaver/pipesShowClock", show);
        emit pipesShowClockChanged();
    }
}

void ScreensaverVideoManager::setAttractorShowClock(bool show)
{
    if (m_attractorShowClock != show) {
        m_attractorShowClock = show;
        m_settings->setValue("screensaver/attractorShowClock", show);
        emit attractorShowClockChanged();
    }
}
void ScreensaverVideoManager::setShotMapShape(const QString& shape)
{
    if (m_shotMapShape != shape) {
        m_shotMapShape = shape;
        m_settings->setValue("screensaver/shotMapShape", shape);
        emit shotMapShapeChanged();
    }
}

void ScreensaverVideoManager::setShotMapTexture(const QString& texture)
{
    if (m_shotMapTexture != texture) {
        m_shotMapTexture = texture;
        m_settings->setValue("screensaver/shotMapTexture", texture);
        emit shotMapTextureChanged();
    }
}

void ScreensaverVideoManager::setShotMapShowClock(bool show)
{
    if (m_shotMapShowClock != show) {
        m_shotMapShowClock = show;
        m_settings->setValue("screensaver/shotMapShowClock", show);
        emit shotMapShowClockChanged();
    }
}

void ScreensaverVideoManager::setShotMapShowProfiles(bool show)
{
    if (m_shotMapShowProfiles != show) {
        m_shotMapShowProfiles = show;
        m_settings->setValue("screensaver/shotMapShowProfiles", show);
        emit shotMapShowProfilesChanged();
    }
}

void ScreensaverVideoManager::setShotMapShowTerminator(bool show)
{
    if (m_shotMapShowTerminator != show) {
        m_shotMapShowTerminator = show;
        m_settings->setValue("screensaver/shotMapShowTerminator", show);
        emit shotMapShowTerminatorChanged();
    }
}

void ScreensaverVideoManager::setOverlayShowWaterLevel(bool show)
{
    if (m_overlayShowWaterLevel != show) {
        m_overlayShowWaterLevel = show;
        m_settings->setValue("screensaver/overlayShowWaterLevel", show);
        emit overlayShowWaterLevelChanged();
    }
}

void ScreensaverVideoManager::setOverlayShowShotPlan(bool show)
{
    if (m_overlayShowShotPlan != show) {
        m_overlayShowShotPlan = show;
        m_settings->setValue("screensaver/overlayShowShotPlan", show);
        emit overlayShowShotPlanChanged();
    }
}

void ScreensaverVideoManager::setOverlayShowBattery(bool show)
{
    if (m_overlayShowBattery != show) {
        m_overlayShowBattery = show;
        m_settings->setValue("screensaver/overlayShowBattery", show);
        emit overlayShowBatteryChanged();
    }
}

void ScreensaverVideoManager::setOverlayLinkButtonEnabled(bool enabled)
{
    if (m_overlayLinkButtonEnabled != enabled) {
        m_overlayLinkButtonEnabled = enabled;
        m_settings->setValue("screensaver/overlayLinkButtonEnabled", enabled);
        emit overlayLinkButtonEnabledChanged();
    }
}

void ScreensaverVideoManager::setOverlayLinkButtonLabel(const QString& label)
{
    if (m_overlayLinkButtonLabel != label) {
        m_overlayLinkButtonLabel = label;
        m_settings->setValue("screensaver/overlayLinkButtonLabel", label);
        emit overlayLinkButtonLabelChanged();
    }
}

void ScreensaverVideoManager::setOverlayLinkButtonUrl(const QString& url)
{
    if (m_overlayLinkButtonUrl != url) {
        m_overlayLinkButtonUrl = url;
        m_settings->setValue("screensaver/overlayLinkButtonUrl", url);
        emit overlayLinkButtonUrlChanged();
    }
}

QStringList ScreensaverVideoManager::overlayChipsForType(const QString& type) const
{
    if (type == "disabled")
        return {};
    if (type == "flipclock")
        return {"waterLevel", "shotPlan", "battery", "linkButton"};
    return {"clock", "waterLevel", "shotPlan", "battery", "linkButton"};
}

void ScreensaverVideoManager::setDimPercent(int percent)
{
    percent = qBound(0, percent, 100);
    if (m_dimPercent != percent) {
        m_dimPercent = percent;
        m_settings->setValue("screensaver/dimPercent", percent);
        emit dimPercentChanged();
    }
}

void ScreensaverVideoManager::setDimDelayMinutes(int minutes)
{
    minutes = qBound(0, minutes, 45);
    if (m_dimDelayMinutes != minutes) {
        m_dimDelayMinutes = minutes;
        m_settings->setValue("screensaver/dimDelayMinutes", minutes);
        emit dimDelayMinutesChanged();
    }
}

QVariantList ScreensaverVideoManager::categories() const
{
    QVariantList result;

    // Add "Personal" category at the top if there are personal media files
    if (!m_personalCatalog.isEmpty()) {
        QVariantMap personal;
        personal["id"] = "personal";
        personal["name"] = QString("Personal (%1)").arg(m_personalCatalog.size());
        result.append(personal);
    }

    for (const VideoCategory& cat : std::as_const(m_categories)) {
        QVariantMap item;
        item["id"] = cat.id;
        item["name"] = cat.name;
        result.append(item);
    }
    return result;
}

QString ScreensaverVideoManager::selectedCategoryName() const
{
    // Handle personal category
    if (m_selectedCategoryId == "personal") {
        return QString("Personal (%1)").arg(m_personalCatalog.size());
    }

    for (const VideoCategory& cat : std::as_const(m_categories)) {
        if (cat.id == m_selectedCategoryId) {
            return cat.name;
        }
    }
    return m_selectedCategoryId;  // Fallback to ID if name not found
}

QString ScreensaverVideoManager::buildCatalogUrlForCategory(const QString& categoryId) const
{
    // New unified bucket structure: catalogs/{categoryId}.json
    if (categoryId.isEmpty()) {
        return DEFAULT_CATALOG_URL;
    }
    return QString("%1/catalogs/%2.json").arg(BASE_URL, categoryId);
}

// Category management
void ScreensaverVideoManager::refreshCategories()
{
    if (m_isFetchingCategories) {
        return;
    }


    m_isFetchingCategories = true;
    emit isFetchingCategoriesChanged();

    QNetworkRequest request{QUrl(CATEGORIES_URL)};
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Cache-Control", "no-cache");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setTransferTimeout(kCatalogRequestTransferTimeoutMs);

    m_categoriesReply = m_networkManager->get(request);
    connect(m_categoriesReply, &QNetworkReply::finished,
            this, &ScreensaverVideoManager::onCategoriesReplyFinished);
}

void ScreensaverVideoManager::onCategoriesReplyFinished()
{
    m_isFetchingCategories = false;
    emit isFetchingCategoriesChanged();

    if (!m_categoriesReply) return;

    if (m_categoriesReply->error() != QNetworkReply::NoError) {
        QString errorMsg = m_categoriesReply->errorString();
        emit categoriesError(errorMsg);
        m_categoriesReply->deleteLater();
        m_categoriesReply = nullptr;

        // Still try to refresh catalog with existing URL
        refreshCatalog();
        return;
    }

    QByteArray data = m_categoriesReply->readAll();
    m_categoriesReply->deleteLater();
    m_categoriesReply = nullptr;

    parseCategories(data);
}

void ScreensaverVideoManager::parseCategories(const QByteArray& data)
{
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        QString errorMsg = "Categories JSON parse error: " + parseError.errorString();
        emit categoriesError(errorMsg);
        refreshCatalog();  // Try catalog anyway
        return;
    }

    const QJsonArray array = doc.array();
    QList<VideoCategory> newCategories;

    for (const QJsonValue& val : array) {
        if (!val.isObject()) continue;

        QJsonObject obj = val.toObject();
        VideoCategory cat;
        cat.id = obj["id"].toString();
        cat.name = obj["name"].toString();

        if (cat.isValid()) {
            newCategories.append(cat);
        }
    }

    m_categories = newCategories;
    emit categoriesChanged();

    // Update catalog URL based on selected category
    QString newCatalogUrl = buildCatalogUrlForCategory(m_selectedCategoryId);
    if (m_catalogUrl != newCatalogUrl) {
        m_catalogUrl = newCatalogUrl;
        m_lastETag.clear();
        m_settings->setValue("screensaver/catalogUrl", m_catalogUrl);
        m_settings->setValue("screensaver/lastETag", "");
        emit catalogUrlChanged();
    }

    // Validate selected category exists, fallback to first if not
    // "personal" is a virtual category that exists if there's personal media
    bool categoryExists = (m_selectedCategoryId == "personal" && !m_personalCatalog.isEmpty());
    if (!categoryExists) {
        for (const VideoCategory& cat : std::as_const(m_categories)) {
            if (cat.id == m_selectedCategoryId) {
                categoryExists = true;
                break;
            }
        }
    }

    if (!categoryExists && !m_categories.isEmpty()) {
        // Prefer "espresso" category, fallback to first if not found
        QString fallbackId = m_categories.first().id;
        for (const VideoCategory& cat : std::as_const(m_categories)) {
            if (cat.id == "espresso") {
                fallbackId = cat.id;
                break;
            }
        }
        m_selectedCategoryId = fallbackId;
        m_settings->setValue("screensaver/categoryId", m_selectedCategoryId);
        emit selectedCategoryIdChanged();

        m_catalogUrl = buildCatalogUrlForCategory(m_selectedCategoryId);
        m_lastETag.clear();
        m_settings->setValue("screensaver/catalogUrl", m_catalogUrl);
        m_settings->setValue("screensaver/lastETag", "");
        emit catalogUrlChanged();
    }

    // Skip catalog refresh for personal category - media is local, not fetched from network
    if (m_selectedCategoryId == "personal") {
        m_catalog = m_personalCatalog;
        emit catalogUpdated();
        return;
    }

    // Now refresh the catalog
    refreshCatalog();
}

// Catalog management
void ScreensaverVideoManager::refreshCatalog()
{
    if (m_isRefreshing) {
        return;
    }


    m_isRefreshing = true;
    emit isRefreshingChanged();

    QNetworkRequest request{QUrl(m_catalogUrl)};
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(kCatalogRequestTransferTimeoutMs);

    // Use ETag for conditional request
    if (!m_lastETag.isEmpty()) {
        request.setRawHeader("If-None-Match", m_lastETag.toUtf8());
    }

    m_catalogReply = m_networkManager->get(request);
    connect(m_catalogReply, &QNetworkReply::finished,
            this, &ScreensaverVideoManager::onCatalogReplyFinished);
}

void ScreensaverVideoManager::onCatalogReplyFinished()
{
    m_isRefreshing = false;
    emit isRefreshingChanged();

    if (!m_catalogReply) return;

    int statusCode = m_catalogReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (m_catalogReply->error() != QNetworkReply::NoError) {
        QString errorMsg = m_catalogReply->errorString();
        emit catalogError(errorMsg);
        m_catalogReply->deleteLater();
        m_catalogReply = nullptr;
        return;
    }

    if (statusCode == 304) {
        // Not modified - but only valid if we already have catalog loaded
        if (!m_catalog.isEmpty()) {
            m_catalogReply->deleteLater();
            m_catalogReply = nullptr;
            return;
        }
        // Catalog is empty despite 304 - clear ETag and refetch
        m_lastETag.clear();
        m_settings->setValue("screensaver/lastETag", "");
        m_catalogReply->deleteLater();
        m_catalogReply = nullptr;
        refreshCatalog();  // Retry without ETag
        return;
    }

    // Store new ETag
    QString newETag = QString::fromUtf8(m_catalogReply->rawHeader("ETag"));
    if (!newETag.isEmpty()) {
        m_lastETag = newETag;
        m_settings->setValue("screensaver/lastETag", newETag);
    }

    // Parse catalog
    QByteArray data = m_catalogReply->readAll();
    m_catalogReply->deleteLater();
    m_catalogReply = nullptr;

    parseCatalog(data);
}

void ScreensaverVideoManager::parseCatalog(const QByteArray& data)
{
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        QString errorMsg = "JSON parse error: " + parseError.errorString();
        emit catalogError(errorMsg);
        return;
    }

    const QJsonArray array = doc.array();
    QList<VideoItem> newCatalog;

    for (const QJsonValue& val : array) {
        if (!val.isObject()) continue;

        VideoItem item = parseVideoItem(val.toObject());
        if (item.isValid()) {
            newCatalog.append(item);
        }
    }

    m_catalog = newCatalog;
    m_lastUpdatedUtc = QDateTime::currentDateTimeUtc();

    emit catalogUpdated();

    // Start background download if caching is enabled
    if (m_cacheEnabled && !m_catalog.isEmpty()) {
        startBackgroundDownload();
    }
}

VideoItem ScreensaverVideoManager::parseVideoItem(const QJsonObject& obj)
{
    VideoItem item;

    item.id = obj["id"].toInt();
    item.durationSeconds = obj["duration_s"].toInt();
    item.author = obj["author"].toString();
    item.authorUrl = obj["author_url"].toString();
    item.sha256 = obj["sha256"].toString();
    item.bytes = obj["bytes"].toVariant().toLongLong();

    // Parse media type (default to video for backwards compatibility)
    QString typeStr = obj["type"].toString().toLower();
    if (typeStr == "image") {
        item.type = MediaType::Image;
    } else {
        item.type = MediaType::Video;
    }

    // Try different URL/path fields
    if (obj.contains("path")) {
        item.path = obj["path"].toString();
    } else if (obj.contains("url")) {
        item.absoluteUrl = obj["url"].toString();
    } else if (obj.contains("local_path")) {
        // Extract filename from local_path as fallback
        item.path = derivePathFromLocalPath(obj["local_path"].toString());
    } else if (obj.contains("filename")) {
        item.path = obj["filename"].toString();
    }

    // Source URL (pexels or generic)
    if (obj.contains("pexels_url")) {
        item.sourceUrl = obj["pexels_url"].toString();
    } else if (obj.contains("source_url")) {
        item.sourceUrl = obj["source_url"].toString();
    }

    if (!item.isValid()) {
//                   << "- no path or url found";
    }

    return item;
}

QString ScreensaverVideoManager::derivePathFromLocalPath(const QString& localPath)
{
    // Extract filename from a local path like "C:\...\pexels_videos\filename.mp4"
    // Note: QFileInfo doesn't understand Windows paths on Linux/Android, so manually extract
    QString filename = localPath;

    // Find last separator (either / or \)
    qsizetype lastSlash = localPath.lastIndexOf('/');
    qsizetype lastBackslash = localPath.lastIndexOf('\\');
    qsizetype lastSep = qMax(lastSlash, lastBackslash);

    if (lastSep >= 0) {
        filename = localPath.mid(lastSep + 1);
    }

    // URL-encode spaces and special chars (spaces become %20)
    return QString::fromUtf8(QUrl::toPercentEncoding(filename));
}

QString ScreensaverVideoManager::getBaseUrl() const
{
    // New unified bucket structure uses BASE_URL/media/ for all media files
    return BASE_URL + "/media/";
}

QString ScreensaverVideoManager::buildVideoUrl(const VideoItem& item) const
{
    if (!item.absoluteUrl.isEmpty()) {
        return item.absoluteUrl;
    }

    // The path should already be URL-encoded from the catalog
    return getBaseUrl() + item.path;
}

// Cache management
void ScreensaverVideoManager::loadCacheIndex()
{
    QString indexPath = m_cacheDir + "/cache_index.json";
    QFile file(indexPath);

    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();

    if (!doc.isObject()) return;

    QJsonObject root = doc.object();
    for (auto it = root.begin(); it != root.end(); ++it) {
        QString cacheKey = it.key();  // video URL
        QJsonObject cached = it.value().toObject();

        CachedVideo cv;
        cv.localPath = cached["localPath"].toString();
        cv.sha256 = cached["sha256"].toString();
        cv.bytes = cached["bytes"].toVariant().toLongLong();
        cv.lastAccessed = QDateTime::fromString(cached["lastAccessed"].toString(), Qt::ISODate);
        cv.catalogId = cached["catalogId"].toInt();

        // Verify file still exists
        if (QFile::exists(cv.localPath)) {
            m_cacheIndex[cacheKey] = cv;
        }
    }

}

// Returns false if the index could not be fully written. This used to be void
// with a bare `return` on open failure — a writer that cannot report failure,
// which is the exact defect shape (PR Kulitorum/Decenza#1553) the rest of this file guards against.
// It matters most on the migration path: if the destination directory does not
// exist, every write here fails silently, the in-memory index is never
// persisted, and loadCacheIndex() then drops every entry whose file it cannot
// find. The user's whole video cache is re-downloaded, with nothing in the log.
bool ScreensaverVideoManager::saveCacheIndex()
{
    QString indexPath = m_cacheDir + "/cache_index.json";
    QFile file(indexPath);

    if (!file.open(QIODevice::WriteOnly)) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Could not write cache index %1 - %2 — cached videos will be re-downloaded on next start").arg(indexPath).arg(file.errorString()));
        return false;
    }

    QJsonObject root;
    for (auto it = m_cacheIndex.begin(); it != m_cacheIndex.end(); ++it) {
        QJsonObject cached;
        cached["localPath"] = it.value().localPath;
        cached["sha256"] = it.value().sha256;
        cached["bytes"] = it.value().bytes;
        cached["lastAccessed"] = it.value().lastAccessed.toString(Qt::ISODate);
        cached["catalogId"] = it.value().catalogId;
        root[it.key()] = cached;  // key is video URL
    }

    const QByteArray payload = QJsonDocument(root).toJson();
    const qint64 written = file.write(payload);
    // close() flushes; a failure here means the bytes never reached disk even
    // though write() reported success.
    const bool closedOk = file.flush();
    file.close();
    if (written != payload.size() || !closedOk) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Cache index write incomplete %1 - wrote %2 of %3 bytes - %4").arg(indexPath).arg(written).arg(payload.size()).arg(file.errorString()));
        return false;
    }
    return true;
}

void ScreensaverVideoManager::updateCacheUsedBytes()
{
    qint64 total = 0;
    for (const CachedVideo& cv : std::as_const(m_cacheIndex)) {
        total += cv.bytes;
    }
    if (m_cacheUsedBytes != total) {
        m_cacheUsedBytes = total;
        emit cacheUsedBytesChanged();
    }
}

QString ScreensaverVideoManager::getCachePath(const VideoItem& item) const
{
    // Use hash of full URL for unique filename across categories
    QString mediaUrl = buildVideoUrl(item);
    QString urlHash = QString(QCryptographicHash::hash(mediaUrl.toUtf8(), QCryptographicHash::Md5).toHex()).left(12);

    // Determine extension based on media type and original path
    QString extension;
    if (item.isImage()) {
        // Preserve original image extension
        QString pathLower = item.path.toLower();
        if (pathLower.endsWith(".png")) {
            extension = ".png";
        } else if (pathLower.endsWith(".jpeg")) {
            extension = ".jpeg";
        } else {
            extension = ".jpg";  // Default for images
        }
    } else {
        extension = ".mp4";
    }

    return m_cacheDir + "/" + QString::number(item.id) + "_" + urlHash + extension;
}

bool ScreensaverVideoManager::isVideoCached(const VideoItem& item) const
{
    // Use full video URL as cache key (unique across categories)
    QString cacheKey = buildVideoUrl(item);

    if (!m_cacheIndex.contains(cacheKey)) {
        return false;
    }

    const CachedVideo& cv = m_cacheIndex[cacheKey];

    // Verify file exists
    if (!QFile::exists(cv.localPath)) {
        return false;
    }

    return true;
}

bool ScreensaverVideoManager::verifySha256(const QString& filePath, const QString& expectedHash) const
{
    if (expectedHash.isEmpty()) {
        return true;  // No hash to verify
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&file);
    file.close();

    QString actualHash = hash.result().toHex();
    bool match = (actualHash.toLower() == expectedHash.toLower());

    if (!match) {
//                   << "expected:" << expectedHash << "actual:" << actualHash;
    }

    return match;
}

void ScreensaverVideoManager::clearCache()
{

    stopBackgroundDownload();

    // Delete all cached files
    for (const CachedVideo& cv : std::as_const(m_cacheIndex)) {
        QFile::remove(cv.localPath);
        // See deletePersonalMedia() for why this check matters — a cached
        // catalog image can be the active custom background too.
        if (m_settings->theme()->backgroundImagePath() == cv.localPath) {
            m_settings->theme()->setBackgroundImagePath("");
        }
    }

    m_cacheIndex.clear();
    m_cacheUsedBytes = 0;
    saveCacheIndex();

    emit cacheUsedBytesChanged();
}

void ScreensaverVideoManager::clearCacheWithRateLimit()
{

    clearCache();

    // Enable rate limiting for 24 hours (enough time to download all videos slowly)
    m_rateLimitedUntil = QDateTime::currentDateTimeUtc().addDays(1);
    m_settings->setValue("screensaver/rateLimitedUntil", m_rateLimitedUntil.toString(Qt::ISODate));

    // Clear last download time so first download can happen immediately
    m_lastDownloadTime = QDateTime();
    m_settings->setValue("screensaver/lastDownloadTime", "");

    emit rateLimitedChanged();


    // Start downloading immediately so there's something to show
    if (m_cacheEnabled && !m_catalog.isEmpty()) {
        startBackgroundDownload();
    }
}

bool ScreensaverVideoManager::hasHardwareVideoDecoder() const
{
#ifdef Q_OS_ANDROID
    QJniEnvironment env;

    // Get MediaCodecList with ALL_CODECS
    QJniObject codecList("android/media/MediaCodecList", "(I)V", 1); // ALL_CODECS = 1
    if (!codecList.isValid()) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Failed to create MediaCodecList"));
        return true; // Assume available if we can't check
    }

    QJniObject codecInfos = codecList.callObjectMethod(
        "getCodecInfos", "()[Landroid/media/MediaCodecInfo;");
    if (!codecInfos.isValid()) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Failed to get codec infos"));
        return true;
    }

    auto infosArray = codecInfos.object<jobjectArray>();
    jsize count = env->GetArrayLength(infosArray);

    for (jsize i = 0; i < count; i++) {
        QJniObject info = QJniObject::fromLocalRef(env->GetObjectArrayElement(infosArray, i));
        if (!info.isValid()) continue;

        // Skip encoders, we only care about decoders
        if (info.callMethod<jboolean>("isEncoder")) continue;

        QJniObject nameObj = info.callObjectMethod("getName", "()Ljava/lang/String;");
        if (!nameObj.isValid()) continue;
        QString name = nameObj.toString();

        // Check if this decoder handles video/avc (H.264)
        QJniObject types = info.callObjectMethod(
            "getSupportedTypes", "()[Ljava/lang/String;");
        if (!types.isValid()) continue;

        auto typesArray = types.object<jobjectArray>();
        jsize typeCount = env->GetArrayLength(typesArray);
        bool handlesH264 = false;
        for (jsize j = 0; j < typeCount; j++) {
            QJniObject typeStr = QJniObject::fromLocalRef(env->GetObjectArrayElement(typesArray, j));
            if (typeStr.isValid() && typeStr.toString().contains("avc", Qt::CaseInsensitive)) {
                handlesH264 = true;
                break;
            }
        }
        if (!handlesH264) continue;

        // isHardwareAccelerated() is unreliable — c2.goldfish.* (emulator) reports true.
        // Filter by name: skip known software/emulator decoders.
        bool isSoftware = name.startsWith("c2.goldfish.") ||
                          name.startsWith("c2.android.") ||
                          name.startsWith("OMX.google.");
        SCREENSAVER_LOG_STDERR("Video", QStringLiteral("H.264 decoder: %1 hwAccel: %2 software: %3").arg(name).arg(info.callMethod<jboolean>("isHardwareAccelerated") ? 1 : 0).arg(isSoftware ? 1 : 0));
        if (!isSoftware) {
            return true;
        }
    }

    // No hardware H.264 decoder found — software-only (e.g. emulator)
    SCREENSAVER_WARN_STDERR("Video", QStringLiteral("No hardware H.264 decoder found — video playback disabled"));
    return false;
#else
    return true; // Desktop/iOS always have hardware decoders
#endif
}

bool ScreensaverVideoManager::isRateLimited() const
{
    if (!m_rateLimitedUntil.isValid()) {
        return false;
    }
    return QDateTime::currentDateTimeUtc() < m_rateLimitedUntil;
}

int ScreensaverVideoManager::rateLimitMinutesRemaining() const
{
    if (!isRateLimited()) {
        return 0;
    }

    // If we have a last download time, calculate time until next download is allowed
    if (m_lastDownloadTime.isValid()) {
        QDateTime nextAllowed = m_lastDownloadTime.addSecs(RATE_LIMIT_MINUTES * 60);
        qint64 secsRemaining = QDateTime::currentDateTimeUtc().secsTo(nextAllowed);
        if (secsRemaining > 0) {
            return static_cast<int>((secsRemaining + 59) / 60);  // Round up to minutes
        }
    }

    return 0;  // Next download can happen now
}

// Download management
void ScreensaverVideoManager::startBackgroundDownload()
{
//             << "cacheEnabled:" << m_cacheEnabled << "catalogSize:" << m_catalog.size();

    if (m_isDownloading) {
        return;
    }
    if (!m_cacheEnabled) {
        return;
    }

    queueAllVideosForDownload();


    if (!m_downloadQueue.isEmpty()) {
        m_totalToDownload = static_cast<int>(m_downloadQueue.size());
        m_downloadedCount = 0;
        m_downloadProgress = 0.0;
        processDownloadQueue();
    } else {
    }
}

void ScreensaverVideoManager::stopBackgroundDownload()
{
    m_downloadQueue.clear();

    // Stop rate limit timer
    if (m_rateLimitTimer) {
        m_rateLimitTimer->stop();
    }

    if (m_downloadReply) {
        // Disconnect signals before aborting to prevent onDownloadFinished from being called
        m_downloadReply->disconnect(this);
        m_downloadReply->abort();
        m_downloadReply->deleteLater();
        m_downloadReply = nullptr;
    }

    if (m_downloadFile) {
        m_downloadFile->close();
        m_downloadFile->remove();
        delete m_downloadFile;
        m_downloadFile = nullptr;
    }

    if (m_isDownloading) {
        m_isDownloading = false;
        emit isDownloadingChanged();
    }
}

void ScreensaverVideoManager::queueAllVideosForDownload()
{
    m_downloadQueue.clear();

    for (int i = 0; i < m_catalog.size(); ++i) {
        const VideoItem& item = m_catalog[i];

        // Skip if already cached
        if (isVideoCached(item)) {
            continue;
        }

        m_downloadQueue.append(i);
    }
}

void ScreensaverVideoManager::processDownloadQueue()
{
    if (m_downloadQueue.isEmpty()) {
        m_isDownloading = false;
        m_downloadProgress = 1.0;
        emit isDownloadingChanged();
        emit downloadProgressChanged();
        saveCacheIndex();
        return;
    }

    m_currentDownloadIndex = m_downloadQueue.takeFirst();

    // Validate index is still valid (catalog may have been refreshed during download)
    if (m_currentDownloadIndex < 0 || m_currentDownloadIndex >= m_catalog.size()) {
//                 << "(catalog size:" << m_catalog.size() << ")";
        QTimer::singleShot(0, this, &ScreensaverVideoManager::processDownloadQueue);
        return;
    }

    const VideoItem& item = m_catalog[m_currentDownloadIndex];

    // Rate limiting only applies to videos, not images (images are small)
    if (item.isVideo() && isRateLimited() && m_lastDownloadTime.isValid()) {
        QDateTime nextAllowed = m_lastDownloadTime.addSecs(RATE_LIMIT_MINUTES * 60);
        qint64 msRemaining = QDateTime::currentDateTimeUtc().msecsTo(nextAllowed);

        if (msRemaining > 0) {
            // Put the item back at the front of the queue
            m_downloadQueue.prepend(m_currentDownloadIndex);
            m_rateLimitTimer->start(static_cast<int>(qMin(msRemaining, (qint64)60000)));  // Check at least every minute
            emit rateLimitedChanged();
            return;
        }
    }


    QString url = buildVideoUrl(item);
    QString cachePath = getCachePath(item);

    // Create temp file for download
    m_downloadFile = new QFile(cachePath + ".tmp");
    if (!m_downloadFile->open(QIODevice::WriteOnly)) {
        delete m_downloadFile;
        m_downloadFile = nullptr;
        // Try next
        QTimer::singleShot(100, this, &ScreensaverVideoManager::processDownloadQueue);
        return;
    }

    m_isDownloading = true;
    emit isDownloadingChanged();

    QNetworkRequest request{QUrl(url)};
    m_downloadReply = m_networkManager->get(request);

    connect(m_downloadReply, &QNetworkReply::downloadProgress,
            this, &ScreensaverVideoManager::onDownloadProgress);
    connect(m_downloadReply, &QNetworkReply::readyRead, this, [this]() {
        if (m_downloadFile && m_downloadReply) {
            m_downloadFile->write(m_downloadReply->readAll());
        }
    });
    connect(m_downloadReply, &QNetworkReply::finished,
            this, &ScreensaverVideoManager::onDownloadFinished);
}

void ScreensaverVideoManager::onDownloadProgress(qint64 received, qint64 total)
{
    if (total > 0 && m_totalToDownload > 0) {
        // Calculate overall progress for this download session
        double videoProgress = static_cast<double>(received) / total;
        m_downloadProgress = (m_downloadedCount + videoProgress) / m_totalToDownload;
        emit downloadProgressChanged();
    }
}

void ScreensaverVideoManager::onDownloadFinished()
{
    if (!m_downloadReply || !m_downloadFile) {
        return;
    }

    bool success = (m_downloadReply->error() == QNetworkReply::NoError);
    QString errorString = m_downloadReply->errorString();

    m_downloadFile->close();
    m_downloadReply->deleteLater();
    m_downloadReply = nullptr;

    if (!success) {
        m_downloadFile->remove();
        delete m_downloadFile;
        m_downloadFile = nullptr;
        emit downloadError(errorString);

        // Try next video
        QTimer::singleShot(1000, this, &ScreensaverVideoManager::processDownloadQueue);
        return;
    }

    // Validate index is still valid (catalog may have been refreshed during async download)
    if (m_currentDownloadIndex < 0 || m_currentDownloadIndex >= m_catalog.size()) {
//                   << "is now invalid (catalog size:" << m_catalog.size() << "), discarding";
        m_downloadFile->remove();
        delete m_downloadFile;
        m_downloadFile = nullptr;
        QTimer::singleShot(100, this, &ScreensaverVideoManager::processDownloadQueue);
        return;
    }

    const VideoItem& item = m_catalog[m_currentDownloadIndex];
    QString cachePath = getCachePath(item);
    QString tempPath = cachePath + ".tmp";

    // Verify SHA256 if available
    if (!item.sha256.isEmpty()) {
        if (!verifySha256(tempPath, item.sha256)) {
            m_downloadFile->remove();
            delete m_downloadFile;
            m_downloadFile = nullptr;

            // Try next video
            QTimer::singleShot(1000, this, &ScreensaverVideoManager::processDownloadQueue);
            return;
        }
    }

    // Rename temp file to final
    QFile::remove(cachePath);  // Remove any existing file
    if (!QFile::rename(tempPath, cachePath)) {
        QFile::remove(tempPath);
        delete m_downloadFile;
        m_downloadFile = nullptr;

        QTimer::singleShot(1000, this, &ScreensaverVideoManager::processDownloadQueue);
        return;
    }

    delete m_downloadFile;
    m_downloadFile = nullptr;

    // Update cache index (keyed by video URL)
    QString cacheKey = buildVideoUrl(item);
    CachedVideo cv;
    cv.localPath = cachePath;
    cv.sha256 = item.sha256;
    cv.bytes = QFileInfo(cachePath).size();
    cv.lastAccessed = QDateTime::currentDateTimeUtc();
    cv.catalogId = item.id;

    m_cacheIndex[cacheKey] = cv;
    m_cacheUsedBytes += cv.bytes;
    m_downloadedCount++;

//             << "(" << (cv.bytes / 1024 / 1024) << "MB)"
//             << "[" << m_downloadedCount << "/" << m_totalToDownload << "]";

    emit cacheUsedBytesChanged();
    emit videoReady(cachePath);

    // Update rate limit tracking (only for videos, not images)
    if (item.isVideo() && isRateLimited()) {
        m_lastDownloadTime = QDateTime::currentDateTimeUtc();
        m_settings->setValue("screensaver/lastDownloadTime", m_lastDownloadTime.toString(Qt::ISODate));
        emit rateLimitedChanged();
    }

    // Save cache index after each download so progress isn't lost when app is killed
    saveCacheIndex();

    // Continue with queue
    QTimer::singleShot(100, this, &ScreensaverVideoManager::processDownloadQueue);
}

// Video selection and playback
int ScreensaverVideoManager::selectNextVideoIndex()
{
    if (m_catalog.isEmpty()) {
        return -1;
    }

    // For personal media, all items are available (already local)
    if (m_selectedCategoryId == "personal") {
        QList<int> indices;
        for (int i = 0; i < m_catalog.size(); ++i) {
            if (i == m_lastPlayedIndex && m_catalog.size() > 1) continue;  // Avoid immediate repeat
            indices.append(i);
        }
        if (indices.isEmpty()) {
            return -1;
        }
        int randIndex = QRandomGenerator::global()->bounded(static_cast<int>(indices.size()));
        return indices[randIndex];
    }

    // Only play cached videos - no streaming
    // First, collect all cached video indices
    QList<int> allCachedIndices;
    for (int i = 0; i < m_catalog.size(); ++i) {
        if (isVideoCached(m_catalog[i])) {
            allCachedIndices.append(i);
        }
    }

    if (allCachedIndices.isEmpty()) {
        // No cached videos yet - return -1 to show fallback
        return -1;
    }

    // If only one video cached, play it (even if it's a repeat)
    if (allCachedIndices.size() == 1) {
        return allCachedIndices.first();
    }

    // Multiple videos cached - avoid immediate repeat by excluding last played
    QList<int> availableIndices;
    for (int idx : allCachedIndices) {
        if (idx != m_lastPlayedIndex) {
            availableIndices.append(idx);
        }
    }

    // Random selection from available videos
    int randIndex = QRandomGenerator::global()->bounded(static_cast<int>(availableIndices.size()));
    return availableIndices[randIndex];
}

QString ScreensaverVideoManager::getNextVideoSource()
{
    int index = selectNextVideoIndex();
    if (index < 0) {
        return QString();
    }

    const VideoItem& item = m_catalog[index];
    m_lastPlayedIndex = index;

    // Update current media info for credits display and type
    m_currentVideoAuthor = item.author;
    m_currentItemIsImage = item.isImage();

    // Handle personal media - files are stored directly in personal folder
    if (m_selectedCategoryId == "personal") {
        // For personal media, sourceUrl contains the upload date in ISO format
        QDateTime uploadDate = QDateTime::fromString(item.sourceUrl, Qt::ISODate);
        if (uploadDate.isValid()) {
            m_currentMediaDate = uploadDate.toString("MMMM d, yyyy");
        } else {
            m_currentMediaDate.clear();
        }
        m_currentVideoSourceUrl.clear();  // No external source for personal media
        emit currentVideoChanged();
        QString personalDir = m_cacheDir + "/personal";
        QString localPath = personalDir + "/" + item.path;
        return QUrl::fromLocalFile(localPath).toString();
    }

    // For catalog media, use regular source URL and clear date
    m_currentVideoSourceUrl = item.sourceUrl.isEmpty() ? item.authorUrl : item.sourceUrl;
    m_currentMediaDate.clear();
    emit currentVideoChanged();

    // Return cached media path (keyed by media URL)
    QString cacheKey = buildVideoUrl(item);
    QString localPath = m_cacheIndex[cacheKey].localPath;
    return QUrl::fromLocalFile(localPath).toString();
}

QString ScreensaverVideoManager::validatedSelectedMediaPath(const QString& source,
                                                             QString* contentType) const
{
    if (contentType)
        contentType->clear();
    const QUrl url(source);
    if (!url.isLocalFile())
        return {};

    const QFileInfo fileInfo(url.toLocalFile());
    if (!fileInfo.exists() || !fileInfo.isFile() || fileInfo.size() <= 0
        || fileInfo.size() > 2LL * 1024 * 1024 * 1024)
        return {};
    const QString path = fileInfo.canonicalFilePath();
    const QString cacheRoot = QFileInfo(m_cacheDir).canonicalFilePath();
    if (path.isEmpty() || cacheRoot.isEmpty()
        || !path.startsWith(cacheRoot + QLatin1Char('/')))
        return {};

    const QString suffix = fileInfo.suffix().toLower();
    QString type;
    if (m_currentItemIsImage) {
        if (suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg"))
            type = QStringLiteral("image/jpeg");
        else if (suffix == QStringLiteral("png"))
            type = QStringLiteral("image/png");
        else if (suffix == QStringLiteral("gif"))
            type = QStringLiteral("image/gif");
        else if (suffix == QStringLiteral("webp"))
            type = QStringLiteral("image/webp");
    } else {
        if (suffix == QStringLiteral("mp4") || suffix == QStringLiteral("mov"))
            type = suffix == QStringLiteral("mp4") ? QStringLiteral("video/mp4")
                                                    : QStringLiteral("video/quicktime");
        else if (suffix == QStringLiteral("webm"))
            type = QStringLiteral("video/webm");
        else if (suffix == QStringLiteral("avi"))
            type = QStringLiteral("video/x-msvideo");
    }
    if (type.isEmpty())
        return {};
    if (contentType)
        *contentType = type;
    return path;
}

QVariantMap ScreensaverVideoManager::getNextMediaTicket()
{
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    while (!m_mediaTicketOrder.isEmpty()) {
        const auto it = m_mediaTickets.constFind(m_mediaTicketOrder.first());
        if (it == m_mediaTickets.cend()) {
            m_mediaTicketOrder.removeFirst();
            continue;
        }
        if (it->createdUtc.secsTo(nowUtc) < mediaTicketLifetimeSeconds())
            break;
        m_mediaTickets.remove(m_mediaTicketOrder.takeFirst());
    }

    const QString source = getNextVideoSource();
    if (source.isEmpty())
        return {};

    QString contentType;
    const QString canonicalPath = validatedSelectedMediaPath(source, &contentType);
    if (canonicalPath.isEmpty())
        return {};

    const QFileInfo fileInfo(canonicalPath);
    QString ticket;
    do {
        ticket = QUuid::createUuid().toString(QUuid::WithoutBraces).toLower();
    } while (m_mediaTickets.contains(ticket));

    TicketEntry entry;
    entry.media.path = canonicalPath;
    entry.media.contentType = contentType;
    entry.media.size = fileInfo.size();
    entry.media.personal = isPersonalCategory();
    entry.managerSource = source;
    entry.createdUtc = QDateTime::currentDateTimeUtc();
    m_mediaTickets.insert(ticket, entry);
    m_mediaTicketOrder.append(ticket);
    while (m_mediaTicketOrder.size() > 8) {
        m_mediaTickets.remove(m_mediaTicketOrder.takeFirst());
    }

    const int selectedIndex = m_lastPlayedIndex;
    const int duration = selectedIndex >= 0 && selectedIndex < m_catalog.size()
        ? m_catalog.at(selectedIndex).durationSeconds : m_imageDisplayDuration;
    return {
        {QStringLiteral("ticket"), ticket},
        {QStringLiteral("isImage"), m_currentItemIsImage},
        {QStringLiteral("author"), m_currentVideoAuthor},
        {QStringLiteral("sourceUrl"), m_currentVideoSourceUrl},
        {QStringLiteral("mediaDate"), m_currentMediaDate},
        {QStringLiteral("durationSeconds"), duration}
    };
}

bool ScreensaverVideoManager::resolveMediaTicket(const QString& ticket,
                                                  ScreensaverMediaTicket* result,
                                                  const QDateTime& nowUtc) const
{
    static const QRegularExpression validTicket(
        QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"));
    if (!result || !validTicket.match(ticket).hasMatch())
        return false;
    const auto it = m_mediaTickets.constFind(ticket);
    if (it == m_mediaTickets.cend())
        return false;
    const QDateTime checkedAt = nowUtc.isValid() ? nowUtc.toUTC() : QDateTime::currentDateTimeUtc();
    if (it->createdUtc.secsTo(checkedAt) >= mediaTicketLifetimeSeconds())
        return false;
    const QFileInfo fileInfo(it->media.path);
    const QString cacheRoot = QFileInfo(m_cacheDir).canonicalFilePath();
    if (!fileInfo.exists() || !fileInfo.isFile() || fileInfo.size() != it->media.size
        || fileInfo.canonicalFilePath() != it->media.path || cacheRoot.isEmpty()
        || !it->media.path.startsWith(cacheRoot + QLatin1Char('/')))
        return false;
    *result = it->media;
    return true;
}

bool ScreensaverVideoManager::markMediaTicketPlayed(const QString& ticket)
{
    ScreensaverMediaTicket resolved;
    if (!resolveMediaTicket(ticket, &resolved))
        return false;
    const auto it = m_mediaTickets.find(ticket);
    if (it == m_mediaTickets.end())
        return false;
    markVideoPlayed(it->managerSource);
    m_mediaTickets.erase(it);
    m_mediaTicketOrder.removeAll(ticket);
    return true;
}

bool ScreensaverVideoManager::markMediaTicketCorrupt(const QString& ticket)
{
    ScreensaverMediaTicket resolved;
    if (!resolveMediaTicket(ticket, &resolved) || resolved.personal)
        return false;
    const auto it = m_mediaTickets.find(ticket);
    if (it == m_mediaTickets.end())
        return false;
    markVideoCorrupt(it->managerSource);
    m_mediaTickets.erase(it);
    m_mediaTicketOrder.removeAll(ticket);
    return true;
}

void ScreensaverVideoManager::markVideoPlayed(const QString& source)
{
    // Update last accessed time for LRU tracking
    for (auto it = m_cacheIndex.begin(); it != m_cacheIndex.end(); ++it) {
        if (source.contains(it.value().localPath) ||
            QUrl::fromLocalFile(it.value().localPath).toString() == source) {
            it.value().lastAccessed = QDateTime::currentDateTimeUtc();
            saveCacheIndex();
            break;
        }
    }
}

void ScreensaverVideoManager::markVideoCorrupt(const QString& source)
{
    // Normalize the caller's path so we can compare against `localPath` by
    // EXACT equality. A substring match is unsafe here: filenames embed the
    // numeric catalog id as a prefix (e.g. `42_<hash>.mp4` vs
    // `142_<hash>.mp4`), so a longer path could trigger a `contains()` match
    // against a shorter entry and we would delete the wrong file.
    const QString fileUrl = source;                // e.g. "file:///.../42_xxx.mp4"
    const QString rawPath = QUrl(source).toLocalFile();  // e.g. "/.../42_xxx.mp4"

    for (auto it = m_cacheIndex.begin(); it != m_cacheIndex.end(); ++it) {
        const QString& localPath = it.value().localPath;
        const QString entryUrl = QUrl::fromLocalFile(localPath).toString();
        if (localPath != rawPath && localPath != fileUrl && entryUrl != fileUrl) {
            continue;
        }

        const int catalogId = it.value().catalogId;
        SCREENSAVER_WARN_STDERR("Cache",
            QStringLiteral("Marking corrupt and deleting %1").arg(localPath));
        QFile::remove(localPath);
        m_cacheIndex.erase(it);
        // updateCacheUsedBytes() emits cacheUsedBytesChanged() itself when the
        // total changes — don't double-emit here.
        updateCacheUsedBytes();
        saveCacheIndex();

        // Re-queue the just-dropped item. `startBackgroundDownload()` early-
        // returns when `m_isDownloading` is true, which would otherwise leave
        // the deleted catalog item un-fetched until the next catalog refresh.
        // Append directly to the queue in that case so the in-flight download
        // chain picks it up via `processDownloadQueue()`.
        if (m_isDownloading) {
            for (int i = 0; i < m_catalog.size(); ++i) {
                if (m_catalog[i].id == catalogId) {
                    m_downloadQueue.append(i);
                    m_totalToDownload++;
                    break;
                }
            }
        } else {
            startBackgroundDownload();
        }
        return;
    }
    // Not found in the catalog cache index — likely personal media (handled by
    // deletePersonalMedia) or already evicted. Either way, no further action.
}

QVariantList ScreensaverVideoManager::creditsList() const
{
    QVariantList credits;

    for (const VideoItem& item : std::as_const(m_catalog)) {
        QVariantMap credit;
        credit["author"] = item.author;
        credit["authorUrl"] = item.authorUrl;
        credit["sourceUrl"] = item.sourceUrl;
        credit["duration"] = item.durationSeconds;
        credits.append(credit);
    }

    return credits;
}

QString ScreensaverVideoManager::getExternalCachePath() const
{
#if defined(Q_OS_ANDROID)
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        QString extPath = m_profileStorage->externalProfilesPath();
        if (!extPath.isEmpty()) {
            // Use Documents/Decenza/screensaver instead of Documents/Decenza/screensaver_videos
            // to keep path shorter and cleaner
            return extPath + "/screensaver";
        }
    }
#endif
    return QString();
}

QString ScreensaverVideoManager::getFallbackCachePath() const
{
#if defined(Q_OS_ANDROID)
    const QStringList appDataPaths = QStandardPaths::standardLocations(QStandardPaths::AppDataLocation);
    QString externalPath;
    for (const QString& path : appDataPaths) {
        if (path.contains("/Android/data/")) {
            externalPath = path;
            break;
        }
    }
    if (externalPath.isEmpty() && !appDataPaths.isEmpty()) {
        externalPath = appDataPaths.first();
    }
    return externalPath + "/screensaver_videos";
#elif defined(Q_OS_IOS)
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return dataPath + "/screensaver_videos";
#else
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dataPath + "/screensaver_videos";
#endif
}

void ScreensaverVideoManager::updateCacheDirectory()
{
    QString externalPath = getExternalCachePath();
    if (!externalPath.isEmpty()) {
        m_cacheDir = externalPath;
    } else {
        m_cacheDir = getFallbackCachePath();
    }
}

void ScreensaverVideoManager::migrateCacheToExternal()
{
    QString externalPath = getExternalCachePath();
    if (externalPath.isEmpty()) {
        return;
    }

    QString fallbackPath = getFallbackCachePath();
    if (fallbackPath == externalPath) {
        return;
    }

    QDir fallbackDir(fallbackPath);
    if (!fallbackDir.exists()) {
        updateCacheDirectory();
        return;
    }

    // Create external directory. A failure here makes every move below fail, so
    // abort rather than pressing on and repointing m_cacheDir at a directory
    // that does not exist — that combination silently discards the whole index.
    QDir externalDir(externalPath);
    if (!externalDir.exists() && !externalDir.mkpath(".")) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Cannot create external cache dir %1 — staying on %2 and leaving the cache intact").arg(externalPath).arg(fallbackPath));
        return;
    }

    // Migrate cache index and files
    const QStringList files = fallbackDir.entryList(QDir::Files);
    int migrated = 0;
    // Filenames that could not be moved. Their index entries must keep pointing
    // at the fallback directory: the file is still there, and rewriting the path
    // to a destination it never reached orphans it (see the rewrite loop below).
    QSet<QString> failedToMove;

    for (const QString& file : files) {
        QString srcPath = fallbackDir.filePath(file);
        QString destPath = externalDir.filePath(file);

        // Skip if already exists in destination
        if (QFile::exists(destPath)) {
            QFile::remove(srcPath);
            continue;
        }

        // Move file to external storage
        if (QFile::rename(srcPath, destPath)) {
            migrated++;
        } else {
            // If rename fails (cross-filesystem), try copy+delete
            if (QFile::copy(srcPath, destPath)) {
                QFile::remove(srcPath);
                migrated++;
            } else {
                failedToMove.insert(file);
                SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Cache migration: could not move %1 to %2 - rename and copy both failed. Leaving it in %3 and keeping the index entry pointed there.").arg(file).arg(externalPath).arg(fallbackPath));
            }
        }
    }


    // Update cache index paths — but only for files that actually arrived.
    // Rewriting the path of a file that failed to move points the index at
    // something that does not exist; loadCacheIndex() drops any entry whose
    // localPath is missing, so the file would be orphaned in the fallback
    // directory: still occupying space, no longer tracked, and re-downloaded.
    for (auto it = m_cacheIndex.begin(); it != m_cacheIndex.end(); ++it) {
        QString oldPath = it.value().localPath;
        if (oldPath.startsWith(fallbackPath)) {
            QString filename = QFileInfo(oldPath).fileName();
            if (failedToMove.contains(filename))
                continue;
            it.value().localPath = externalDir.filePath(filename);
        }
    }

    if (!failedToMove.isEmpty()) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Cache migration incomplete: %1 moved, %2 left in %3 - those remain usable from there.").arg(migrated).arg(failedToMove.size()).arg(fallbackPath));
    }

    // Update cache directory and save index. If the index cannot be persisted,
    // put m_cacheDir back: an index describing the new location that was never
    // written is worse than not having migrated at all, because the next start
    // reads the OLD index and finds nothing where it points.
    const QString previousCacheDir = m_cacheDir;
    m_cacheDir = externalPath;
    if (!saveCacheIndex()) {
        SCREENSAVER_WARN_STDERR("Video", QStringLiteral("Cache index could not be saved after migration — reverting cache dir to %1").arg(previousCacheDir));
        m_cacheDir = previousCacheDir;
    } else {
        movePersonalMedia(fallbackPath, externalPath);
        reloadPersonalMedia();
    }

    // Try to remove old fallback directory if empty
    fallbackDir.rmdir(".");
}

void ScreensaverVideoManager::movePersonalMedia(const QString& fromRoot, const QString& toRoot)
{
    const QString fromDir = fromRoot + "/personal";
    const QString toDir = toRoot + "/personal";
    const QList<VideoItem> source = readPersonalCatalog(fromDir);
    if (source.isEmpty())
        return;
    if (!QDir().mkpath(toDir)) {
        SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Cannot create %1 - personal media stays in %2").arg(toDir, fromDir));
        return;
    }

    QList<VideoItem> merged = readPersonalCatalog(toDir);
    int nextId = 1;
    for (const VideoItem& item : std::as_const(merged))
        nextId = qMax(nextId, item.id + 1);

    // Plan every move, then write the merged catalog BEFORE touching a file: if
    // that write fails, nothing has moved and the old root is still complete.
    struct PlannedMove { VideoItem from; VideoItem to; };
    QList<PlannedMove> plan;
    QList<VideoItem> left;
    for (const VideoItem& item : source) {
        const QString name = personalOriginalName(item);
        const bool nameTaken = std::any_of(merged.cbegin(), merged.cend(), [&name](const VideoItem& existing) {
            return personalOriginalName(existing).compare(name, Qt::CaseInsensitive) == 0;
        });
        // Renumber so the merged catalog's ids and file names cannot collide.
        const QString idPrefix = personalStoredName(item.id, QString());
        const QString baseName = item.path.startsWith(idPrefix) ? item.path.mid(idPrefix.size()) : item.path;
        VideoItem target = item;
        target.id = nextId;
        target.path = personalStoredName(nextId, baseName);
        if (nameTaken || QFile::exists(toDir + "/" + target.path)) {
            left.append(item);
            continue;
        }
        ++nextId;
        merged.append(target);
        plan.append({item, target});
    }
    if (!plan.isEmpty() && !writePersonalCatalog(toDir, merged)) {
        SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Cannot write the catalog in %1 - personal media stays in %2").arg(toDir, fromDir));
        return;
    }

    bool anyMoveFailed = false;
    for (const PlannedMove& move : std::as_const(plan)) {
        const QString fromPath = fromDir + "/" + move.from.path;
        const QString toPath = toDir + "/" + move.to.path;
        bool moved = QFile::rename(fromPath, toPath);
        if (!moved && QFile::copy(fromPath, toPath)) {
            moved = true;
            QFile::remove(fromPath);  // A copy left in the old root is unlisted and harmless.
        }
        if (!moved) {
            left.append(move.from);
            merged.removeIf([&move](const VideoItem& item) { return item.id == move.to.id; });
            anyMoveFailed = true;
            continue;
        }
        if (m_settings->theme()->backgroundImagePath() == fromPath)
            m_settings->theme()->setBackgroundImagePath(toPath);
    }
    // Best effort: readPersonalCatalog() already skips entries whose file is missing.
    if (anyMoveFailed)
        writePersonalCatalog(toDir, merged);

    if (left.isEmpty()) {
        QFile::remove(fromDir + "/catalog.json");
        QDir(fromDir).rmdir(QStringLiteral("."));
    } else {
        writePersonalCatalog(fromDir, left);
        SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("%1 personal media file(s) could not move (name already in %2, or the move failed); left in %3")
                                                .arg(left.size()).arg(toDir, fromDir));
    }
    SCREENSAVER_INFO_STDERR("Personal", QStringLiteral("Moved %1 personal media file(s) from %2 to %3")
                                            .arg(source.size() - left.size()).arg(fromDir, toDir));
}

// ============================================================================
// Personal Media Management
// ============================================================================

void ScreensaverVideoManager::reloadPersonalMedia()
{
    loadPersonalCatalog();
    emit personalMediaChanged();
    adoptUnlistedPersonalMedia();
}

void ScreensaverVideoManager::adoptUnlistedPersonalMedia()
{
    if (m_personalScanInFlight) {
        m_personalScanAgain = true;
        return;
    }

    const QString personalDir = personalMediaDirectory();
    QSet<QString> listedPaths;
    QSet<QString> listedNames;
    for (const VideoItem& item : std::as_const(m_personalCatalog)) {
        listedPaths.insert(item.path);
        listedNames.insert(personalOriginalName(item).toCaseFolded());
    }

    m_personalScanInFlight = true;
    m_personalScanCancelled = std::make_shared<std::atomic_bool>(false);
    const auto cancelled = m_personalScanCancelled;
    const QPointer<ScreensaverVideoManager> guard(this);
    QObject* context = QCoreApplication::instance();
    // Listing shared storage and preparing each file (ffmpeg for video) both
    // run off the main thread. The guard is only read on the main thread,
    // after the queued hop. The last hop always posts, cancelled or not, so
    // m_personalScanInFlight is always cleared.
    QThreadPool::globalInstance()->start(QRunnable::create([guard, context, personalDir, listedPaths, listedNames, cancelled] {
        // Size and time identify the file the scan prepared: a file still
        // being copied, or replaced while it was prepared, is left alone.
        struct CopiedFile { QString path; QString name; qint64 size; QDateTime modified; };
        QList<CopiedFile> copied;
        // Root files only: uploads and restores stage in hidden subdirectories.
        const QFileInfoList files = QDir(personalDir).entryInfoList(QDir::Files | QDir::NoSymLinks);
        for (const QFileInfo& file : files) {
            const QString name = file.fileName();
            if (listedPaths.contains(name) || !PersonalMediaPreparation::acceptsFileName(name))
                continue;
            if (listedNames.contains(name.toCaseFolded())) {
                SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Not adding copied file %1: personal media already has one with that name").arg(name));
                continue;
            }
            copied.append({file.absoluteFilePath(), name, file.size(), file.lastModified()});
        }
        if (!copied.isEmpty())
            SCREENSAVER_INFO_STDERR("Personal", QStringLiteral("Adding %1 file(s) copied into %2").arg(copied.size()).arg(personalDir));

        for (const CopiedFile& file : copied) {
            if (cancelled->load(std::memory_order_relaxed))
                break;
            const auto stage = createImportStage(personalDir);
            PersonalMediaPreparation::Result prepared;
            if (!stage->isValid())
                prepared.reason = QStringLiteral("temporaryStorageUnavailable");
            else
                prepared = PersonalMediaPreparation::prepare(file.path, file.name, stage->path(), cancelled);
            QMetaObject::invokeMethod(context, [guard, stage, prepared, file, cancelled] {
                // A clear or replace restore cancels the scan: nothing it
                // prepared may land in the catalog that replaced the old one.
                if (!guard || cancelled->load(std::memory_order_relaxed))
                    return;
                if (!prepared.reason.isEmpty()) {
                    SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Could not add copied file %1: %2").arg(file.name, prepared.reason));
                    return;
                }
                const QFileInfo now(file.path);
                if (!now.isFile() || now.size() != file.size || now.lastModified() != file.modified) {
                    SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Not adding copied file %1: it changed while it was prepared").arg(file.name));
                    return;
                }
                const QDateTime date = prepared.mediaDate.isValid() ? prepared.mediaDate : file.modified;
                if (!guard->adoptPreparedPersonalMedia(prepared.path, file.name, date)) {
                    SCREENSAVER_WARN_STDERR("Personal", QStringLiteral("Could not add copied file %1: adoption failed").arg(file.name));
                    return;
                }
                QFile::remove(file.path);
                SCREENSAVER_INFO_STDERR("Personal", QStringLiteral("Added copied file %1").arg(file.name));
            }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(context, [guard] {
            if (!guard)
                return;
            guard->m_personalScanInFlight = false;
            if (std::exchange(guard->m_personalScanAgain, false))
                guard->adoptUnlistedPersonalMedia();
        }, Qt::QueuedConnection);
    }));
}

void ScreensaverVideoManager::loadPersonalCatalog()
{
    m_personalCatalog = readPersonalCatalog(m_cacheDir + "/personal");
}

void ScreensaverVideoManager::savePersonalCatalog()
{
    writePersonalCatalog(m_cacheDir + "/personal", m_personalCatalog);
}

int ScreensaverVideoManager::generatePersonalMediaId() const
{
    int maxId = 0;
    for (const VideoItem& item : std::as_const(m_personalCatalog)) {
        if (item.id > maxId) {
            maxId = item.id;
        }
    }
    return maxId + 1;
}

bool ScreensaverVideoManager::addPersonalMedia(const QString& filePath, const QString& originalName, const QDateTime& mediaDate)
{
    QFileInfo fileInfo(filePath);
    if (!fileInfo.exists()) {
        return false;
    }

    // Determine media type from extension
    QString ext = fileInfo.suffix().toLower();
    MediaType type;
    if (ext == "mp4" || ext == "webm" || ext == "mov" || ext == "avi") {
        type = MediaType::Video;
    } else if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "gif" || ext == "webp") {
        type = MediaType::Image;
    } else {
        return false;
    }

    // Resizing can give the input a temporary basename; retain the upload name
    // separately so presentation and duplicate checks survive that conversion.
    QString checkName = originalName.isEmpty() ? fileInfo.fileName() : originalName;
    if (hasPersonalMediaWithName(checkName)) {
        QFile::remove(filePath);  // Clean up temp file
        return false;  // Already exists
    }

    // Create personal media directory
    QString personalDir = m_cacheDir + "/personal";
    QDir().mkpath(personalDir);

    // Generate unique ID and filename
    int newId = generatePersonalMediaId();
    QString targetFilename = personalStoredName(newId, fileInfo.fileName());
    QString targetPath = personalDir + "/" + targetFilename;

    // Move file to personal directory (or copy if on different filesystem)
    if (filePath != targetPath) {
        if (QFile::exists(targetPath)) {
            QFile::remove(targetPath);
        }
        if (!QFile::rename(filePath, targetPath)) {
            // Try copy+delete
            if (!QFile::copy(filePath, targetPath)) {
                return false;
            }
            QFile::remove(filePath);
        }
    }

    // Create catalog entry
    VideoItem item;
    item.id = newId;
    item.type = type;
    item.path = targetFilename;
    item.originalName = checkName;
    item.durationSeconds = (type == MediaType::Video) ? 30 : m_imageDisplayDuration;
    item.author = "Personal";
    // Use provided media date (from EXIF/metadata) or fall back to current time
    QDateTime dateToStore = mediaDate.isValid() ? mediaDate : QDateTime::currentDateTime();
    item.sourceUrl = dateToStore.toString(Qt::ISODate);
    item.bytes = QFileInfo(targetPath).size();

    m_personalCatalog.append(item);
    savePersonalCatalog();

    // Personal media doesn't count against streaming cache limit
    emit personalMediaChanged();

//             << "type:" << (type == MediaType::Video ? "video" : "image")
//             << "size:" << (item.bytes / 1024) << "KB";

    return true;
}

bool ScreensaverVideoManager::personalMediaTypeForFile(const QString& filePath, MediaType* type)
{
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == "mp4" || ext == "webm" || ext == "mov" || ext == "avi") {
        if (type) *type = MediaType::Video;
        return true;
    }
    if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "gif" || ext == "webp") {
        if (type) *type = MediaType::Image;
        return true;
    }
    return false;
}

std::shared_ptr<QTemporaryDir> ScreensaverVideoManager::createImportStage(const QString& personalRoot)
{
    return std::make_shared<QTemporaryDir>(QDir(personalRoot).filePath(kImportStagePrefix + QStringLiteral("XXXXXX")));
}

bool ScreensaverVideoManager::adoptPreparedPersonalMedia(const QString& filePath,
                                                         const QString& originalName,
                                                         const QDateTime& mediaDate,
                                                         int durationSeconds)
{
    const QFileInfo input(filePath);
    const QString personalDir = QDir(personalMediaDirectory()).absolutePath();
    const QString inputDir = QDir::cleanPath(input.absolutePath());
    const QDir personalRoot(personalDir);
    const bool inPersonalRoot = inputDir == QDir::cleanPath(personalDir);
    const bool inRestoreStage = personalRoot.exists(QFileInfo(inputDir).fileName())
        && inputDir.startsWith(QDir::cleanPath(personalDir) + QDir::separator())
        && (QFileInfo(inputDir).fileName().startsWith(QStringLiteral(".restore-"))
            || QFileInfo(inputDir).fileName().startsWith(kImportStagePrefix));
    if (!input.isFile() || input.isSymLink() || (!inPersonalRoot && !inRestoreStage))
        return false;
    MediaType type;
    if (!personalMediaTypeForFile(filePath, &type))
        return false;
    const QString displayName = originalName.isEmpty() ? input.fileName() : originalName;
    if (hasPersonalMediaWithName(displayName)) return false;

    const int newId = generatePersonalMediaId();
    const QString targetFilename = personalStoredName(newId, input.fileName());
    const QString targetPath = QDir(personalDir).filePath(targetFilename);
    if (QFileInfo::exists(targetPath) || !QFile::rename(filePath, targetPath)) return false;

    VideoItem item;
    item.id = newId;
    item.type = type;
    item.path = targetFilename;
    item.originalName = displayName;
    item.durationSeconds = durationSeconds > 0 ? durationSeconds
        : ((type == MediaType::Video) ? 30 : m_imageDisplayDuration);
    item.author = "Personal";
    const QDateTime storedDate = mediaDate.isValid() ? mediaDate : QDateTime::currentDateTime();
    item.sourceUrl = storedDate.toString(Qt::ISODate);
    item.bytes = QFileInfo(targetPath).size();
    m_personalCatalog.append(item);
    savePersonalCatalog();
    emit personalMediaChanged();
    return true;
}

bool ScreensaverVideoManager::hasPersonalMediaWithName(const QString& originalName) const
{
    for (const VideoItem& existing : std::as_const(m_personalCatalog)) {
        if (personalOriginalName(existing).compare(originalName, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

QVariantList ScreensaverVideoManager::getPersonalMediaList() const
{
    QVariantList list;
    QString personalDir = m_cacheDir + "/personal";

    for (const VideoItem& item : std::as_const(m_personalCatalog)) {
        QString filePath = personalDir + "/" + item.path;
        // Skip catalog entries whose backing file is gone (matches
        // getCachedCatalogImages()'s filter below) — an unfiltered entry here
        // renders as a permanently blank, indistinguishable tile in the
        // background picker grid.
        if (!QFile::exists(filePath)) {
            continue;
        }

        QVariantMap map;
        map["id"] = item.id;
        map["type"] = item.isImage() ? "image" : "video";
        map["filename"] = personalOriginalName(item);
        map["path"] = filePath;
        map["bytes"] = item.bytes;
        map["author"] = item.author;
        list.append(map);
    }
    return list;
}

QVariantList ScreensaverVideoManager::getCachedCatalogImages() const
{
    QVariantList list;

    // Iterate m_cacheIndex directly rather than m_catalog: m_catalog only
    // holds the *currently selected* category's manifest (replaced wholesale
    // on category switch — see setSelectedCategoryId()), but m_cacheIndex
    // accumulates every downloaded file across every category ever visited,
    // and survives category switches. Filtering on m_catalog meant images
    // cached under a previously-selected category silently disappeared from
    // the picker the moment the user switched categories, even though the
    // files were still on disk. getCachePath() only ever writes catalog
    // images with these three extensions, so extension is a reliable
    // image/video discriminator here without needing the original VideoItem
    // (author is left blank — not otherwise available once the owning
    // category's catalog has been replaced).
    static const QSet<QString> kImageExtensions = {"jpg", "jpeg", "png"};

    for (auto it = m_cacheIndex.constBegin(); it != m_cacheIndex.constEnd(); ++it) {
        const CachedVideo& cv = it.value();
        if (!QFile::exists(cv.localPath)) {
            continue;
        }

        QString ext = QFileInfo(cv.localPath).suffix().toLower();
        if (!kImageExtensions.contains(ext)) {
            continue;
        }

        QVariantMap map;
        map["id"] = cv.catalogId;
        map["type"] = "image";
        map["filename"] = QFileInfo(cv.localPath).fileName();
        map["path"] = cv.localPath;
        map["bytes"] = cv.bytes;
        map["author"] = QString();
        if (it.key().startsWith(BASE_URL + QStringLiteral("/media/")))
            map["reference"] = it.key();
        list.append(map);
    }
    return list;
}

QString ScreensaverVideoManager::backgroundImageTokenForPath(const QString& path) const
{
    const QString canonicalPath = QFileInfo(path).canonicalFilePath();
    const QString canonicalRoot = QFileInfo(m_cacheDir).canonicalFilePath();
    if (canonicalPath.isEmpty() || canonicalRoot.isEmpty()) return {};
    const QString relative = QDir(canonicalRoot).relativeFilePath(canonicalPath);
    if (relative == QStringLiteral("..") || relative.startsWith(QStringLiteral("../"))
        || QDir::isAbsolutePath(relative)) return {};
    const QString suffix = QFileInfo(canonicalPath).suffix().toLower();
    if (suffix != QStringLiteral("png") && suffix != QStringLiteral("jpg")
        && suffix != QStringLiteral("jpeg")) return {};
    return QString::fromLatin1(QCryptographicHash::hash(
        m_backgroundImageTokenSecret + canonicalPath.toUtf8(),
        QCryptographicHash::Sha256).toHex());
}

QVariantList ScreensaverVideoManager::backgroundPickerImages(bool includeLocalPath) const
{
    QVariantList result;
    QSet<QString> seen;
    auto append = [&](const QVariantList& rows, bool personal) {
        for (const QVariant& value : rows) {
            if (result.size() >= 512) return;
            const QVariantMap row = value.toMap();
            const QString path = row.value(QStringLiteral("path")).toString();
            const QString token = backgroundImageTokenForPath(path);
            if (token.isEmpty() || seen.contains(token)) continue;
            seen.insert(token);
            QVariantMap safe;
            safe.insert(QStringLiteral("id"), token);
            safe.insert(QStringLiteral("filename"), row.value(QStringLiteral("filename")));
            safe.insert(QStringLiteral("bytes"), row.value(QStringLiteral("bytes")));
            safe.insert(QStringLiteral("personal"), personal);
            if (!personal && row.contains(QStringLiteral("reference")))
                safe.insert(QStringLiteral("reference"), row.value(QStringLiteral("reference")));
            if (includeLocalPath) safe.insert(QStringLiteral("path"), path);
            result.append(safe);
        }
    };
    append(getPersonalMediaList(), true);
    append(getCachedCatalogImages(), false);
    return result;
}

void ScreensaverVideoManager::watchBackgroundImageChanges(QObject* context,
                                                              std::function<void()> callback)
{
    connect(this, &ScreensaverVideoManager::personalMediaChanged, context, callback);
    connect(this, &ScreensaverVideoManager::cacheUsedBytesChanged, context, callback);
    connect(this, &ScreensaverVideoManager::cacheEnabledChanged, context, callback);
    connect(this, &ScreensaverVideoManager::catalogUpdated, context, callback);
}

QString ScreensaverVideoManager::resolveBackgroundImageToken(const QString& token) const
{
    if (token.size() != 64) return {};
    const QVariantList rows = backgroundPickerImages(true);
    for (const QVariant& value : rows) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("id")).toString() == token)
            return row.value(QStringLiteral("path")).toString();
    }
    return {};
}

bool ScreensaverVideoManager::deletePersonalMedia(int mediaId)
{
    QString personalDir = m_cacheDir + "/personal";

    for (int i = 0; i < m_personalCatalog.size(); ++i) {
        if (m_personalCatalog[i].id == mediaId) {
            VideoItem item = m_personalCatalog[i];
            QString filePath = personalDir + "/" + item.path;

            // Keep the catalog entry if the file stays, so it is not orphaned unlisted.
            if (QFile::exists(filePath) && !QFile::remove(filePath))
                return false;

            // If this was the active custom background, clear the setting rather
            // than leaving it pointing at a deleted file — ThemedPageBackground
            // falls back to the flat color fine on its own, but every other
            // consumer (card/bar/text scrims) only checks whether the path
            // string is non-empty, not whether it still resolves. Left stale,
            // the whole app would stay in "background active" translucent mode
            // over nothing.
            if (m_settings->theme()->backgroundImagePath() == filePath) {
                m_settings->theme()->setBackgroundImagePath("");
            }

            // Remove from catalog
            m_personalCatalog.removeAt(i);
            savePersonalCatalog();

            emit personalMediaChanged();

            return true;
        }
    }

    return false;
}

void ScreensaverVideoManager::clearPersonalMedia()
{
    // A scan still preparing hand-copied files must not add them afterwards.
    if (m_personalScanCancelled)
        m_personalScanCancelled->store(true, std::memory_order_relaxed);

    QString personalDir = m_cacheDir + "/personal";

    for (const VideoItem& item : std::as_const(m_personalCatalog)) {
        QString filePath = personalDir + "/" + item.path;
        if (QFile::exists(filePath)) {
            QFile::remove(filePath);
        }
        // See deletePersonalMedia() above for why this check matters.
        if (m_settings->theme()->backgroundImagePath() == filePath) {
            m_settings->theme()->setBackgroundImagePath("");
        }
    }

    m_personalCatalog.clear();
    savePersonalCatalog();

    // If personal category was selected, switch to first available category
    if (m_selectedCategoryId == "personal") {
        if (!m_categories.isEmpty()) {
            setSelectedCategoryId(m_categories.first().id);
        } else {
            // No categories available, set to empty
            m_selectedCategoryId.clear();
            emit selectedCategoryIdChanged();
        }
    }

    emit personalMediaChanged();
    emit categoriesChanged();

}
