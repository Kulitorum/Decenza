#include "core/diagnosticlogging.h"
#include "profileimporter.h"
#include "profilesavehelper.h"
#include "../controllers/maincontroller.h"
#include "../core/settings.h"
#include "../core/profilestorage.h"
#include "de1apptclfields.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>
#include <QRegularExpression>
#include <QDebug>

namespace {

// Untranslated, like every other message on this path; the key names inside it
// are de1app/JSON identifiers and stay English regardless.
QString refusalMessage(const Profile& profile, const QString& sourcePath)
{
    const QString name = QFileInfo(sourcePath).fileName();
    const QStringList reasons = profile.validationErrors();
    if (reasons.isEmpty())
        return QStringLiteral("Failed to load profile from %1").arg(name);
    return QStringLiteral("%1: %2").arg(name, reasons.join(QStringLiteral(" ")));
}

// Per profile-import-beverage-inference, a missing beverage_type is read from the
// RAW source: the parsers default an absent one to "espresso" (profile.cpp), which
// loses whether the source carried one.
Profile loadProfileWithBeverageInference(const QString& sourcePath)
{
    const bool isTcl = sourcePath.endsWith(QStringLiteral(".tcl"), Qt::CaseInsensitive);
    Profile profile;
    QString rawBeverageType;

    if (isTcl) {
        QFile file(sourcePath);
        QString content;
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            content = QTextStream(&file).readAll();
        }
        profile = Profile::loadFromTclString(content);
        rawBeverageType = De1AppTcl::extractValue(content, QStringLiteral("beverage_type"));
    } else {
        QFile file(sourcePath);
        QByteArray data;
        if (file.open(QIODevice::ReadOnly)) {
            data = file.readAll();
        }
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        if (!doc.isNull()) {
            profile = Profile::fromJson(doc);
            rawBeverageType = doc.object().value(QStringLiteral("beverage_type")).toString();
        }
        // A parse failure leaves `profile` invalid, as Profile::loadFromFile() does.
    }

    if (rawBeverageType.trimmed().isEmpty() && profile.isValid()) {
        const QString inferred = Profile::inferBeverageType(profile.title(), profile.steps());
        profile.setBeverageType(inferred);
        DIAG_INFO(PROFILES, "ProfileImporter") << "Inferred beverage_type" << inferred
                   << "for imported profile" << profile.title() << "(source carried none)";
    }

    return profile;
}

}  // namespace

