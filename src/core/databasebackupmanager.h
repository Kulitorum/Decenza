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

class DatabaseBackupManager : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("DatabaseBackupManager is created in C++ and reached via MainController")

    Q_PROPERTY(QStringList availableBackups READ availableBackups NOTIFY availableBackupsChanged)
    // What the AI-conversation part of the last restore could not do. A property, not a
    // restoreCompleted argument: restores that end in restoreFailed produce it too.
    Q_PROPERTY(QString aiConversationNote READ aiConversationNote NOTIFY aiConversationNoteChanged)

public:
    explicit DatabaseBackupManager(Settings* settings, ShotHistoryStorage* storage,
                                   ProfileStorage* profileStorage = nullptr,
                                   ScreensaverVideoManager* screensaverManager = nullptr,
                                   QObject* parent = nullptr);
    ~DatabaseBackupManager();

    // TranslationManager::translate is NOT thread-safe, so tr_() and joinErrors run
    // on the main thread only; worker errors are marshalled back first.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    /// Call after app initialization.
    void start();

    void stop();

    /// @param force If true, overwrites existing backup for today
    Q_INVOKABLE bool createBackup(bool force = false);

    QStringList availableBackups() const { return m_cachedBackups; }

    /// The caller verifies contents and size on its worker thread.
    QString backupPathForFilename(const QString& filename) const;

    /// Path of the live shot database, or empty when storage is unavailable.
    QString databasePath() const;

    bool isBackupInProgress() const { return m_backupInProgress; }
    bool isRestoreInProgress() const { return m_restoreInProgress; }

    Q_INVOKABLE QStringList getAvailableBackups() const;

    void refreshBackupList();

    /// @param merge If false, replace all existing data
    /// @param restoreSettings Also covers AI conversations
    Q_INVOKABLE bool restoreBackup(const QString& filename, bool merge = true,
                                    bool restoreShots = true, bool restoreSettings = true,
                                    bool restoreProfiles = true, bool restoreMedia = true);

    // Host-only, for a completed local-file transfer. inputLease keeps the staged
    // upload alive until the worker has finished reading it.
    bool restoreBackupFile(const QString& path, bool merge = true,
                           bool restoreShots = true, bool restoreSettings = true,
                           bool restoreProfiles = true, bool restoreMedia = true,
                           std::shared_ptr<QTemporaryDir> inputLease = {});

    /// Offer when the database is empty and backups exist. Queries on a background
    /// thread and answers with firstRunRestoreResult().
    Q_INVOKABLE void checkFirstRunRestore();

    /// Android only
    Q_INVOKABLE bool hasStoragePermission() const;

    /// Android only
    Q_INVOKABLE void requestStoragePermission();

    QString aiConversationNote() const { return m_aiConversationNote; }

signals:
    void aiConversationNoteChanged();

    void backupCreated(const QString& path);
    void backupFailed(const QString& error);
    void restoreCompleted(const QString& filename);
    void restoreFailed(const QString& error);

    void firstRunRestoreResult(bool shouldOffer);

    void profilesRestored();

    void mediaRestored();

    void conversationsRestored();

    /// Android only
    void storagePermissionNeeded();

    void availableBackupsChanged();

private slots:
    void onTimerFired();

private:
#ifdef DECENZA_TESTING
    friend class tst_BackupOperationPolicy;
    QString m_backupDirectoryForTests;
#endif
    // English fallback until a TranslationManager is set. Main thread only.
    QString tr_(const char* key, const char* fallback) const;
    // Main thread only: the worker cannot translate. "; "-separated.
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
    QDate m_lastBackupDate;
    bool m_backupInProgress = false;
    bool m_restoreInProgress = false;
    QString m_aiConversationNote;
    void setAiConversationNote(const QString& note);
    QStringList m_cachedBackups;
    QVector<QThread*> m_activeThreads;

    // Set in the destructor so worker lambdas that captured `this` can tell it is gone.
    std::shared_ptr<bool> m_destroyed = std::make_shared<bool>(false);
};
