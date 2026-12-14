#include "../core/backupfilepolicy.h"
#include "core/diagnosticlogging.h"
#include "shotserver.h"
#include "core/appsettings.h"
#include "webdebuglogger.h"
#include "../history/shothistorystorage.h"
#include "../ai/aiconversation.h"
#include "../core/dbutils.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"
#include "../screensaver/screensavervideomanager.h"
#include "../core/settings.h"
#include "../core/profilestorage.h"
#include "../core/settingsserializer.h"
#include "../core/translationmanager.h"
#include "../ai/aimanager.h"
#include "../core/fullbackuprestore.h"
#include "version.h"

#include <QNetworkInterface>
#include <QUdpSocket>
#include <QSet>
#include <QFile>
#include <QBuffer>
#include <algorithm>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QUrl>
#include <QUrlQuery>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#ifndef Q_OS_IOS
#include <QProcess>
#endif
#include <QCoreApplication>
#include <QUuid>
#include <QRegularExpression>
#include <QSettings>
#include <QThread>
#include <QSqlDatabase>
#include <QSqlQuery>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

void ShotServer::handleBackupManifest(QTcpSocket* socket)
{
    QJsonObject manifest;

    QString deviceName = QSysInfo::machineHostName();
    if (deviceName.isEmpty() || deviceName == "localhost") {
        // Android devices often have no proper hostname
        QString productName = QSysInfo::prettyProductName();
        if (!productName.isEmpty()) {
            deviceName = productName;
        } else {
            deviceName = QSysInfo::productType() + " device";
        }
    }
    manifest["deviceName"] = deviceName;
    manifest["platform"] = QSysInfo::productType();
    manifest["appVersion"] = QString(VERSION_STRING);
    manifest["hasLanguageTranslations"] = !m_translationManager.isNull();

    if (m_settings) {
        manifest["hasSettings"] = true;
        QJsonObject settingsJson = SettingsSerializer::exportToJson(m_settings, false);
        QByteArray settingsData = QJsonDocument(settingsJson).toJson(QJsonDocument::Compact);
        manifest["settingsSize"] = settingsData.size();
    } else {
        manifest["hasSettings"] = false;
        manifest["settingsSize"] = 0;
    }

    if (m_profileStorage) {
        QString extPath = m_profileStorage->externalProfilesPath();
        QString fallbackPath = m_profileStorage->fallbackPath();

        DIAG_DEBUG(NETWORK, "ShotServer") << "Profile paths for backup manifest:";
        DIAG_DEBUG(NETWORK, "ShotServer") << "  External path:" << extPath;
        DIAG_DEBUG(NETWORK, "ShotServer") << "  Fallback path:" << fallbackPath;

        int profileCount = 0;
        qint64 profilesSize = 0;
        QSet<QString> seenFiles;

        auto countProfiles = [&](const QString& basePath, const QString& subdir) {
            QString dirPath = subdir.isEmpty() ? basePath : basePath + "/" + subdir;
            QDir dir(dirPath);
            if (!dir.exists()) return;
            QFileInfoList files = dir.entryInfoList(QStringList() << "*.json", QDir::Files);
            for (const QFileInfo& fi : files) {
                if (!fi.fileName().startsWith("_")) {
                    QString key = (subdir.isEmpty() ? "" : subdir + "/") + fi.fileName();
                    if (!seenFiles.contains(key)) {
                        seenFiles.insert(key);
                        profileCount++;
                        profilesSize += fi.size();
                    }
                }
            }
        };

        if (!extPath.isEmpty()) {
            countProfiles(extPath, "");
            countProfiles(extPath, "user");
            countProfiles(extPath, "downloaded");
        }

        countProfiles(fallbackPath, "");
        countProfiles(fallbackPath, "user");
        countProfiles(fallbackPath, "downloaded");

        DIAG_DEBUG(NETWORK, "ShotServer") << "  Total profile count:" << profileCount;
        manifest["profileCount"] = profileCount;
        manifest["profilesSize"] = profilesSize;
    } else {
        DIAG_DEBUG(NETWORK, "ShotServer") << "m_profileStorage is null, cannot enumerate profiles";
        manifest["profileCount"] = 0;
        manifest["profilesSize"] = 0;
    }

    if (m_storage) {
        manifest["shotCount"] = m_storage->totalShots();
        // Lets a receiving build check the upgrade floor before importing anything.
        // Omitted when storage never opened: its default would read as "too old",
        // while an unreported schema makes the receiver check the database itself.
        if (m_storage->isReady())
            manifest["shotSchemaVersion"] = m_storage->schemaVersion();
        QString dbPath = m_storage->databasePath();
        QFileInfo dbInfo(dbPath);
        manifest["shotsSize"] = dbInfo.exists() ? dbInfo.size() : 0;

        // Recipes, bags and equipment transfer inside shots.db; advertise their counts for the
        // migration UI (finish-recipes-first-class). On very old DBs the tables are absent → 0.
        int recipeCount = 0, bagCount = 0, equipmentCount = 0;
        withTempDb(dbPath, "manifest_counts", [&](QSqlDatabase& db) {
            QSqlQuery q(db);
            if (q.exec("SELECT COUNT(*) FROM recipes") && q.next()) recipeCount = q.value(0).toInt();
            if (q.exec("SELECT COUNT(*) FROM coffee_bags") && q.next()) bagCount = q.value(0).toInt();
            if (q.exec("SELECT COUNT(*) FROM equipment_packages") && q.next()) equipmentCount = q.value(0).toInt();
        });
        manifest["recipeCount"] = recipeCount;
        manifest["bagCount"] = bagCount;
        manifest["equipmentCount"] = equipmentCount;
    } else {
        manifest["shotCount"] = 0;
        manifest["shotsSize"] = 0;
        manifest["recipeCount"] = 0;
        manifest["bagCount"] = 0;
        manifest["equipmentCount"] = 0;
    }

    if (m_aiManager) {
        qsizetype convCount = m_aiManager->conversationIndex().size();
        manifest["aiConversationCount"] = convCount;
        qint64 aiSize = 0;
        AppSettings settings;
        for (const auto& entry : m_aiManager->conversationIndex()) {
            aiSize += settings.value("ai/conversations/" + entry.key + "/messages").toByteArray().size();
        }
        manifest["aiConversationsSize"] = aiSize;
    } else {
        manifest["aiConversationCount"] = 0;
        manifest["aiConversationsSize"] = 0;
    }

    if (m_screensaverManager) {
        manifest["mediaCount"] = m_screensaverManager->personalMediaCount();
        QString mediaDir = m_screensaverManager->personalMediaDirectory();
        qint64 mediaSize = 0;
        QDir dir(mediaDir);
        if (dir.exists()) {
            QFileInfoList files = dir.entryInfoList(QDir::Files);
            for (const QFileInfo& fi : files) {
                if (fi.fileName() != "index.json") {
                    mediaSize += fi.size();
                }
            }
        }
        manifest["mediaSize"] = mediaSize;
    } else {
        manifest["mediaCount"] = 0;
        manifest["mediaSize"] = 0;
    }

    sendJson(socket, QJsonDocument(manifest).toJson(QJsonDocument::Compact));
}

