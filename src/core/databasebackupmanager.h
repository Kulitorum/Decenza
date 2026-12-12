#pragma once

#include <QObject>
#include <QTimer>
#include <QDateTime>
#include <QThread>
#include <QVector>
#include <QTemporaryDir>
#include <memory>

#include <QtQmlIntegration/qqmlintegration.h>
class Settings;
class TranslationManager;
class ShotHistoryStorage;
class ProfileStorage;
class ScreensaverVideoManager;

/**
 * @brief Manages automatic daily comprehensive backups (shots, settings, profiles, media).
 *
 * Uses hourly checks to detect when backup time has passed:
 * - Checks every hour (3600000ms)
 * - If current time >= target time AND we haven't backed up today, create backup
 * - Tracks last backup date to avoid duplicates
 * - Cleans up backups older than 5 days after successful backup
 */
class DatabaseBackupManager : public QObject {
    Q_OBJECT

    // Compile-time QML registration, so qmllint, qmlcachegen and the language server can
    // follow MainController's property through to this class. A runtime qmlRegister* call is
    // invisible to all three. Full rationale in src/controllers/maincontroller.h.
    QML_ELEMENT
    QML_UNCREATABLE("DatabaseBackupManager is created in C++ and reached via MainController")

    Q_PROPERTY(QStringList availableBackups READ availableBackups NOTIFY availableBackupsChanged)
    // What the AI-conversation part of the last restore could not do, empty when
    // it did everything.
    //
    // A PROPERTY, not an argument on restoreCompleted: the cases that produce it
    // include the ones that end the restore with an error — a refused shot import
    // holds every conversation back, and in merge mode a failed shot or settings
    // import still finishes through restoreFailed. Carried on the success signal
    // it would evaporate exactly when it matters.
    Q_PROPERTY(QString aiConversationNote READ aiConversationNote NOTIFY aiConversationNoteChanged)

public:
    explicit DatabaseBackupManager(Settings* settings, ShotHistoryStorage* storage,
                                   ProfileStorage* profileStorage = nullptr,
                                   ScreensaverVideoManager* screensaverManager = nullptr,
                                   QObject* parent = nullptr);
    ~DatabaseBackupManager();

    // Inject the TranslationManager so user-visible backup/restore error strings
    // localize. Wired in main.cpp. Until injected, tr_() returns the English
    // fallback. IMPORTANT: TranslationManager::translate is NOT thread-safe, so
    // tr_() (and joinErrors) must only ever be called on the main thread — all
    // error emits here are either synchronous (main) or marshaled back to the
    // main thread via QMetaObject::invokeMethod, so worker threads never call it.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    /// Start the backup scheduler (call after app initialization)
    void start();

    /// Stop the backup scheduler
    void stop();

    /// Manually trigger a backup (for testing or user-initiated backup)
    /// @param force If true, overwrites existing backup for today
    Q_INVOKABLE bool createBackup(bool force = false);

    /// Get cached list of available backups (returns list of filenames)
    QStringList availableBackups() const { return m_cachedBackups; }

    /// Resolve an existing cached ZIP backup basename to its canonical host path.
    /// File contents and size are verified by the caller on its worker thread.
    QString backupPathForFilename(const QString& filename) const;

    /// Path of the live shot database, or empty when storage is unavailable.
    QString databasePath() const;

    bool isBackupInProgress() const { return m_backupInProgress; }
    bool isRestoreInProgress() const { return m_restoreInProgress; }

    /// Get list of available backups (returns list of filenames)
    Q_INVOKABLE QStringList getAvailableBackups() const;

    /// Refresh the cached backup list (called on start and after backup creation)
    void refreshBackupList();

    /// Restore a backup by filename (selectively restoring chosen data types)
    /// @param filename The backup filename (e.g., "shots_backup_20260210.zip")
    /// @param merge If true, merge all data with existing; if false, replace all existing data
    /// @param restoreShots If true, import the shot history database
    /// @param restoreSettings If true, import settings and AI conversations
    /// @param restoreProfiles If true, import user and downloaded profiles
    /// @param restoreMedia If true, import screensaver media files
    Q_INVOKABLE bool restoreBackup(const QString& filename, bool merge = true,
                                    bool restoreShots = true, bool restoreSettings = true,
                                    bool restoreProfiles = true, bool restoreMedia = true);

