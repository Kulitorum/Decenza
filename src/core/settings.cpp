#include "core/diagnosticlogging.h"
#include "settings.h"
#include "appsettings.h"
#include "settings_mqtt.h"
#include "settings_autowake.h"
#include "settings_hardware.h"
#include "settings_ai.h"
#include "settings_theme.h"
#include "settings_visualizer.h"
#include "settings_decent.h"
#include "settings_upload.h"
#include "settings_mcp.h"
#include "settings_brew.h"
#include "settings_dye.h"
#include "settings_network.h"
#include "settings_app.h"
#include "settings_calibration.h"
#include "settings_graph.h"
#include "grinderaliases.h"
#include "../ble/scales/scaletypeids.h"  // ScaleTypeIds::normalizeScaleTypeId (dependency-free)
#include <algorithm>
#include <QStandardPaths>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QUrl>
#include <QtMath>
#include <QColor>
#include <QUuid>
#include <QLocale>
#include <QGuiApplication>
#include <QStyleHints>
#include <QDesktopServices>
#include <QSet>
#include <QMap>
#include <QPair>

#ifdef Q_OS_IOS
#include "screensaver/iosbrightness.h"
#include "SafariViewHelper.h"
#endif

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#include <QCoreApplication>
#endif

Settings::Settings(QObject* parent)
    : QObject(parent)
    , m_mqtt(new SettingsMqtt(this))
    , m_autoWake(new SettingsAutoWake(this))
    , m_hardware(new SettingsHardware(this))
    , m_ai(new SettingsAI(this))
    , m_theme(new SettingsTheme(this))
    , m_visualizer(new SettingsVisualizer(this))
    , m_decent(new SettingsDecent(this))
    , m_upload(new SettingsUpload(this))
    , m_mcp(new SettingsMcp(this))
    , m_brew(new SettingsBrew(this))
    , m_dye(new SettingsDye(this))
    , m_network(new SettingsNetwork(this))
    , m_app(new SettingsApp(this))
    , m_calibration(new SettingsCalibration(this, this))
    , m_graph(new SettingsGraph(this))
{
    DIAG_DEBUG(APP, "Settings") << "system time format =" << QLocale::system().timeFormat(QLocale::ShortFormat)
             << "-> use12HourTime =" << m_app->use12HourTime();

    // On macOS, NSUserDefaults can return stale (empty) data if another instance of
    // the app just wrote to the same plist; without this re-read the defaults below
    // would overwrite existing settings.
    m_settings.sync();
    DIAG_DEBUG(APP, "Settings") << "sync() done, contains profile/favorites:" << m_settings.contains("profile/favorites");

    if (!m_settings.contains("profile/favorites")) {
        QJsonArray defaultFavorites;

        QJsonObject adaptive;
        adaptive["name"] = "Adaptive v3";
        adaptive["filename"] = "adaptive_v3";
        defaultFavorites.append(adaptive);

        QJsonObject blooming;
        blooming["name"] = "Blooming Espresso";
        blooming["filename"] = "blooming_espresso";
        defaultFavorites.append(blooming);

        QJsonObject dflowQ;
        dflowQ["name"] = "D-Flow / Q";
        dflowQ["filename"] = "d_flow_q";
        defaultFavorites.append(dflowQ);

        m_settings.setValue("profile/favorites", QJsonDocument(defaultFavorites).toJson());
        // A fresh install starts in usage order (profile-favorites-order).
        // Stamped here, not at ProfileManager's resolve-when-absent, because
        // by then these seeded favorites exist and would resolve to "custom".
        m_settings.setValue("profile/favoriteOrder", QStringLiteral("usage"));
    }

    // Invariant: if knownScales is non-empty, primaryAddress must match one
    // of its entries, AND the legacy scale/* keys (read by older code paths
    // and by main.cpp's initial setSavedScaleAddress wiring) must match the
    // primary. An orphan (stored entry with no matching primary) is invisible
    // in the Known Devices picker AND filtered out of discovery. A valid primary
    // with an empty/stale scale/address dead-ends startup auto-connect (#1281
    // follow-up): QML fires tryDirectConnectToScale from primaryScaleAddress, but
    // BLEManager loads m_savedScaleAddress from scale/address. Heal both
    // directions on launch.
    {
        const qsizetype scalesCount = m_settings.beginReadArray("knownScales/scales");
        QString promoteAddress, promoteType, promoteName;
        QSet<QString> addresses;
        QMap<QString, QPair<QString, QString>> entriesByAddress;
        for (qsizetype i = 0; i < scalesCount; ++i) {
            m_settings.setArrayIndex(static_cast<int>(i));
            const QString a = m_settings.value("address").toString();
            if (a.isEmpty()) continue;
            const QString t = m_settings.value("type").toString();
            const QString n = m_settings.value("name").toString();
            addresses.insert(a.toLower());
            entriesByAddress.insert(a.toLower(), {t, n});
            if (promoteAddress.isEmpty()) {
                promoteAddress = a;
                promoteType = t;
                promoteName = n;
            }
        }
        m_settings.endArray();

        if (!promoteAddress.isEmpty()) {
            const QString primary = m_settings.value("knownScales/primaryAddress").toString();
            if (primary.isEmpty() || !addresses.contains(primary.toLower())) {
                m_settings.setValue("knownScales/primaryAddress", promoteAddress);
                m_settings.setValue("scale/address", promoteAddress);
                m_settings.setValue("scale/type", promoteType);
                m_settings.setValue("scale/name", promoteName);
                DIAG_DEBUG(APP, "Settings") << "Repaired orphaned known scale — promoted"
                         << promoteName << promoteAddress << "to primary";
            } else {
                const QString legacyAddr = m_settings.value("scale/address").toString();
                if (legacyAddr.compare(primary, Qt::CaseInsensitive) != 0) {
                    const auto entry = entriesByAddress.value(primary.toLower());
                    m_settings.setValue("scale/address", primary);
                    m_settings.setValue("scale/type", entry.first);
                    m_settings.setValue("scale/name", entry.second);
                    DIAG_DEBUG(APP, "Settings") << "Repaired scale/address drift — synced legacy keys to primary"
                             << entry.second << primary;
                }
            }
        }
    }

    // Remote MCP stopped needing "Enable MCP Server", which now opens only the local
    // endpoint. Remote Access stored on with MCP off was remote MCP off: keep it off,
    // rather than start the public connector on upgrade.
    if (!m_settings.contains("migration/remoteMcpIndependentOfLocal")) {
        if (m_settings.value("mcp/remoteEnabled", false).toBool()
            && !m_settings.value("mcp/enabled", false).toBool())
            m_settings.setValue("mcp/remoteEnabled", false);
        m_settings.setValue("migration/remoteMcpIndependentOfLocal", true);
    }

    // Here rather than in the getter, which would need a const_cast.
    if (m_settings.value("mcp/apiKey", "").toString().isEmpty()) {
        m_settings.setValue("mcp/apiKey", QUuid::createUuid().toString(QUuid::WithoutBraces));
    }

    // Sub-objects do not call into other domains directly; Settings wires them.
    connect(m_calibration, &SettingsCalibration::sawLearningResetRequested, this, [this]() {
        m_brew->setHotWaterSawOffset(2.0);  // Back to default
        m_brew->setHotWaterSawSampleCount(0);
    });

    // Profile and recipe auto-load are mutually exclusive (recipe-auto-load).
    // Each setter no-ops when unchanged, so the cross-clear does not re-enter.
    connect(m_app, &SettingsApp::autoLoadProfileFilenameChanged, this, [this]() {
        if (!m_app->autoLoadProfileFilename().isEmpty())
            m_dye->setAutoLoadRecipeId(-1);
    });
    connect(m_dye, &SettingsDye::autoLoadRecipeIdChanged, this, [this]() {
        if (m_dye->autoLoadRecipeId() != -1)
            m_app->setAutoLoadProfileFilename("");
    });

    // Load-time reconciliation: the reactive cross-clear above only fires on
    // a live changed signal, so if both sides were ever simultaneously
    // persisted on disk (hand-edited config, an old import bundle, a direct
    // QSettings write), nothing would otherwise notice — and
    // qml/main.qml fires both loadAutoLoadProfileIfNeeded() and
    // loadAutoLoadRecipeIfNeeded() unconditionally on every trigger, so both
    // would silently race. Recipe wins, matching the tests' restore-order
    // convention (SettingsDye::autoLoadRecipeId restored last so it wins).
    if (!m_app->autoLoadProfileFilename().isEmpty() && m_dye->autoLoadRecipeId() != -1) {
        DIAG_WARN(APP, "Settings") << "both profile and recipe auto-load were persisted "
                      "simultaneously - clearing the profile side (recipe wins)";
        m_app->setAutoLoadProfileFilename("");
    }
}

