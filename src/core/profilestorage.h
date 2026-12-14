#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>
#include <QStringList>

// External storage on Android (Documents/Decenza) so profiles survive app reinstalls.
class ProfileStorage : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool isConfigured READ isConfigured NOTIFY configuredChanged)
    Q_PROPERTY(bool needsSetup READ needsSetup NOTIFY configuredChanged)

public:
    explicit ProfileStorage(QObject* parent = nullptr);

    // Permission granted on Android; always true on desktop.
    bool isConfigured() const;

    // Whether to show the setup dialog: Android 6+, until permission is granted or skipped.
    bool needsSetup() const;

    // Opens Android settings.
    Q_INVOKABLE void selectFolder();

    Q_INVOKABLE void skipSetup();

    // Call when the app resumes.
    Q_INVOKABLE void checkPermissionAndNotify();

    // Filenames without the .json extension
    QStringList listProfiles() const;

    QString readProfile(const QString& filename) const;

    bool writeProfile(const QString& filename, const QString& content);
    // Shared destination writer for worker-staged profile restores. The caller
    // supplies captured storage paths so platform APIs stay on the owning thread.
    static bool writeProfileContentToPath(const QString& path, const QByteArray& content);

    bool deleteProfile(const QString& filename);

    bool profileExists(const QString& filename) const;

    // The app-internal profiles path
    QString fallbackPath() const;

    // Documents/Decenza on Android.
    QString externalProfilesPath() const;

    // Capture platform paths on the owner thread before starting a backup.
    QStringList backupRoots() const;

    QString userProfilesPath() const;

    // Profiles imported from Visualizer.
    QString downloadedProfilesPath() const;

    // Shot history exports. On Android with storage permission it is
    // a sibling of user/ under Documents/Decenza; on other platforms it is a sibling
    // of profiles/ under AppDataLocation. Creates the directory if it doesn't already exist.
    QString userHistoryPath() const;

    // Like userHistoryPath(), but returns an empty string instead of creating the
    // directory when it doesn't exist — use from cleanup paths that should be
    // no-ops when the feature has never been used.
    QString userHistoryPathIfExists() const;

    // Call after permission is granted.
    Q_INVOKABLE void migrateProfilesToExternal();

signals:
    void configuredChanged();
    void folderSelected(bool success);

private:
    bool m_setupSkipped = false;

};
