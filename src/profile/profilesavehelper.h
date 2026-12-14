#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>
#include <optional>
#include "profile.h"

class MainController;

// Shared by ProfileImporter and VisualizerImporter.
class ProfileSaveHelper : public QObject {
    Q_OBJECT

public:
    enum class SaveResult {
        Saved,
        PendingResolution,
        Failed             // importFailed carries the error
    };

    explicit ProfileSaveHelper(MainController* controller, QObject* parent = nullptr);

    // Profile-level fields + all frames; false if either profile has no steps.
    static bool compareProfiles(const Profile& a, const Profile& b);

    // Returns map with: exists, identical, source ("D"/"B"), filename
    QVariantMap checkProfileStatus(const QString& profileTitle, const Profile* incomingProfile = nullptr);

    // Cascade: ProfileStorage -> downloaded -> built-in
    Profile loadLocalProfile(const QString& filename) const;

    // Saves to the downloaded folder. On PendingResolution duplicateFound is emitted;
    // the caller waits for the user, then calls a resolution method below.
    [[nodiscard]] SaveResult saveProfile(const Profile& profile, const QString& filename);

    // Only valid after saveProfile() returns PendingResolution
    void saveOverwrite();
    void saveAsNew();
    void saveWithNewName(const QString& newName);
    void cancelPending();

    // Empty if the directory does not exist and cannot be created.
    static QString downloadedProfilesPath();

    QString titleToFilename(const QString& title) const;

signals:
    void importSuccess(const QString& profileTitle);
    void importFailed(const QString& error);
    void duplicateFound(const QString& profileTitle, const QString& existingPath);

private:
    struct PendingResolution {
        Profile profile;
        QString filename;
    };

    QPointer<MainController> m_controller;
    std::optional<PendingResolution> m_pending;
};