void ShotServer::handleBackupSettings(QTcpSocket* socket, bool includeSensitive)
{
    if (!m_settings) {
        sendResponse(socket, 500, "application/json", R"({"error":"Settings not available"})");
        return;
    }

    // Never emit credentials (API keys, passwords, visualizer/MQTT usernames), whatever
    // includeSensitive says: this endpoint is unauthenticated while webSecurityEnabled is off
    // (the default). A web migration therefore needs credentials re-entered on the target.
    Q_UNUSED(includeSensitive);
    QJsonObject settingsJson = SettingsSerializer::exportToJson(m_settings, /*includeSensitive=*/false);
    sendJson(socket, QJsonDocument(settingsJson).toJson(QJsonDocument::Compact));
}

// Shared by the full archive (extra_settings.json) and /api/backup/extra-settings, so the two
// transfer paths stay in parity (finish-recipes-first-class).
QJsonObject ShotServer::buildExtraSettingsObject()
{
    AppSettings settings;
    QJsonObject extra;

    QJsonObject shotMap;
    shotMap["manualCity"] = settings.value("shotMap/manualCity", "").toString();
    shotMap["manualLat"] = settings.value("shotMap/manualLat", 0.0).toDouble();
    shotMap["manualLon"] = settings.value("shotMap/manualLon", 0.0).toDouble();
    shotMap["manualCountryCode"] = settings.value("shotMap/manualCountryCode", "").toString();
    shotMap["manualGeocoded"] = settings.value("shotMap/manualGeocoded", false).toBool();
    extra["shotMap"] = shotMap;

    QJsonObject accessibility;
    accessibility["enabled"] = settings.value("accessibility/enabled", false).toBool();
    accessibility["ttsEnabled"] = settings.value("accessibility/ttsEnabled", true).toBool();
    accessibility["tickEnabled"] = settings.value("accessibility/tickEnabled", true).toBool();
    accessibility["tickSoundIndex"] = settings.value("accessibility/tickSoundIndex", 1).toInt();
    accessibility["tickVolume"] = settings.value("accessibility/tickVolume", 100).toInt();
    accessibility["extractionAnnouncementsEnabled"] = settings.value("accessibility/extractionAnnouncementsEnabled", true).toBool();
    accessibility["extractionAnnouncementInterval"] = settings.value("accessibility/extractionAnnouncementInterval", 5).toInt();
    accessibility["extractionAnnouncementMode"] = settings.value("accessibility/extractionAnnouncementMode", "both").toString();
    extra["accessibility"] = accessibility;

    extra["language"] = settings.value("localization/language", "en").toString();
    return extra;
}

