#pragma once

#include "ble/refractometers/difluidframe.h"
#include "core/appsettings.h"
#include "core/difluidcloudclient.h"

#include <QJsonObject>
#include <functional>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

class DiFluidUpdateLink;
class QNetworkAccessManager;
class QNetworkReply;
class RefractometerProxy;

/**
 * WiFi firmware update for a DiFluid R2 or RS.
 *
 * DiFluid's cloud answers only a signed-in account. The owner signs in once; the access
 * token (30 days), its sign-in time and a per-install id are kept under difluid/ in this
 * class's own store. If the owner asks Decenza to remember the sign-in, the email and
 * password are kept there too, and a rejected token is replaced by signing in again
 * without asking. Account state, not a preference: QML never sees it and the settings
 * export (named properties only) never carries it. The device does the update itself; this
 * finds out from DiFluid's cloud whether there is one, unlocks the device's update
 * registers through the cloud, hands the device the WiFi details and firmware link, and
 * follows its state until it says it reached the network. Then it has no further part.
 *
 * Protocol and sources: openspec/changes/add-difluid-firmware-update/design.md.
 */
class DiFluidFirmwareUpdateController : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Unlocking, Connecting, Begun, Failed };
    enum class Failure {
        None,
        ServerRefused,  // a cloud step failed; serverMessage says why when it can
        NoAnswer,       // the device stopped answering, or ignored the update request
        WrongPassword,
        NoInternet,
        DeviceLost,     // disconnected before a result
    };

    DiFluidFirmwareUpdateController(QNetworkAccessManager* manager, QObject* parent = nullptr);
    ~DiFluidFirmwareUpdateController() override;

    void setRefractometer(RefractometerProxy* refractometer);

    bool updateAvailable() const;
    QString installedVersion() const;
    QString availableVersion() const { return m_availableVersion; }
    QString releaseNotes() const { return m_releaseNotes; }
    State state() const { return m_state; }
    Failure failure() const { return m_failure; }
    QString stateName() const;
    QString failureName() const;
    QString serverMessage() const { return m_serverMessage; }
    // A supported device is connected and there is no token to ask the cloud with.
    bool signInRequired() const;
    bool signingIn() const { return m_signingIn; }
    QString signInError() const { return m_signInError; }
    // The last check for this device and version found nothing newer.
    bool upToDate() const;
    bool deviceReady() const;
    bool checking() const;
    // The last check for this device could not reach DiFluid or was refused.
    bool checkFailed() const { return m_checkFailed; }
    QString signInRefusal(const QString& email, const QString& password) const;
    bool remembersSignIn() const;

    // Why a start would be refused now, or empty if it would go ahead.
    QString startRefusal(const QString& ssid, const QString& password) const;

public slots:
    void checkForUpdates();
    // Begins the session; does nothing unless startRefusal() is empty.
    void startUpdate(const QString& ssid, const QString& password);
    void signIn(const QString& email, const QString& password, bool remember);

signals:
    void changed();

private:
    enum class Step { None, SnAndMac, Random, Cipher, BleKey, KeyCheck, Polling };

    void onTargetChanged();
    void onLinkReadyChanged();
    void onReply(const DiFluidFrame::Message& message);
    void onVersionReply(const QString& model, const QString& version, bool ok, const QJsonValue& data);
    void onReplyTimeout();
    void onPollTick();

    void sendStep(Step step, const DiFluidFrame::Command& command, const QByteArray& payload);
    void requestRandom();
    void requestBleKey();
    void startWifi();
    void fail(Failure failure, const QString& logReason);
    void finishSession(State state);
    void clearAvailability();
    QString reportedVersion() const;
    QJsonObject deviceIdentity() const;
    // True, after dropping the token, when the cloud refused it.
    bool dropTokenIfUnauthorised(const DiFluidCloudClient::Result& result, const QString& during);
    void setToken(const QString& token);
    // Posts the sign-in; `done` gets the error (empty on success) and whether DiFluid
    // itself refused the account, as opposed to the request failing on the way.
    void postSignIn(const QString& email, const QString& password,
                    std::function<void(const QString& error, bool refused)> done);
    void forgetSavedSignIn();

#ifdef DECENZA_TESTING
    friend class tst_DiFluidR2;
#endif

    DiFluidCloudClient* m_cloud;
    AppSettings m_store;
    bool m_signingIn = false;
    bool m_silentSignIn = false;  // re-signing in with the saved sign-in
    // The token came from a silent renewal; if DiFluid refuses it, the owner signs in
    // rather than renewing again, so a refused fresh token cannot loop.
    bool m_tokenFromRenewal = false;
    QString m_signInError;
    QPointer<QNetworkReply> m_signInReply;
    QPointer<RefractometerProxy> m_refractometer;
    QPointer<DiFluidUpdateLink> m_link;

    // Availability, for the device and version it was checked against.
    QPointer<QNetworkReply> m_versionReply;
    QString m_checkedModel;
    QString m_checkedVersion;
    bool m_needsUpdate = false;
    bool m_checkFailed = false;
    QString m_availableVersion;
    QString m_releaseNotes;
    QString m_firmwareUrl;

    // Session.
    State m_state = State::Idle;
    Failure m_failure = Failure::None;
    QString m_serverMessage;
    Step m_step = Step::None;
    QPointer<QNetworkReply> m_sessionReply;
    QString m_ssid;
    QString m_sessionFirmwareUrl;  // fixed at start; a version check may change the offer meanwhile
    QString m_password;
    QString m_serial;
    QString m_mac;
    QString m_random;
    QByteArray m_cipher;
    // A step with no reply has no event to wait on; these bound the wait.
    QTimer m_replyTimer;
    QTimer m_pollTimer;  // the device's own 2 s cadence (dev_ota.dart, pool +0x6d378)
    int m_pollFailures = 0;
    int m_unansweredPolls = 0;
    quint8 m_lastPollValue = 0;
};