// Machine settings
QString Settings::machineAddress() const {
    return m_settings.value("machine/address", "").toString();
}

void Settings::setMachineAddress(const QString& address) {
    if (machineAddress() != address) {
        m_settings.setValue("machine/address", address);
        emit machineAddressChanged();
    }
}

QString Settings::scaleAddress() const {
    return m_settings.value("scale/address", "").toString();
}

void Settings::setScaleAddress(const QString& address) {
    if (scaleAddress() != address) {
        m_settings.setValue("scale/address", address);
        emit scaleAddressChanged();
    }
}

QString Settings::scaleType() const {
    return m_settings.value("scale/type", "decent").toString();
}

void Settings::setScaleType(const QString& type) {
    // Persist the canonical type-id, never a display name — scaleType is a
    // rename-stable key for SAW learning / sensorLag / known scales.
    QString id = ScaleTypeIds::normalizeScaleTypeId(type);

    // Never persist an EMPTY id. removeKnownScale()'s auto-promote reaches here with
    // "" when the removed scale was primary and nothing is left to promote; once
    // stored, scaleType() returns it instead of the "decent" default, SAW pools become
    // "<profile>::" (orphaned once a scale is paired again) and sensorLag("") warns on
    // every shot. Fall back to the same default scaleType() would have used.
    if (id.isEmpty()) {
        // Logged because this SUBSTITUTES a specific scale the user may not own for a
        // genuinely-unknown state. Without it a support log shows scale/type = "decent"
        // with no way to tell whether the user owns a Decent scale or whether this
        // branch invented one.
        //
        // qDebug, not qWarning: setPrimaryScale(QString()) reaches here on a perfectly
        // ordinary path (clearing the primary, e.g. removing the last known scale).
        DIAG_DEBUG(APP, "Settings") << "setScaleType() called with an empty/unrecognized type"
                 << type << "- falling back to \"decent\". An empty key would orphan"
                 << "the SAW pool; see removeKnownScale()'s auto-promote.";
        id = QStringLiteral("decent");
    }

    if (scaleType() != id) {
        m_settings.setValue("scale/type", id);
        emit scaleTypeChanged();
    }
}

