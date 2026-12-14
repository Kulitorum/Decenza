#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QVariantList>
#include <QVector>
#include "../profile/profile.h"

#include <QtQmlIntegration/qqmlintegration.h>
class MainController;
class ProfileSaveHelper;
class Settings;
class TranslationManager;

class VisualizerImporter : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("VisualizerImporter is created in C++ and reached via MainController")

    Q_PROPERTY(bool importing READ isImporting NOTIFY importingChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(bool fetching READ isFetching NOTIFY fetchingChanged)
    Q_PROPERTY(QVariantList sharedShots READ sharedShots NOTIFY sharedShotsChanged)
    Q_PROPERTY(bool recovering READ isRecovering NOTIFY recoveringChanged)

public:
    explicit VisualizerImporter(QNetworkAccessManager* networkManager, MainController* controller, Settings* settings, QObject* parent = nullptr);

    // Until set, tr_() returns the English fallback.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    bool isImporting() const { return m_importing; }
    bool isFetching() const { return m_fetching; }
    QString lastError() const { return m_lastError; }
    QVariantList sharedShots() const { return m_sharedShots; }
    bool isRecovering() const { return m_recovering; }

    Q_INVOKABLE void importFromShotId(const QString& shotId);

    // For D profile renaming.
    Q_INVOKABLE void importFromShotIdWithName(const QString& shotId, const QString& customName);

    // shareCode is 4 characters.
    Q_INVOKABLE void importFromShareCode(const QString& shareCode);

    Q_INVOKABLE void fetchSharedShots();

    Q_INVOKABLE void importSelectedShots(const QStringList& shotIds, bool overwriteExisting);

    // After duplicateFound.
    Q_INVOKABLE void saveOverwrite();
    Q_INVOKABLE void saveAsNew();
    Q_INVOKABLE void saveWithNewName(const QString& newTitle);
    Q_INVOKABLE void cancelPending();

    // --- Recover shots from Visualizer (date-range history import) ---
    // Pulls the user's own full shot records back into local history for shots
    // starting in [fromEpoch, toEpoch] (Unix seconds, inclusive). The insert
    // dedupes against local history (visualizer_id, then uuid, then
    // timestamp+profile), so re-running is idempotent. No-op while one runs.
    Q_INVOKABLE void recoverShots(qint64 fromEpoch, qint64 toEpoch);

signals:
    void importingChanged();
    void lastErrorChanged();
    void fetchingChanged();
    void sharedShotsChanged();
    void importSuccess(const QString& profileTitle);
    void importFailed(const QString& error);
    void duplicateFound(const QString& profileTitle, const QString& existingPath);
    void batchImportComplete(int imported, int skipped, int failed);

    // --- Recovery signals ---
    void recoveringChanged();
    // Fired once the in-range shot list is known (total) and then after each
    // shot is processed: imported so far, skipped as already-present, failed.
    void recoveryProgress(int total, int imported, int skipped, int failed);
    // Terminal success: final counts. imported+skipped+failed == total.
    void recoveryComplete(int total, int imported, int skipped, int failed);
    // Terminal failure before per-shot processing (no credentials, list
    // fetch error). Per-shot failures do NOT abort the batch — they are
    // counted in `failed` and surfaced via recoveryComplete.
    void recoveryFailed(const QString& error);

private slots:
    void onFetchFinished(QNetworkReply* reply);
    void onProfileFetchFinished(QNetworkReply* reply);

private:
    Profile parseVisualizerProfile(const QJsonObject& json);

    QString authHeader() const;

    QString tr_(const char* key, const char* fallback) const;

    // --- Recovery internals ---
    struct RecoveryShot {
        QString visualizerId;
        qint64 clockEpoch = 0;
    };
    void recoverFetchListPage(int page);
    void recoverNextShot();
    void recoverDownloadCurrent();
    void finishRecovery();

    bool m_recovering = false;
    qint64 m_recoverFromEpoch = 0;
    qint64 m_recoverToEpoch = 0;
    QVector<RecoveryShot> m_recoverQueue;   // in-window shots still to fetch
    RecoveryShot m_recoverCurrent;          // shot whose download is in flight
    int m_recoverAttempts = 0;              // download attempts for m_recoverCurrent (bounded retry)
    int m_recoverTotal = 0;
    int m_recoverImported = 0;
    int m_recoverSkipped = 0;
    int m_recoverFailed = 0;

    static constexpr const char* VISUALIZER_SHOT_DOWNLOAD_API =
        "https://visualizer.coffee/api/shots/%1/download";
    static constexpr const char* VISUALIZER_SHOTS_LIST_API =
        "https://visualizer.coffee/api/shots";

    // Chained after fetchSharedShots.
    void fetchProfileDetailsForShots();
    void onProfileDetailsFetched(QNetworkReply* reply, int shotIndex);

    MainController* m_controller;
    Settings* m_settings;
    TranslationManager* m_translationManager = nullptr;
    QNetworkAccessManager* m_networkManager;
    ProfileSaveHelper* m_saveHelper;
    bool m_importing = false;
    bool m_fetching = false;
    QString m_lastError;

    QVariantList m_sharedShots;

    enum class RequestType {
        None,
        ShareCode,
        FetchList,      // Fetching list for multi-import
        FetchProfile,   // Fetching individual profile for batch import
        BatchImport,
        RenamedImport   // Single import with custom name (for D profiles)
    };
    RequestType m_requestType = RequestType::None;

    QString m_customImportName;

    // Batch import state
    QStringList m_batchShotIds;
    bool m_batchOverwrite = false;
    int m_batchImported = 0;
    int m_batchSkipped = 0;
    int m_batchFailed = 0;

    // Pending shots while fetching profile details
    QVariantList m_pendingShots;
    int m_pendingProfileFetches = 0;

    static constexpr const char* VISUALIZER_PROFILE_API = "https://visualizer.coffee/api/shots/%1/profile?format=json";
    static constexpr const char* VISUALIZER_SHARED_API = "https://visualizer.coffee/api/shots/shared?code=%1";
};
