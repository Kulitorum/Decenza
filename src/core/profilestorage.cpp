#include "core/diagnosticlogging.h"
#include "profilestorage.h"
#include "appsettings.h"
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QSettings>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#include <QCoreApplication>
#endif

ProfileStorage::ProfileStorage(QObject* parent)
    : QObject(parent)
{
    AppSettings settings;
    m_setupSkipped = settings.value("storage/setupSkipped", false).toBool();

    DIAG_DEBUG(PROFILES, "ProfileStorage") << "Initialized. isConfigured:" << isConfigured()
             << "needsSetup:" << needsSetup()
             << "setupSkipped:" << m_setupSkipped;

    if (isConfigured()) {
        migrateProfilesToExternal();
    }
}

bool ProfileStorage::isConfigured() const {
#ifdef Q_OS_ANDROID
    // Check if we have the MANAGE_EXTERNAL_STORAGE permission (Android 11+)
    // or if we're on Android 10 or below (where WRITE_EXTERNAL_STORAGE is enough)
    return QJniObject::callStaticMethod<jboolean>(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "hasStoragePermission",
        "()Z");
#else
    return true; // Desktop always uses regular files
#endif
}

bool ProfileStorage::needsSetup() const {
#ifdef Q_OS_ANDROID
    if (m_setupSkipped) {
        return false;
    }
    // Need setup on Android 6+ if permission not granted
    bool needsPermission = QJniObject::callStaticMethod<jboolean>(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "needsStoragePermission",
        "()Z");
    if (!needsPermission) {
        return false; // Android 5 or below, permission granted at install
    }
    return !isConfigured();
#else
    return false;
#endif
}

void ProfileStorage::selectFolder() {
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "requestStoragePermission",
        "()V");
    DIAG_DEBUG(PROFILES, "ProfileStorage") << "Opened storage permission settings";
#else
    emit folderSelected(true);
    emit configuredChanged();
#endif
}

void ProfileStorage::skipSetup() {
    m_setupSkipped = true;
    AppSettings settings;
    settings.setValue("storage/setupSkipped", true);
    emit configuredChanged();
    DIAG_DEBUG(PROFILES, "ProfileStorage") << "Setup skipped by user";
}

QString ProfileStorage::externalProfilesPath() const {
#ifdef Q_OS_ANDROID
    QJniObject path = QJniObject::callStaticObjectMethod(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "getProfilesPath",
        "()Ljava/lang/String;");
    if (path.isValid()) {
        return path.toString();
    }
#endif
    // Fallback for desktop or if JNI fails
    return QString();
}

QStringList ProfileStorage::backupRoots() const {
    QStringList roots;
    const QString external = isConfigured() ? externalProfilesPath() : QString();
    if (!external.isEmpty()) roots << external;
    roots << fallbackPath();
    return roots;
}

QString ProfileStorage::userProfilesPath() const {
    QString basePath = isConfigured() ? externalProfilesPath() : fallbackPath();
    if (basePath.isEmpty()) {
        basePath = fallbackPath();
    }
    QString path = basePath + "/user";
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    return path;
}

QString ProfileStorage::downloadedProfilesPath() const {
    QString basePath = isConfigured() ? externalProfilesPath() : fallbackPath();
    if (basePath.isEmpty()) {
        basePath = fallbackPath();
    }
    QString path = basePath + "/downloaded";
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    return path;
}

QString ProfileStorage::userHistoryPath() const {
    // Use externalProfilesPath only when storage permission is confirmed — unlike other
    // path methods, the fallback here is AppDataLocation (not fallbackPath/profiles/) so
    // that history lands alongside profiles/ rather than inside it.
    QString basePath = isConfigured() ? externalProfilesPath() : QString();
    if (basePath.isEmpty()) {
        basePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    QString path = basePath + "/history";
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    return path;
}

QString ProfileStorage::userHistoryPathIfExists() const {
    QString basePath = isConfigured() ? externalProfilesPath() : QString();
    if (basePath.isEmpty()) {
        basePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    QString path = basePath + "/history";
    return QDir(path).exists() ? path : QString();
}

QStringList ProfileStorage::listProfiles() const {
    QStringList profiles;
    QStringList filters;
    filters << "*.json";

    if (isConfigured()) {
        QString extPath = externalProfilesPath();
        if (!extPath.isEmpty()) {
            QDir extDir(extPath);
            if (extDir.exists()) {
                QStringList files = extDir.entryList(filters, QDir::Files);
                for (const QString& file : files) {
                    if (!file.startsWith("_")) {
                        QString name = file.left(file.length() - 5);
                        if (!profiles.contains(name)) {
                            profiles.append(name);
                        }
                    }
                }
            }
        }
    }

    QDir fallbackDir(fallbackPath());
    if (fallbackDir.exists()) {
        QStringList files = fallbackDir.entryList(filters, QDir::Files);
        for (const QString& file : files) {
            if (!file.startsWith("_")) {
                QString name = file.left(file.length() - 5);
                if (!profiles.contains(name)) {
                    profiles.append(name);
                }
            }
        }
    }

    return profiles;
}

QString ProfileStorage::readProfile(const QString& filename) const {
    if (isConfigured()) {
        QString extPath = externalProfilesPath();
        if (!extPath.isEmpty()) {
            QString path = extPath + "/" + filename + ".json";
            QFile file(path);
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                return QString::fromUtf8(file.readAll());
            }
        }
    }

    QString path = fallbackPath() + "/" + filename + ".json";
    QFile file(path);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(file.readAll());
    }

    return QString();
}