bool Settings::keepScaleOn() const {
    // Default true preserves legacy Decenza behaviour (scale stays BLE-connected
    // when the DE1 sleeps). Set to false to mirror de1app's default of powering
    // off and disconnecting the scale — useful for battery-only scales.
    return m_settings.value("scale/keepOn", true).toBool();
}

void Settings::setKeepScaleOn(bool keep) {
    if (keepScaleOn() != keep) {
        m_settings.setValue("scale/keepOn", keep);
        emit keepScaleOnChanged();
    }
}

QString Settings::scaleName() const {
    return m_settings.value("scale/name", "").toString();
}

void Settings::setScaleName(const QString& name) {
    if (scaleName() != name) {
        m_settings.setValue("scale/name", name);
        emit scaleNameChanged();
    }
}

// Multi-scale management
QVariantList Settings::knownScales() const {
    QVariantList result;
    QString primary = primaryScaleAddress();
    qsizetype count = m_settings.beginReadArray("knownScales/scales");
    for (qsizetype i = 0; i < count; ++i) {
        m_settings.setArrayIndex(static_cast<int>(i));
        QVariantMap scale;
        scale["address"] = m_settings.value("address").toString();
        scale["type"] = m_settings.value("type").toString();
        scale["name"] = m_settings.value("name").toString();
        scale["isPrimary"] = (scale["address"].toString().compare(primary, Qt::CaseInsensitive) == 0);
        result.append(scale);
    }
    m_settings.endArray();
    return result;
}

QStringList Settings::knownScaleAddresses() const {
    QStringList addresses;
    const QVariantList scales = knownScales();
    for (const QVariant& scale : scales)
        addresses << scale.toMap().value(QStringLiteral("address")).toString();
    return addresses;
}

void Settings::addKnownScale(const QString& address, const QString& type, const QString& name) {
    if (address.isEmpty()) return;

    const QString id = ScaleTypeIds::normalizeScaleTypeId(type);

    QVariantList scales = knownScales();

    // Both branches fall through to the invariant repair below, so a re-add of
    // an existing scale also fixes a missing primary.
    bool alreadyExists = false;
    for (qsizetype i = 0; i < scales.size(); ++i) {
        QVariantMap s = scales[i].toMap();
        if (s["address"].toString().compare(address, Qt::CaseInsensitive) == 0) {
            if (s["type"].toString() != id || s["name"].toString() != name) {
                s["type"] = id;
                s["name"] = name;
                scales[i] = s;
                writeKnownScales(scales);
            }
            alreadyExists = true;
            break;
        }
    }

    if (!alreadyExists) {
        QVariantMap newScale;
        newScale["address"] = address;
        newScale["type"] = id;
        newScale["name"] = name;
        newScale["isPrimary"] = false;
        scales.append(newScale);
        writeKnownScales(scales);
    }

    // Invariant: a non-empty knownScales list must have exactly one primary.
    // If no primary is currently set, auto-promote this entry — whether we
    // just added it or it already existed (primary can be cleared post-startup,
    // e.g. via mcptools_devices.cpp's clearSavedScale).
    //
    // Symmetric counterpart to removeKnownScale's auto-promote-next branch.
    // Without it the Known Devices picker can render with nothing selected even
    // though the user has known scales. See discussion under #1281.
    if (primaryScaleAddress().isEmpty()) {
        setPrimaryScale(address);
    }
}

