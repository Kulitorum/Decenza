#pragma once

#include "core/logcollapse.h"
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QFile>
#include <QFileInfo>
#include <memory>
#include <functional>

#include <QtQmlIntegration/qqmlintegration.h>
class Settings;
class TranslationManager;
class QTemporaryDir;

class UpdateChecker : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("UpdateChecker is created in C++ and reached via MainController")

    Q_PROPERTY(bool checking READ isChecking NOTIFY checkingChanged)
    Q_PROPERTY(bool downloading READ isDownloading NOTIFY downloadingChanged)
    Q_PROPERTY(int downloadProgress READ downloadProgress NOTIFY downloadProgressChanged)
    Q_PROPERTY(bool updateAvailable READ isUpdateAvailable NOTIFY updateAvailableChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY latestVersionChanged)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(int currentVersionCode READ currentVersionCode CONSTANT)
    Q_PROPERTY(int latestVersionCode READ latestVersionCode NOTIFY latestVersionCodeChanged)
    Q_PROPERTY(QString releaseNotes READ releaseNotes NOTIFY releaseNotesChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(bool canDownloadUpdate READ canDownloadUpdate NOTIFY canDownloadUpdateChanged)
    Q_PROPERTY(bool canCheckForUpdates READ canCheckForUpdates CONSTANT)
    Q_PROPERTY(bool downloadReady READ isDownloadReady NOTIFY downloadReadyChanged)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(QString releasePageUrl READ releasePageUrl NOTIFY latestVersionChanged)
    Q_PROPERTY(bool latestIsBeta READ latestIsBeta NOTIFY latestIsBetaChanged)
    Q_PROPERTY(bool installing READ isInstalling NOTIFY installingChanged)

    // Auto-relaunch after Android self-update. Always false / no-op on
    // non-Android platforms. See specs/android-update-relaunch/spec.md.
    Q_PROPERTY(bool autoRelaunchPermissionGranted READ autoRelaunchPermissionGranted
               NOTIFY autoRelaunchPermissionGrantedChanged)
    Q_PROPERTY(bool currentLaunchWasAutoRelaunch READ currentLaunchWasAutoRelaunch CONSTANT)
    Q_PROPERTY(bool autoRelaunchSupported READ autoRelaunchSupported CONSTANT)

    // True at the teachable moment: this startup followed a self-update where
    // the receiver fired but the activity launch was BAL-blocked because SAW
    // wasn't granted, AND we haven't shown the one-time prompt yet.
    Q_PROPERTY(bool shouldShowAutoRelaunchPrompt READ shouldShowAutoRelaunchPrompt
               NOTIFY shouldShowAutoRelaunchPromptChanged)

public:
    explicit UpdateChecker(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent = nullptr);
    ~UpdateChecker();

    // Wired from MainController::setTranslationManager; until then tr_() returns
    // the English fallback.
    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    bool isChecking() const { return m_checking; }
    bool isDownloading() const { return m_downloading; }
    int downloadProgress() const { return m_downloadProgress; }
    bool isUpdateAvailable() const { return m_updateAvailable; }
    QString latestVersion() const { return m_latestVersion; }
    QString currentVersion() const;
    int currentVersionCode() const;
    int latestVersionCode() const { return m_latestBuildNumber; }
    QString releaseNotes() const { return m_releaseNotes; }
    QString errorMessage() const { return m_errorMessage; }
    bool canDownloadUpdate() const;
    bool canCheckForUpdates() const;
    bool isDownloadReady() const { return !m_downloadedApkPath.isEmpty(); }
    QString platformName() const;
    QString releasePageUrl() const;
    bool latestIsBeta() const { return m_latestIsBeta; }
    bool isInstalling() const { return m_installInFlight; }
    bool canInstallLocalApk() const;
    void setInstallAllowed(std::function<bool()> allowed) { m_installAllowed = std::move(allowed); }
    // Host-only handoff of a validated upload. Keep its file alive while the
    // Android PackageInstaller worker reads it; never expose host paths to QML.
    bool installLocalApk(const QString& path, std::shared_ptr<QTemporaryDir> upload);

    bool autoRelaunchPermissionGranted() const;
    bool currentLaunchWasAutoRelaunch() const { return m_currentLaunchWasAutoRelaunch; }
    bool autoRelaunchSupported() const;
    bool shouldShowAutoRelaunchPrompt() const;

    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void openReleasePage();
    Q_INVOKABLE void downloadAndInstall();
    Q_INVOKABLE void dismissUpdate();

    /// Cheap; QML calls it on app-resume so shouldShowAutoRelaunchPrompt stays
    /// accurate after the user returns from Android system Settings.
    Q_INVOKABLE void refreshAutoRelaunchPermission();

    /// Android Settings → "Display over other apps" (Samsung One UI:
    /// "Appear on top"). No-op on non-Android.
    Q_INVOKABLE void requestAutoRelaunchPermission();

    Q_INVOKABLE void dismissAutoRelaunchPrompt();

signals:
    void checkingChanged();
    void downloadingChanged();
    void downloadProgressChanged();
    void updateAvailableChanged();
    void latestVersionChanged();
    void latestVersionCodeChanged();
    void releaseNotesChanged();
    void errorMessageChanged();
    void updatePromptRequested();  // Emitted when auto-check finds update

    // Emitted from onPeriodicCheck() whenever the app is active, on the 30s
    // post-startup kick and every hourly tick — even while this checker is
    // busy. Never on iOS, where the timer is compiled out and HDS refresh relies
    // on resume-from-suspend. MainController connects it to
    // HdsFirmwareUpdateController::checkForUpdates so the HDS scale-firmware
    // catalog rides the same clock.
    void periodicCheckTriggered();
    void installingChanged();
    void latestIsBetaChanged();
    void downloadReadyChanged();
    void canDownloadUpdateChanged();
    void autoRelaunchPermissionGrantedChanged();
    void shouldShowAutoRelaunchPromptChanged();

    /// Emitted on the main thread immediately before installApk() invokes the
    /// Android PackageInstaller JNI dispatch. Listeners should synchronously
    /// shut down anything that owns a long-lived QSocketNotifier — Qt's UNIX
    /// event dispatcher SIGSEGVs in QSocketNotifier::setEnabled when Android
    /// reaps fds out from under us during the install handover (#865).
    void aboutToDispatchInstall();

public slots:
#ifdef Q_OS_ANDROID
    // Called (on the Qt main thread) from the static JNI bridge in
    // updatechecker.cpp when the Java PackageInstaller session reports a
    // terminal status or an internal create/write failure.
    void onInstallStatus(int status, const QString& message);
#endif

private slots:
    void onReleaseInfoReceived();
    void onDownloadProgress(qint64 received, qint64 total);
    void onDownloadFinished();
    void onPeriodicCheck();

private:
    // Both periodic lines are byte-identical between checks and were 132 occurrences each in one submitted log. PERIODIC, not
    // episodic: there is no run end and nothing to flush. A CHANGED comparison
    // emits at once.
    LogCollapse m_periodicCheckLog{LogCollapse::kChangesOnly};
    LogCollapse m_versionCompareLog{LogCollapse::kChangesOnly};
    QNetworkRequest releaseInfoRequest() const;

    void parseReleaseInfo(const QByteArray& data);
    void startDownload();
    bool installApk(const QString& apkPath);
    bool isNewerVersion(const QString& latest, const QString& current) const;

    QString tr_(const char* key, const char* fallback) const;

    Settings* m_settings = nullptr;
    TranslationManager* m_translationManager = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QNetworkReply* m_currentReply = nullptr;
    QFile* m_downloadFile = nullptr;
    QTimer* m_periodicTimer = nullptr;

    bool m_checking = false;
    bool m_checkFailureLogged = false; // Diagnostic recovery state; never controls checking.
    bool m_downloading = false;
    int m_downloadProgress = 0;
    bool m_updateAvailable = false;
    bool m_updatePromptShown = false;  // Only emit updatePromptRequested once per update
    QString m_latestVersion;
    QString m_releaseNotes;
    QString m_downloadUrl;
    QString m_errorMessage;
    QString m_releaseTag;
    int m_latestBuildNumber = 0;
    bool m_latestIsBeta = false;
    QString m_downloadedApkPath;
    qint64 m_expectedDownloadSize = 0;
    bool m_installInFlight = false;  // True between installApk() dispatch and terminal PackageInstaller status
    std::shared_ptr<QTemporaryDir> m_localApkUpload;
    std::function<bool()> m_installAllowed;

    // m_currentLaunchWasAutoRelaunch: set once in the constructor, never mutated.
    // m_receiverFiredOnThisStartup: set in readAutoRelaunchDiagnostic() if the
    //   diagnostic flag file was present this startup — unlike the persisted
    //   lastAutoRelaunchAt, it means the receiver fired moments ago. Scopes the
    //   one-time prompt to the teachable moment.
    bool m_currentLaunchWasAutoRelaunch = false;
    bool m_autoRelaunchPermissionGranted = false;
    bool m_receiverFiredOnThisStartup = false;

#ifdef Q_OS_ANDROID
    void readAutoRelaunchDiagnostic();
#endif
    void abandonDownload();
    void forgetDownloadedApk();
    void discardDownloadedApk();
    void discardStaleApk();

    static const QString GITHUB_REPO;

#ifdef DECENZA_TESTING
    friend class tst_UpdateChecker;
#endif
};