    // Host-only entry point for a completed local-file transfer. Uses the same
    // restore engine as catalog backups; inputLease keeps the staged upload alive
    // until the worker has finished reading it.
    bool restoreBackupFile(const QString& path, bool merge = true,
                           bool restoreShots = true, bool restoreSettings = true,
                           bool restoreProfiles = true, bool restoreMedia = true,
                           std::shared_ptr<QTemporaryDir> inputLease = {});

    /// Check if we should offer first-run restore (empty database + backups exist).
    /// Runs the DB query on a background thread; emits firstRunRestoreResult() when done.
    Q_INVOKABLE void checkFirstRunRestore();

    /// Check if storage permissions are granted (Android only)
    Q_INVOKABLE bool hasStoragePermission() const;

    /// Request storage permissions (Android only)
    Q_INVOKABLE void requestStoragePermission();

    QString aiConversationNote() const { return m_aiConversationNote; }

signals:
    void aiConversationNoteChanged();

    /// Emitted when backup succeeds
    void backupCreated(const QString& path);

    /// Emitted when backup fails
    void backupFailed(const QString& error);

    /// Emitted when restore succeeds
    void restoreCompleted(const QString& filename);

    /// Emitted when restore fails
    void restoreFailed(const QString& error);

    /// Emitted with the result of checkFirstRunRestore()
    void firstRunRestoreResult(bool shouldOffer);

    /// Emitted when profiles were restored and the profile list needs refreshing
    void profilesRestored();

    /// Emitted when media files were restored and the catalog needs reloading
    void mediaRestored();

    /// Emitted when storage permission is needed (Android only)
    void storagePermissionNeeded();

    /// Emitted when the cached backup list changes
    void availableBackupsChanged();

private slots:
    void onTimerFired();

private:
#ifdef DECENZA_TESTING
    friend class tst_BackupOperationPolicy;
    QString m_backupDirectoryForTests;
#endif
    // Translate a user-visible string via the injected TranslationManager,
    // falling back to the English source when none is set. Main thread only.
    QString tr_(const char* key, const char* fallback) const;
    // Translate + join a worker-accumulated (key, fallback) error list on the
    // main thread (the worker can't safely translate). "; "-separated.
    QString joinErrors(const QVector<QPair<QString, QString>>& errs) const;

    void scheduleNextCheck();
    bool shouldBackupNow() const;
    QString getBackupDirectory() const;
    void cleanOldBackups(const QString& backupDir);
    bool extractZip(const QString& zipPath, const QString& destDir) const;

    static bool writeArchive(const QString& path, const QString& database, const QByteArray& settings,
                             const QStringList& profileRoots, const QString& media);
    static bool reusableBackup(const QString& path, const QString& dbName);

    Settings* m_settings;
    TranslationManager* m_translationManager = nullptr;
    ShotHistoryStorage* m_storage;
    ProfileStorage* m_profileStorage;
    ScreensaverVideoManager* m_screensaverManager;
    QTimer* m_checkTimer;
    QDate m_lastBackupDate;  // Track when we last backed up
    bool m_backupInProgress = false;  // Prevent concurrent backups
    bool m_restoreInProgress = false;  // Prevent concurrent restores
    QString m_aiConversationNote;      // see the property above
    void setAiConversationNote(const QString& note);
    QStringList m_cachedBackups;       // Cached result of getAvailableBackups()
    QVector<QThread*> m_activeThreads; // Track background threads for cleanup

    // Shared flag: set to true in destructor so background-thread lambdas
    // that captured `this` can detect the object is gone before invoking
    // methods on it via QueuedConnection.
    std::shared_ptr<bool> m_destroyed = std::make_shared<bool>(false);
};