ProfileImporter::ProfileImporter(MainController* controller, Settings* settings, QObject* parent)
    : QObject(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_saveHelper(new ProfileSaveHelper(controller, this))
{
    connect(m_saveHelper, &ProfileSaveHelper::importSuccess, this, &ProfileImporter::importSuccess);
    connect(m_saveHelper, &ProfileSaveHelper::importFailed, this, [this](const QString& error) {
        setStatus(error);
        emit importFailed(error);
    });
    connect(m_saveHelper, &ProfileSaveHelper::duplicateFound, this, &ProfileImporter::duplicateFound);
}

QString ProfileImporter::detectDE1AppPath() const
{
    QStringList possiblePaths = {
#ifdef Q_OS_ANDROID
        "/sdcard/de1plus/profiles",
        "/sdcard/de1plus/profiles_v2",
        "/storage/emulated/0/de1plus/profiles",
        "/storage/emulated/0/de1plus/profiles_v2",
        "/sdcard/Android/data/tk.tcl.wish/files/de1plus/profiles",
        "/sdcard/Android/data/tk.tcl.wish/files/de1plus/profiles_v2",
#endif
        QDir::homePath() + "/de1plus/profiles",
        QDir::homePath() + "/de1plus/profiles_v2",
        QDir::homePath() + "/Documents/de1plus/profiles",
        QDir::homePath() + "/Documents/de1plus/profiles_v2",
#ifdef Q_OS_WIN
        "C:/code/de1app/de1plus/profiles",
        "C:/code/de1app/de1plus/profiles_v2",
#endif
    };

    for (const QString& path : possiblePaths) {
        QDir dir(path);
        if (dir.exists()) {
            QStringList tclFiles = dir.entryList(QStringList() << "*.tcl", QDir::Files);
            QStringList jsonFiles = dir.entryList(QStringList() << "*.json", QDir::Files);
            if (!tclFiles.isEmpty() || !jsonFiles.isEmpty()) {
                DIAG_DEBUG(PROFILES, "ProfileImporter") << "Found DE1 app profiles at" << path
                         << "with" << tclFiles.size() << "TCL and" << jsonFiles.size() << "JSON profiles";
                QDir parent(path);
                parent.cdUp();
                return parent.absolutePath();
            }
            DIAG_DEBUG(PROFILES, "ProfileImporter") << "Directory exists but no .tcl/.json files:" << path;
        } else {
            DIAG_DEBUG(PROFILES, "ProfileImporter") << "Directory not found:" << path;
        }
    }

    DIAG_WARN(PROFILES, "ProfileImporter") << "Could not find DE1 app profiles in any known location";
    return QString();
}

void ProfileImporter::importFromDE1App(bool overwriteExisting)
{
    if (m_scanning || m_importing) {
        DIAG_DEBUG(PROFILES, "ProfileImporter") << "importFromDE1App - already busy";
        return;
    }
    QString path = detectDE1AppPath();
    if (path.isEmpty()) {
        setStatus("DE1 app profile folder not found");
        emit batchImportComplete(0, 0, 0);
        return;
    }
    DIAG_DEBUG(PROFILES, "ProfileImporter") << "importFromDE1App - scanning" << path << "overwrite:" << overwriteExisting;
    m_autoImportAfterScan = true;
    m_autoImportOverwrite = overwriteExisting;
    scanProfilesFromPath(path);
}

void ProfileImporter::scanProfiles()
{
    QString de1plusPath = detectDE1AppPath();
    if (de1plusPath.isEmpty()) {
        // Distinguish "no de1plus folder at all" from "folder exists but no profiles"
        bool de1plusExists = false;
#ifdef Q_OS_ANDROID
        de1plusExists = QDir("/sdcard/de1plus").exists() ||
                        QDir("/storage/emulated/0/de1plus").exists() ||
                        QDir("/sdcard/Android/data/tk.tcl.wish/files/de1plus").exists();
#endif
        if (de1plusExists) {
            setStatus(tr("DE1 app found but no profiles directory — use Import File to import individual profiles"));
        } else {
            setStatus(tr("DE1 app not found"));
        }
        m_detectedPath.clear();
        emit detectedPathChanged();
        m_availableProfiles.clear();
        emit availableProfilesChanged();
        emit scanComplete(0);
        return;
    }

    m_detectedPath = de1plusPath;
    emit detectedPathChanged();
    scanProfilesFromPath(de1plusPath);
}

void ProfileImporter::scanProfilesFromPath(const QString& path)
{
    if (m_scanning) {
        return;
    }

    // The header shows the folder being scanned
    m_detectedPath = path;
    emit detectedPathChanged();

    m_scanning = true;
    emit isScanningChanged();

    m_pendingFiles.clear();
    m_availableProfiles.clear();
    m_processedProfiles = 0;

    QString tclPath = path + "/profiles";
    QDir tclDir(tclPath);
    if (tclDir.exists()) {
        QDirIterator tclIt(tclPath, QStringList() << "*.tcl", QDir::Files);
        while (tclIt.hasNext()) {
            m_pendingFiles.append(tclIt.next());
        }
        DIAG_DEBUG(PROFILES, "ProfileImporter") << "Found" << m_pendingFiles.size() << "TCL profiles in" << tclPath;
    }

    QString jsonPath = path + "/profiles_v2";
    QDir jsonDir(jsonPath);
    if (jsonDir.exists()) {
        int beforeCount = static_cast<int>(m_pendingFiles.size());
        QDirIterator jsonIt(jsonPath, QStringList() << "*.json", QDir::Files);
        while (jsonIt.hasNext()) {
            m_pendingFiles.append(jsonIt.next());
        }
        DIAG_DEBUG(PROFILES, "ProfileImporter") << "Found" << (m_pendingFiles.size() - beforeCount) << "JSON profiles in" << jsonPath;
    }

    m_totalProfiles = static_cast<int>(m_pendingFiles.size());
    emit progressChanged();

    if (m_pendingFiles.isEmpty()) {
        setStatus("No profiles found");
        m_scanning = false;
        m_autoImportAfterScan = false;  // reset — no scan will complete to clear this
        emit isScanningChanged();
        emit availableProfilesChanged();
        emit scanComplete(0);
        return;
    }

    setStatus(QString("Scanning %1 profiles...").arg(m_totalProfiles));

    // Batched, to keep the UI responsive
    QTimer::singleShot(0, this, &ProfileImporter::onProcessNextScan);
}

void ProfileImporter::onProcessNextScan()
{
    if (m_pendingFiles.isEmpty()) {
        m_scanning = false;
        emit isScanningChanged();

        std::sort(m_availableProfiles.begin(), m_availableProfiles.end(),
                  [](const QVariant& a, const QVariant& b) {
                      return a.toMap()["title"].toString().toLower() <
                             b.toMap()["title"].toString().toLower();
                  });

        setStatus(QString("Found %1 profiles").arg(m_availableProfiles.size()));
        emit availableProfilesChanged();
        emit scanComplete(static_cast<int>(m_availableProfiles.size()));

        if (m_autoImportAfterScan) {
            m_autoImportAfterScan = false;
            bool overwrite = m_autoImportOverwrite;
            m_autoImportOverwrite = false;
            if (!m_availableProfiles.isEmpty()) {
                DIAG_DEBUG(PROFILES, "ProfileImporter") << "auto-importing from" << m_availableProfiles.size() << "scanned profiles, overwrite:" << overwrite;
                importAll(overwrite);
            } else {
                DIAG_DEBUG(PROFILES, "ProfileImporter") << "no new profiles to import";
            }
        }
        return;
    }

    int batchSize = 10;
    for (int i = 0; i < batchSize && !m_pendingFiles.isEmpty(); i++) {
        QString filePath = m_pendingFiles.takeFirst();
        QString filename = QFileInfo(filePath).fileName();
        bool isTcl = filePath.endsWith(".tcl", Qt::CaseInsensitive);

        Profile profile;
        if (isTcl) {
            profile = Profile::loadFromTclFile(filePath);
        } else {
            profile = Profile::loadFromFile(filePath);
        }

        if (!profile.isValid() || profile.title().isEmpty()) {
            // Log the reason, not just the verdict: it is often the only thing that
            // connects "my profile vanished from the import list" to the key we
            // could not parse.
            DIAG_WARN(PROFILES, "ProfileImporter") << "Skipping invalid profile" << filename
                       << "-" << profile.validationErrors().join(QStringLiteral("; "));
            m_processedProfiles++;
            continue;
        }

        QVariantMap entry;
        entry["sourcePath"] = filePath;
        entry["filename"] = filename;
        entry["title"] = profile.title();
        entry["author"] = profile.author();
        entry["frameCount"] = profile.steps().size();
        entry["format"] = isTcl ? "TCL" : "JSON";
        entry["beverageType"] = profile.beverageType();

        QVariantMap status = m_saveHelper->checkProfileStatus(profile.title(), &profile);
        entry["exists"] = status["exists"];
        entry["identical"] = status["identical"];
        entry["source"] = status["source"];
        entry["localFilename"] = status["filename"];

        if (!status["exists"].toBool()) {
            entry["status"] = "new";
        } else if (status["identical"].toBool()) {
            entry["status"] = "identical";
        } else {
            entry["status"] = "different";
        }

        m_availableProfiles.append(entry);
        m_processedProfiles++;
    }

    emit progressChanged();

    if (m_processedProfiles % 20 == 0) {
        setStatus(QString("Scanning... %1/%2").arg(m_processedProfiles).arg(m_totalProfiles));
    }

    QTimer::singleShot(0, this, &ProfileImporter::onProcessNextScan);
}

void ProfileImporter::importProfile(const QString& sourcePath)
{
    if (m_importing) {
        return;
    }

    m_importing = true;
    emit isImportingChanged();

    Profile profile = loadProfileWithBeverageInference(sourcePath);

    if (!profile.isValid() || profile.title().isEmpty()) {
        const QString message = refusalMessage(profile, sourcePath);
        setStatus(message);
        m_importing = false;
        emit isImportingChanged();
        emit importFailed(message);
        return;
    }

    QString filename = m_saveHelper->titleToFilename(profile.title());
    ProfileSaveHelper::SaveResult result = m_saveHelper->saveProfile(profile, filename);

    if (result == ProfileSaveHelper::SaveResult::Saved) {
        setStatus("Imported: " + profile.title());
        m_importing = false;
        emit isImportingChanged();
        emit importSuccess(profile.title());
    } else if (result == ProfileSaveHelper::SaveResult::PendingResolution) {
        // The helper already emitted duplicateFound; wait for the user.
    } else {
        // The helper already logged the failure.
        setStatus("Failed to save: " + profile.title());
        m_importing = false;
        emit isImportingChanged();
        emit importFailed("Failed to save profile: " + profile.title());
    }
}

void ProfileImporter::forceImportProfile(const QString& sourcePath)
{
    if (m_importing) {
        return;
    }

    m_importing = true;
    emit isImportingChanged();

    Profile profile = loadProfileWithBeverageInference(sourcePath);

    if (!profile.isValid() || profile.title().isEmpty()) {
        const QString message = refusalMessage(profile, sourcePath);
        setStatus(message);
        m_importing = false;
        emit isImportingChanged();
        emit importFailed(message);
        return;
    }

    QString filename = m_saveHelper->titleToFilename(profile.title());
    QString fullPath = ProfileSaveHelper::downloadedProfilesPath() + "/" + filename + ".json";

    if (profile.saveToFile(fullPath)) {
        setStatus("Re-imported: " + profile.title());
        m_importing = false;
        emit isImportingChanged();
        emit importSuccess(profile.title());
        if (m_controller) {
            m_controller->profileManager()->refreshProfiles();
        }
    } else {
        setStatus("Failed to save: " + profile.title());
        m_importing = false;
        emit isImportingChanged();
        emit importFailed("Failed to save profile: " + profile.title());
    }
}

void ProfileImporter::saveOverwrite()
{
    // Reset importing state before the helper emits its signal so QML sees
    // isImporting == false at the moment onImportSuccess/onImportFailed fires.
    m_importing = false;
    emit isImportingChanged();
    m_saveHelper->saveOverwrite();
}

void ProfileImporter::saveAsNew()
{
    m_importing = false;
    emit isImportingChanged();
    m_saveHelper->saveAsNew();
}

void ProfileImporter::saveWithNewName(const QString& newName)
{
    m_importing = false;
    emit isImportingChanged();
    m_saveHelper->saveWithNewName(newName);
}

void ProfileImporter::cancelImport()
{
    m_saveHelper->cancelPending();
    m_importing = false;
    emit isImportingChanged();
    setStatus("Import cancelled");
}

void ProfileImporter::importAllNew()
{
    importAll(false);
}

void ProfileImporter::importAll(bool overwriteExisting)
{
    if (m_importing || m_availableProfiles.isEmpty()) {
        return;
    }

    m_importing = true;
    emit isImportingChanged();

    m_importQueue.clear();
    m_batchOverwrite = overwriteExisting;
    m_batchImported = 0;
    m_batchSkipped = 0;
    m_batchFailed = 0;

    for (const QVariant& var : m_availableProfiles) {
        QVariantMap entry = var.toMap();
        QString status = entry["status"].toString();

        if (status == "new") {
            m_importQueue.append(entry["sourcePath"].toString());
        } else if (status == "different") {
            if (overwriteExisting) {
                m_importQueue.append(entry["sourcePath"].toString());
            }
        }
    }

    if (m_importQueue.isEmpty()) {
        setStatus("No new profiles to import");
        m_importing = false;
        emit isImportingChanged();
        emit batchImportComplete(0, 0, 0);
        return;
    }

    m_totalProfiles = static_cast<int>(m_importQueue.size());
    m_processedProfiles = 0;
    emit progressChanged();

    setStatus(QString("Importing %1 profiles...").arg(m_totalProfiles));

    QTimer::singleShot(0, this, &ProfileImporter::onProcessNextImport);
}

void ProfileImporter::updateAllDifferent()
{
    if (m_importing || m_availableProfiles.isEmpty()) {
        return;
    }

    m_importing = true;
    emit isImportingChanged();

    m_importQueue.clear();
    m_batchOverwrite = true;
    m_batchImported = 0;
    m_batchSkipped = 0;
    m_batchFailed = 0;

    for (const QVariant& var : m_availableProfiles) {
        QVariantMap entry = var.toMap();
        QString status = entry["status"].toString();

        if (status == "different") {
            m_importQueue.append(entry["sourcePath"].toString());
        }
    }

    if (m_importQueue.isEmpty()) {
        setStatus("No profiles to update");
        m_importing = false;
        emit isImportingChanged();
        emit batchImportComplete(0, 0, 0);
        return;
    }

    m_totalProfiles = static_cast<int>(m_importQueue.size());
    m_processedProfiles = 0;
    emit progressChanged();

    setStatus(QString("Updating %1 profiles...").arg(m_totalProfiles));

    QTimer::singleShot(0, this, &ProfileImporter::onProcessNextImport);
}

void ProfileImporter::onProcessNextImport()
{
    if (m_importQueue.isEmpty()) {
        m_importing = false;
        emit isImportingChanged();

        setStatus(QString("Imported %1, skipped %2, failed %3")
                  .arg(m_batchImported).arg(m_batchSkipped).arg(m_batchFailed));

        if (m_controller) {
            m_controller->profileManager()->refreshProfiles();
        }

        if (!m_detectedPath.isEmpty()) {
            scanProfilesFromPath(m_detectedPath);
        } else {
            scanProfiles();
        }

        emit batchImportComplete(m_batchImported, m_batchSkipped, m_batchFailed);
        return;
    }

    QString sourcePath = m_importQueue.takeFirst();
    m_processedProfiles++;
    emit progressChanged();

    Profile profile = loadProfileWithBeverageInference(sourcePath);

    if (!profile.isValid() || profile.title().isEmpty()) {
        m_batchFailed++;
        DIAG_WARN(PROFILES, "ProfileImporter") << "Failed to load profile from" << sourcePath << "(invalid or empty)";
        QTimer::singleShot(0, this, &ProfileImporter::onProcessNextImport);
        return;
    }

    QString filename = m_saveHelper->titleToFilename(profile.title());
    QString downloadedPath = ProfileSaveHelper::downloadedProfilesPath() + "/" + filename + ".json";

    ProfileStorage* storage = m_controller ? m_controller->profileStorage() : nullptr;
    bool inStorage = storage && storage->isConfigured() && storage->profileExists(filename);
    bool inDownloaded = QFile::exists(downloadedPath);

    DIAG_DEBUG(PROFILES, "ProfileImporter") << "batch processing" << profile.title()
             << "- inStorage:" << inStorage << "inDownloaded:" << inDownloaded;

    if (inStorage || inDownloaded) {
        if (m_batchOverwrite) {
            bool saved = false;
            if (inStorage) {
                // Write to the same location loadLocalProfile() reads from, so re-scan sees the update
                saved = storage->writeProfile(filename, profile.toJsonString());
                DIAG_DEBUG(PROFILES, "ProfileImporter") << "overwrote in ProfileStorage:" << filename << "ok:" << saved;
            } else {
                saved = profile.saveToFile(downloadedPath);
                DIAG_DEBUG(PROFILES, "ProfileImporter") << "overwrote in downloaded:" << downloadedPath << "ok:" << saved;
            }
            if (saved) {
                m_batchImported++;
            } else {
                DIAG_WARN(PROFILES, "ProfileImporter") << "Failed to overwrite" << profile.title();
                m_batchFailed++;
            }
        } else {
            m_batchSkipped++;
        }
    } else {
        if (profile.saveToFile(downloadedPath)) {
            m_batchImported++;
        } else {
            DIAG_WARN(PROFILES, "ProfileImporter") << "Failed to save" << profile.title() << "to" << downloadedPath;
            m_batchFailed++;
        }
    }

    if (m_processedProfiles % 5 == 0) {
        setStatus(QString("Importing... %1/%2").arg(m_processedProfiles).arg(m_totalProfiles));
    }

    QTimer::singleShot(0, this, &ProfileImporter::onProcessNextImport);
}

void ProfileImporter::refreshProfileStatus(int index)
{
    if (index < 0 || index >= m_availableProfiles.size()) {
        return;
    }

    QVariantMap entry = m_availableProfiles[index].toMap();
    QString sourcePath = entry["sourcePath"].toString();

    bool isTcl = sourcePath.endsWith(".tcl", Qt::CaseInsensitive);
    Profile profile;
    if (isTcl) {
        profile = Profile::loadFromTclFile(sourcePath);
    } else {
        profile = Profile::loadFromFile(sourcePath);
    }

    if (!profile.isValid()) {
        DIAG_WARN(PROFILES, "ProfileImporter") << "refreshProfileStatus: Cannot reload profile from" << sourcePath;
        entry["status"] = "error";
        m_availableProfiles[index] = entry;
        emit availableProfilesChanged();
        return;
    }

    QVariantMap status = m_saveHelper->checkProfileStatus(profile.title(), &profile);
    entry["exists"] = status["exists"];
    entry["identical"] = status["identical"];
    entry["source"] = status["source"];
    entry["localFilename"] = status["filename"];

    if (!status["exists"].toBool()) {
        entry["status"] = "new";
    } else if (status["identical"].toBool()) {
        entry["status"] = "identical";
    } else {
        entry["status"] = "different";
    }

    m_availableProfiles[index] = entry;
    emit availableProfilesChanged();
}

void ProfileImporter::setStatus(const QString& message)
{
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}