void Settings::removeKnownScale(const QString& address) {
    QVariantList scales = knownScales();
    bool wasPrimary = (primaryScaleAddress().compare(address, Qt::CaseInsensitive) == 0);

    scales.erase(std::remove_if(scales.begin(), scales.end(), [&](const QVariant& v) {
        return v.toMap()["address"].toString().compare(address, Qt::CaseInsensitive) == 0;
    }), scales.end());

    writeKnownScales(scales);

    if (wasPrimary) {
        // Promote the next entry so knownScales never holds an unreachable orphan.
        QString nextAddr, nextType, nextName;
        for (const QVariant& v : scales) {
            QVariantMap s = v.toMap();
            const QString a = s["address"].toString();
            if (a.isEmpty()) continue;
            nextAddr = a;
            nextType = s["type"].toString();
            nextName = s["name"].toString();
            break;
        }
        m_settings.setValue("knownScales/primaryAddress", nextAddr);
        setScaleAddress(nextAddr);
        setScaleType(nextType);
        setScaleName(nextName);
        emit knownScalesChanged();
    }
}

void Settings::setPrimaryScale(const QString& address) {
    if (primaryScaleAddress().compare(address, Qt::CaseInsensitive) == 0)
        return;

    m_settings.setValue("knownScales/primaryAddress", address);

    // Sync legacy scale/* keys for backward compat
    QVariantList scales = knownScales();
    for (const QVariant& v : scales) {
        QVariantMap s = v.toMap();
        if (s["address"].toString().compare(address, Qt::CaseInsensitive) == 0) {
            setScaleAddress(address);
            setScaleType(s["type"].toString());
            setScaleName(s["name"].toString());
            break;
        }
    }

    emit knownScalesChanged();
}

QString Settings::primaryScaleAddress() const {
    return m_settings.value("knownScales/primaryAddress", "").toString();
}

bool Settings::isKnownScale(const QString& address) const {
    qsizetype count = m_settings.beginReadArray("knownScales/scales");
    for (qsizetype i = 0; i < count; ++i) {
        m_settings.setArrayIndex(static_cast<int>(i));
        if (m_settings.value("address").toString().compare(address, Qt::CaseInsensitive) == 0) {
            m_settings.endArray();
            return true;
        }
    }
    m_settings.endArray();
    return false;
}

void Settings::writeKnownScales(const QVariantList& scales) {
    m_settings.beginWriteArray("knownScales/scales", static_cast<int>(scales.size()));
    for (qsizetype i = 0; i < scales.size(); ++i) {
        m_settings.setArrayIndex(static_cast<int>(i));
        QVariantMap s = scales[i].toMap();
        m_settings.setValue("address", s["address"]);
        m_settings.setValue("type", s["type"]);
        m_settings.setValue("name", s["name"]);
    }
    m_settings.endArray();
    emit knownScalesChanged();
}

// FlowScale
bool Settings::useFlowScale() const {
    return m_settings.value("flow/useFlowScale", false).toBool();
}

void Settings::setUseFlowScale(bool enabled) {
    if (useFlowScale() != enabled) {
        m_settings.setValue("flow/useFlowScale", enabled);
        emit useFlowScaleChanged();
    }
}

// Scale connection alert dialogs
bool Settings::showScaleDialogs() const {
    return m_settings.value("scale/showDialogs", true).toBool();
}

void Settings::setShowScaleDialogs(bool enabled) {
    if (showScaleDialogs() != enabled) {
        m_settings.setValue("scale/showDialogs", enabled);
        emit showScaleDialogsChanged();
    }
}

// Refractometer
QString Settings::savedRefractometerAddress() const {
    return m_settings.value("refractometer/address", "").toString();
}

void Settings::setSavedRefractometerAddress(const QString& address) {
    if (savedRefractometerAddress() != address) {
        m_settings.setValue("refractometer/address", address);
        emit savedRefractometerChanged();
    }
}

QString Settings::savedRefractometerName() const {
    return m_settings.value("refractometer/name", "").toString();
}