void ShotServer::handleBackupExtraSettings(QTcpSocket* socket)
{
    QJsonObject extra = buildExtraSettingsObject();
    if (!m_translationManager) {
        sendJson(socket, QJsonDocument(extra).toJson(QJsonDocument::Compact));
        return;
    }
    const auto snapshot = m_translationManager->captureFileSnapshot();
    QPointer<QTcpSocket> socketGuard(socket);
    QPointer<ShotServer> serverGuard(this);
    QCoreApplication* const application = QCoreApplication::instance();
    if (!application) return;
    QThread* thread = QThread::create([serverGuard, application, extra, snapshot, socketGuard]() mutable {
        TranslationManager::addLanguageToBackup(extra, snapshot);
        const QByteArray payload = QJsonDocument(extra).toJson(QJsonDocument::Compact);
        QMetaObject::invokeMethod(application, [serverGuard, socketGuard, payload] {
            if (serverGuard && socketGuard) serverGuard->sendJson(socketGuard, payload);
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void ShotServer::handleBackupProfilesList(QTcpSocket* socket)
{
    if (!m_profileStorage) {
        sendResponse(socket, 500, "application/json", R"({"error":"Profile storage not available"})");
        return;
    }

    QJsonArray profiles;
    QSet<QString> seenFiles;

    auto addProfiles = [&](const QString& basePath, const QString& category, const QString& subdir) {
        QString dirPath = subdir.isEmpty() ? basePath : basePath + "/" + subdir;
        QDir dir(dirPath);
        if (!dir.exists()) return;
        QFileInfoList files = dir.entryInfoList(QStringList() << "*.json", QDir::Files);
        for (const QFileInfo& fi : files) {
            if (!fi.fileName().startsWith("_")) {
                QString key = (subdir.isEmpty() ? "" : subdir + "/") + fi.fileName();
                if (!seenFiles.contains(key)) {
                    seenFiles.insert(key);
                    QJsonObject profile;
                    // Category encodes both storage type and subdirectory for download
                    profile["category"] = subdir.isEmpty() ? category : category + "/" + subdir;
                    profile["filename"] = fi.fileName();
                    profile["size"] = fi.size();
                    profiles.append(profile);
                }
            }
        }
    };

    QString extPath = m_profileStorage->externalProfilesPath();
    if (!extPath.isEmpty()) {
        addProfiles(extPath, "external", "");
        addProfiles(extPath, "external", "user");
        addProfiles(extPath, "external", "downloaded");
    }

    QString fallbackPath = m_profileStorage->fallbackPath();
    addProfiles(fallbackPath, "fallback", "");
    addProfiles(fallbackPath, "fallback", "user");
    addProfiles(fallbackPath, "fallback", "downloaded");

    QJsonDocument doc(profiles);
    sendJson(socket, doc.toJson(QJsonDocument::Compact));
}

void ShotServer::handleBackupProfileFile(QTcpSocket* socket, const QString& category, const QString& filename)
{
    if (!m_profileStorage) {
        sendResponse(socket, 500, "application/json", R"({"error":"Profile storage not available"})");
        return;
    }

    QString basePath;
    QString storageType = category.section('/', 0, 0);  // "external" or "fallback"
    QString subdir = category.section('/', 1);           // "", "user", or "downloaded"

    if (storageType == "external") {
        basePath = m_profileStorage->externalProfilesPath();
    } else if (storageType == "fallback") {
        basePath = m_profileStorage->fallbackPath();
    } else {
        sendResponse(socket, 400, "application/json", R"({"error":"Invalid category"})");
        return;
    }

    if (!subdir.isEmpty() && subdir != "user" && subdir != "downloaded") {
        sendResponse(socket, 400, "application/json", R"({"error":"Invalid category"})");
        return;
    }

    QString dirPath = subdir.isEmpty() ? basePath : basePath + "/" + subdir;
    QString filePath = dirPath + "/" + filename;
    QFileInfo fi(filePath);

    // Path-traversal guard
    if (!fi.absoluteFilePath().startsWith(dirPath) || !fi.exists()) {
        sendResponse(socket, 404, "application/json", R"({"error":"Profile not found"})");
        return;
    }

    sendFile(socket, filePath, "application/json");
}

void ShotServer::handleBackupMediaList(QTcpSocket* socket)
{
    if (!m_screensaverManager) {
        sendResponse(socket, 500, "application/json", R"({"error":"Screensaver manager not available"})");
        return;
    }

    QString mediaDir = m_screensaverManager->personalMediaDirectory();
    QDir dir(mediaDir);

    QJsonArray mediaFiles;

    if (dir.exists()) {
        QFileInfoList files = dir.entryInfoList(QDir::Files);
        for (const QFileInfo& fi : files) {
            QJsonObject media;
            media["filename"] = fi.fileName();
            media["size"] = fi.size();
            mediaFiles.append(media);
        }
    }

    QJsonDocument doc(mediaFiles);
    sendJson(socket, doc.toJson(QJsonDocument::Compact));
}

void ShotServer::handleBackupMediaFile(QTcpSocket* socket, const QString& filename)
{
    if (!m_screensaverManager) {
        sendResponse(socket, 500, "application/json", R"({"error":"Screensaver manager not available"})");
        return;
    }

    QString mediaDir = m_screensaverManager->personalMediaDirectory();
    QString filePath = mediaDir + "/" + filename;
    QFileInfo fi(filePath);

    // Path-traversal guard
    if (!fi.absoluteFilePath().startsWith(mediaDir) || !fi.exists()) {
        sendResponse(socket, 404, "application/json", R"({"error":"Media file not found"})");
        return;
    }

    QString ext = fi.suffix().toLower();
    QString contentType = "application/octet-stream";
    if (ext == "jpg" || ext == "jpeg") contentType = "image/jpeg";
    else if (ext == "png") contentType = "image/png";
    else if (ext == "gif") contentType = "image/gif";
    else if (ext == "mp4") contentType = "video/mp4";
    else if (ext == "mov") contentType = "video/quicktime";
    else if (ext == "webm") contentType = "video/webm";

    sendFile(socket, filePath, contentType);
}

QJsonArray ShotServer::serializeAIConversations() const
{
    if (!m_aiManager)
        return QJsonArray();

    // Shared with the archive writer and matched field-for-field by the importer. Reads the
    // `ai/conversations/index` AIManager persists on every change.
    AppSettings settings;
    return AIConversation::exportConversationsStatic(settings);
}

void ShotServer::handleBackupAIConversations(QTcpSocket* socket)
{
    QJsonArray conversations = serializeAIConversations();
    sendJson(socket, QJsonDocument(conversations).toJson(QJsonDocument::Compact));
}

// ============================================================================
// Full Backup Download
// ============================================================================

void ShotServer::handleBackupFull(QTcpSocket* socket)
{
    if (m_backupFullInProgress) {
        sendResponse(socket, 429, "text/plain", "Backup already in progress");
        return;
    }
    m_backupFullInProgress = true;

    struct Entry {
        QByteArray name;
        QByteArray data;
    };

    // Phase 1: Collect data that requires QObject access on the main thread
    QList<Entry> mainThreadEntries;

    if (m_settings) {
        QJsonObject settingsJson = SettingsSerializer::exportToJson(m_settings, false);
        QByteArray settingsData = QJsonDocument(settingsJson).toJson(QJsonDocument::Indented);
        mainThreadEntries.append({"settings.json", settingsData});
    }

    {
        QJsonArray conversations = serializeAIConversations();
        if (!conversations.isEmpty()) {
            QByteArray convData = QJsonDocument(conversations).toJson(QJsonDocument::Compact);
            mainThreadEntries.append({"ai_conversations.json", convData});
        }
    }

    {
        QByteArray extraData = QJsonDocument(buildExtraSettingsObject()).toJson(QJsonDocument::Compact);
        mainThreadEntries.append({"extra_settings.json", extraData});
    }

    QString dbPath = m_storage ? m_storage->databasePath() : QString();
    const QStringList profileRoots = m_profileStorage ? m_profileStorage->backupRoots() : QStringList();
    QString mediaDir = m_screensaverManager ? m_screensaverManager->personalMediaDirectory() : QString();
    QString backupDate = QDateTime::currentDateTime().toString("yyyy-MM-dd");
    const bool hasLanguageSnapshot = m_translationManager;
    const auto languageSnapshot = hasLanguageSnapshot ? m_translationManager->captureFileSnapshot()
                                                      : TranslationManager::FileSnapshot{};

    // Phase 2: Run file I/O and archive building on background thread
    QPointer<QTcpSocket> socketGuard(socket);
    QPointer<ShotServer> serverGuard(this);
    QCoreApplication* const application = QCoreApplication::instance();
    auto destroyed = m_destroyed;

    QThread* thread = QThread::create([this, ownedMainThreadEntries = std::move(mainThreadEntries),
                                       dbPath, profileRoots, mediaDir, backupDate, hasLanguageSnapshot, languageSnapshot,
                                       socketGuard, serverGuard, application, destroyed]() {
        QList<Entry> entries = ownedMainThreadEntries;

        if (hasLanguageSnapshot) {
            for (Entry& entry : entries) {
                if (entry.name != "extra_settings.json") continue;
                QJsonObject extra = QJsonDocument::fromJson(entry.data).object();
                TranslationManager::addLanguageToBackup(extra, languageSnapshot);
                if (extra.value(QStringLiteral("languageTranslationError")).toBool()) {
                    if (application) QMetaObject::invokeMethod(application, [serverGuard, socketGuard] {
                        if (!serverGuard) return;
                        serverGuard->m_backupFullInProgress = false;
                        if (socketGuard) serverGuard->sendResponse(socketGuard, 500, "text/plain",
                            "Could not back up language customizations");
                    }, Qt::QueuedConnection);
                    return;
                }
                entry.data = QJsonDocument(extra).toJson(QJsonDocument::Compact);
                break;
            }
        }

        if (!dbPath.isEmpty()) {
            withTempDb(dbPath, "shs_backup", [&](QSqlDatabase& db) {
                QSqlQuery walQuery(db);
                walQuery.exec("PRAGMA wal_checkpoint(FULL)");
            });

            QFile dbFile(dbPath);
            if (dbFile.open(QIODevice::ReadOnly)) {
                entries.append({"shots.db", dbFile.readAll()});
            }
        }

        const bool profilesOk = BackupFilePolicy::forEachProfile(profileRoots,
            [&entries](const QString& key, const QFileInfo& fi) {
                QFile file(fi.filePath());
                if (!file.open(QIODevice::ReadOnly)) return false;
                const QByteArray data = file.readAll();
                if (file.error() != QFile::NoError || data.size() != fi.size()) return false;
                entries.append({("profiles/" + key).toUtf8(), data});
                return true;
            });
        if (!profilesOk) {
            if (application) QMetaObject::invokeMethod(application, [serverGuard, socketGuard] {
                if (!serverGuard) return;
                serverGuard->m_backupFullInProgress = false;
                if (socketGuard) serverGuard->sendResponse(socketGuard, 500, "text/plain",
                    "Could not back up profiles");
            }, Qt::QueuedConnection);
            return;
        }

        if (!mediaDir.isEmpty()) {
            QDir dir(mediaDir);
            if (dir.exists()) {
                QFileInfoList files = dir.entryInfoList(QDir::Files);
                for (const QFileInfo& fi : files) {
                    if (fi.fileName() == "index.json") continue;
                    QFile f(fi.absoluteFilePath());
                    if (f.open(QIODevice::ReadOnly)) {
                        QByteArray name = ("media/" + fi.fileName()).toUtf8();
                        entries.append({name, f.readAll()});
                    }
                }
            }
        }

        QByteArray archiveData;
        QBuffer buffer(&archiveData);
        buffer.open(QIODevice::WriteOnly);

        buffer.write("DCBK", 4);
        quint32 version = 1;
        buffer.write(reinterpret_cast<const char*>(&version), 4);
        quint32 count = static_cast<quint32>(entries.size());
        buffer.write(reinterpret_cast<const char*>(&count), 4);

        for (const Entry& e : entries) {
            quint32 nameLen = static_cast<quint32>(e.name.size());
            buffer.write(reinterpret_cast<const char*>(&nameLen), 4);
            buffer.write(e.name);
            quint64 dataLen = static_cast<quint64>(e.data.size());
            buffer.write(reinterpret_cast<const char*>(&dataLen), 8);
            buffer.write(e.data);
        }
        buffer.close();

        DIAG_DEBUG(NETWORK, "ShotServer") << "Created backup archive with" << entries.size() << "entries,"
                 << archiveData.size() << "bytes";

        QMetaObject::invokeMethod(this, [this, socketGuard, destroyed,
                                         ownedArchiveData = std::move(archiveData), backupDate]() {
            m_backupFullInProgress = false;  // before the destroyed check
            if (*destroyed) {
                DIAG_DEBUG(NETWORK, "ShotServer") << "Backup response dropped (server destroyed)";
                return;
            }
            if (!socketGuard) {
                DIAG_DEBUG(NETWORK, "ShotServer") << "Backup response dropped (socket disconnected)";
                return;
            }

            QString filename = QString("decenza_backup_%1.dcbackup").arg(backupDate);
            QByteArray extraHeaders = QString("Content-Disposition: attachment; filename=\"%1\"\r\n").arg(filename).toUtf8();
            sendResponse(socketGuard, 200, "application/octet-stream", ownedArchiveData, extraHeaders);
        }, Qt::QueuedConnection);
    });

    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}