bool ProfileStorage::writeProfile(const QString& filename, const QString& content) {
    if (isConfigured()) {
        QString extPath = externalProfilesPath();
        if (!extPath.isEmpty()) {
            QString path = extPath + "/" + filename + ".json";
            if (writeProfileContentToPath(path, content.toUtf8())) {
                DIAG_DEBUG(PROFILES, "ProfileStorage") << "Wrote to external:" << path;
                return true;
            } else {
                DIAG_WARN(PROFILES, "ProfileStorage") << "Failed to write to external:" << path;
            }
        }
    }

    QString path = fallbackPath() + "/" + filename + ".json";
    if (writeProfileContentToPath(path, content.toUtf8())) {
        DIAG_DEBUG(PROFILES, "ProfileStorage") << "Wrote to fallback:" << path;
        return true;
    }

    DIAG_WARN(PROFILES, "ProfileStorage") << "Failed to write profile:" << filename;
    return false;
}

bool ProfileStorage::writeProfileContentToPath(const QString& path, const QByteArray& content)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    if (file.write(content) != content.size()) {
        file.close();
        QFile::remove(path);
        return false;
    }
    return file.flush();
}

bool ProfileStorage::deleteProfile(const QString& filename) {
    bool deleted = false;

    if (isConfigured()) {
        QString extPath = externalProfilesPath();
        if (!extPath.isEmpty()) {
            QString path = extPath + "/" + filename + ".json";
            if (QFile::exists(path) && QFile::remove(path)) {
                DIAG_DEBUG(PROFILES, "ProfileStorage") << "Deleted from external:" << path;
                deleted = true;
            }
        }
    }

    QString path = fallbackPath() + "/" + filename + ".json";
    if (QFile::exists(path) && QFile::remove(path)) {
        DIAG_DEBUG(PROFILES, "ProfileStorage") << "Deleted from fallback:" << path;
        deleted = true;
    }

    return deleted;
}

bool ProfileStorage::profileExists(const QString& filename) const {
    if (isConfigured()) {
        QString extPath = externalProfilesPath();
        if (!extPath.isEmpty()) {
            QString path = extPath + "/" + filename + ".json";
            if (QFile::exists(path)) {
                return true;
            }
        }
    }

    QString path = fallbackPath() + "/" + filename + ".json";
    return QFile::exists(path);
}

QString ProfileStorage::fallbackPath() const {
    QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    path += "/profiles";

    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    return path;
}

void ProfileStorage::checkPermissionAndNotify() {
#ifdef Q_OS_ANDROID
    bool configured = isConfigured();
    DIAG_DEBUG(PROFILES, "ProfileStorage") << "Permission check - configured:" << configured;

    if (configured) {
        migrateProfilesToExternal();
    }

    emit configuredChanged();
    emit folderSelected(configured);
#endif
}

void ProfileStorage::migrateProfilesToExternal() {
    if (!isConfigured()) {
        DIAG_DEBUG(PROFILES, "ProfileStorage") << "Cannot migrate - not configured";
        return;
    }

    QString extPath = externalProfilesPath();
    if (extPath.isEmpty()) {
        DIAG_DEBUG(PROFILES, "ProfileStorage") << "Cannot migrate - no external path";
        return;
    }

    QDir extDir(extPath);
    if (!extDir.exists()) {
        extDir.mkpath(".");
    }

    QDir fallbackDir(fallbackPath());
    if (!fallbackDir.exists()) {
        DIAG_DEBUG(PROFILES, "ProfileStorage") << "No fallback profiles to migrate";
        return;
    }

    QStringList filters;
    filters << "*.json";
    QStringList files = fallbackDir.entryList(filters, QDir::Files);

    int migrated = 0;
    for (const QString& file : files) {
        if (file.startsWith("_")) {
            continue;  // Skip temp files like _current.json
        }

        QString srcPath = fallbackDir.filePath(file);
        QString destPath = extDir.filePath(file);

        if (QFile::exists(destPath)) {
            DIAG_DEBUG(PROFILES, "ProfileStorage") << "Profile already in external, skipping:" << file;
            continue;
        }

        if (QFile::copy(srcPath, destPath)) {
            DIAG_DEBUG(PROFILES, "ProfileStorage") << "Migrated profile:" << file;
            QFile::remove(srcPath);
            migrated++;
        } else {
            DIAG_WARN(PROFILES, "ProfileStorage") << "Failed to migrate:" << file;
        }
    }

    DIAG_DEBUG(PROFILES, "ProfileStorage") << "Migration complete. Migrated" << migrated << "profiles";
}