void Settings::setSavedRefractometerName(const QString& name) {
    if (savedRefractometerName() != name) {
        m_settings.setValue("refractometer/name", name);
        emit savedRefractometerChanged();
    }
}

// USB scanning (DE1 and scale) — see the property comment in settings.h.
bool Settings::usbSerialEnabled() const {
    return m_settings.value("usb/serialEnabled", false).toBool();
}

void Settings::setUsbSerialEnabled(bool enabled) {
    if (usbSerialEnabled() != enabled) {
        m_settings.setValue("usb/serialEnabled", enabled);
        emit usbSerialEnabledChanged();
    }
}




// Generic settings access
QVariant Settings::value(const QString& key, const QVariant& defaultValue) const {
    return m_settings.value(key, defaultValue);
}

void Settings::setValue(const QString& key, const QVariant& value) {
    m_settings.setValue(key, value);
    emit valueChanged(key);
}

bool Settings::boolValue(const QString& key, bool defaultValue) const {
    const QVariant v = m_settings.value(key);
    if (!v.isValid()) return defaultValue;
    // QVariant::toBool() handles native bool, int, and the strings "true"/"false"/"1"/"0".
    return v.toBool();
}

void Settings::factoryReset()
{
    DIAG_WARN(APP, "Settings") << "factoryReset() - WIPING ALL DATA";

    // 1. Clear the settings store (favorites, presets, theme, all preferences;
    // the only store — see appsettings.h).
    m_settings.clear();
    m_settings.sync();

    m_dye->invalidateCache();
    m_calibration->invalidateCache();
    m_app->invalidateCache();

    // 2. Delete all data directories under AppDataLocation
    QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QStringList dataDirs = {
        "profiles",
        "library",
        "skins",
        "translations",
        "screensaver_videos"
    };

    for (const QString& subdir : dataDirs) {
        QDir dir(appDataDir + "/" + subdir);
        if (dir.exists()) {
            DIAG_WARN(APP, "Settings") << "  Removing:" << dir.absolutePath();
            if (!dir.removeRecursively())
                DIAG_WARN(APP, "Settings") << "  WARNING: Failed to completely remove" << dir.absolutePath();
        }
    }

    // 4. Delete shot database files
    QStringList dbFiles = {"shots.db", "shots.db-wal", "shots.db-shm"};
    for (const QString& dbFile : dbFiles) {
        QString path = appDataDir + "/" + dbFile;
        if (QFile::exists(path)) {
            DIAG_WARN(APP, "Settings") << "  Removing:" << path;
            if (!QFile::remove(path))
                DIAG_WARN(APP, "Settings") << "  WARNING: Failed to remove" << path;
        }
    }

    // 5. Delete log files in AppDataLocation
    QStringList logFiles = {"debug.log", "crash.log", "steam_debug.log"};
    for (const QString& logFile : logFiles) {
        QString path = appDataDir + "/" + logFile;
        if (QFile::exists(path)) {
            if (!QFile::remove(path))
                DIAG_WARN(APP, "Settings") << "  WARNING: Failed to remove" << path;
        }
    }

    // 6. Delete public Documents directories
    QString docsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QStringList publicDirs = {"Decenza", "ai_logs"};
    // Note: "Decenza Backups" is intentionally NOT deleted — backups are preserved
    // so the user can restore data on a fresh install if needed.
    for (const QString& pubDir : publicDirs) {
        QDir dir(docsDir + "/" + pubDir);
        if (dir.exists()) {
            DIAG_WARN(APP, "Settings") << "  Removing:" << dir.absolutePath();
            if (!dir.removeRecursively())
                DIAG_WARN(APP, "Settings") << "  WARNING: Failed to completely remove" << dir.absolutePath();
        }
    }

    // 7. Delete visualizer debug files in Documents
    QStringList debugFiles = {
        docsDir + "/last_upload.json",
        docsDir + "/last_upload_debug.txt",
        docsDir + "/last_upload_response.txt"
    };
    for (const QString& debugFile : debugFiles) {
        if (QFile::exists(debugFile)) {
            if (!QFile::remove(debugFile))
                DIAG_WARN(APP, "Settings") << "  WARNING: Failed to remove" << debugFile;
        }
    }

    // 8. Clear cache directory
    QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir cache(cacheDir);
    if (cache.exists()) {
        DIAG_WARN(APP, "Settings") << "  Clearing cache:" << cache.absolutePath();
        if (!cache.removeRecursively())
            DIAG_WARN(APP, "Settings") << "  WARNING: Failed to completely clear cache";
    }

    DIAG_WARN(APP, "Settings") << "factoryReset() - COMPLETE";
}
