#include "difluidfirmwareupdatecontroller.h"

#include "ble/refractometers/difluidupdatelink.h"
#include "ble/refractometers/refractometerdevice.h"
#include "ble/refractometers/refractometerlogging.h"
#include "ble/refractometers/refractometerproxy.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSysInfo>
#include <QUuid>
#include <QNetworkReply>
#include <QtGlobal>

#define UPDATE_INFO(msg) REFRACTOMETER_INFO_TAGGED("DiFluid Update", msg)
#define UPDATE_WARN(msg) REFRACTOMETER_WARN_TAGGED("DiFluid Update", msg)

namespace {

const QString kTokenKey = QStringLiteral("difluid/accessToken");
const QString kSignedInAtKey = QStringLiteral("difluid/signedInAt");
const QString kInstallIdKey = QStringLiteral("difluid/installId");
const QString kEmailKey = QStringLiteral("difluid/email");
const QString kPasswordKey = QStringLiteral("difluid/password");

constexpr int REPLY_TIMEOUT_MS = 5000;
constexpr int POLL_INTERVAL_MS = 2000;
// dev_ota.dart's polling closure ends the attempt once its failure count reaches 5.
constexpr int MAX_POLL_FAILURES = 5;
constexpr int MAX_UNANSWERED_POLLS = 5;
bool truthy(const QJsonValue& v) {
    if (v.isBool()) return v.toBool();
    if (v.isDouble()) return v.toInt() != 0;
    return v.toString().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || v.toString() == QLatin1String("1");
}

QString releaseNotesFrom(const QJsonObject& data) {
    QStringList lines;
    for (const QJsonValue& item : data.value(QLatin1String("updateDescList")).toArray()) {
        if (item.isString()) lines.append(item.toString());
        else if (item.isObject()) {
            const QJsonObject o = item.toObject();
            for (const char* key : {"desc", "content", "updateDesc", "text"}) {
                if (o.value(QLatin1String(key)).isString()) {
                    lines.append(o.value(QLatin1String(key)).toString());
                    break;
                }
            }
        }
    }
    if (lines.isEmpty()) return data.value(QLatin1String("updateDesc")).toString();
    return lines.join(QLatin1Char('\n'));
}

// For the log; the token itself is never logged.
QString describeTokenLifetime(const QString& token) {
    const QStringList parts = token.split(QLatin1Char('.'));
    if (parts.size() == 3) {
        const QJsonObject claims = QJsonDocument::fromJson(QByteArray::fromBase64(
            parts[1].toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)).object();
        if (claims.contains(QLatin1String("exp"))) {
            const QDateTime expires = QDateTime::fromSecsSinceEpoch(qint64(claims.value(QLatin1String("exp")).toDouble()));
            const qint64 days = QDateTime::currentDateTime().daysTo(expires);
            QString issued;
            if (claims.contains(QLatin1String("iat"))) {
                const QDateTime at = QDateTime::fromSecsSinceEpoch(qint64(claims.value(QLatin1String("iat")).toDouble()));
                issued = QStringLiteral(", issued %1, a lifetime of %2 hours")
                             .arg(at.toOffsetFromUtc(at.offsetFromUtc()).toString(Qt::ISODate))
                             .arg(at.secsTo(expires) / 3600);
            }
            return QStringLiteral("the token expires %1 (%2 days from now%3)")
                .arg(expires.toOffsetFromUtc(expires.offsetFromUtc()).toString(Qt::ISODate)).arg(days).arg(issued);
        }
        return QStringLiteral("the token is a JWT with no expiry claim (claims: %1)").arg(claims.keys().join(QLatin1Char(',')));
    }
    return QStringLiteral("the token is not a JWT (%1 characters), so its lifetime is unknown").arg(token.size());
}

} // namespace

DiFluidFirmwareUpdateController::DiFluidFirmwareUpdateController(QNetworkAccessManager* manager, QObject* parent)
    : QObject(parent), m_cloud(new DiFluidCloudClient(manager, this)) {
    m_cloud->setAccessToken(m_store.value(kTokenKey).toString());
    m_replyTimer.setSingleShot(true);
    m_replyTimer.setInterval(REPLY_TIMEOUT_MS);
    connect(&m_replyTimer, &QTimer::timeout, this, &DiFluidFirmwareUpdateController::onReplyTimeout);
    m_pollTimer.setInterval(POLL_INTERVAL_MS);
    connect(&m_pollTimer, &QTimer::timeout, this, &DiFluidFirmwareUpdateController::onPollTick);
}

DiFluidFirmwareUpdateController::~DiFluidFirmwareUpdateController() {
    if (m_versionReply) m_versionReply->abort();
    if (m_sessionReply) m_sessionReply->abort();
    if (m_signInReply) m_signInReply->abort();
}

void DiFluidFirmwareUpdateController::setRefractometer(RefractometerProxy* refractometer) {
    if (m_refractometer) disconnect(m_refractometer, nullptr, this, nullptr);
    m_refractometer = refractometer;
    if (m_refractometer)
        connect(m_refractometer, &RefractometerProxy::targetChanged, this,
                &DiFluidFirmwareUpdateController::onTargetChanged);
    onTargetChanged();
}

void DiFluidFirmwareUpdateController::onTargetChanged() {
    RefractometerDevice* target = m_refractometer ? m_refractometer->target() : nullptr;
    DiFluidUpdateLink* link = target ? target->difluidUpdateLink() : nullptr;
    if (link == m_link) return;
    if (m_link) disconnect(m_link, nullptr, this, nullptr);
    if (m_state == State::Unlocking || m_state == State::Connecting)
        fail(Failure::DeviceLost, QStringLiteral("the refractometer was replaced"));
    m_link = link;
    if (m_link) {
        connect(m_link, &DiFluidUpdateLink::readyChanged, this, &DiFluidFirmwareUpdateController::onLinkReadyChanged);
        connect(m_link, &DiFluidUpdateLink::replyReceived, this, &DiFluidFirmwareUpdateController::onReply);
    }
    clearAvailability();
    onLinkReadyChanged();
}

void DiFluidFirmwareUpdateController::onLinkReadyChanged() {
    const bool ready = m_link && m_link->isReady();
    if (!ready) {
        if (m_state == State::Unlocking || m_state == State::Connecting)
            fail(Failure::DeviceLost, QStringLiteral("the refractometer disconnected"));
        if (m_versionReply) m_versionReply->abort();
        emit changed();
        return;
    }
    // A fresh connection starts with a clean dialog; the result of an earlier attempt
    // belongs to the link that ran it.
    if (m_state == State::Begun || m_state == State::Failed) {
        m_state = State::Idle;
        m_failure = Failure::None;
        m_serverMessage.clear();
    }
    checkForUpdates();
}

bool DiFluidFirmwareUpdateController::updateAvailable() const {
    return m_link && m_link->isReady() && m_needsUpdate && m_checkedModel == m_link->deviceModel()
           && m_checkedVersion == reportedVersion();
}

QString DiFluidFirmwareUpdateController::installedVersion() const {
    return m_link && m_link->isReady() ? m_link->firmwareVersion() : QString();
}

QString DiFluidFirmwareUpdateController::reportedVersion() const {
    if (!m_link) return {};
#ifndef QT_NO_DEBUG
    // Debug builds only: report an older version so an up-to-date device is offered
    // its current firmware, and the whole update path can be exercised on it.
    const QString override = qEnvironmentVariable("DECENZA_DIFLUID_REPORT_VERSION");
    if (!override.isEmpty()) return override;
#endif
    return m_link->firmwareVersion();
}

void DiFluidFirmwareUpdateController::clearAvailability() {
    if (m_versionReply) m_versionReply->abort();
    m_checkedModel.clear();
    m_checkedVersion.clear();
    m_needsUpdate = false;
    m_availableVersion.clear();
    m_releaseNotes.clear();
    m_firmwareUrl.clear();
}

void DiFluidFirmwareUpdateController::checkForUpdates() {
    if (!m_link || !m_link->isReady()) return;
    if (m_state == State::Unlocking || m_state == State::Connecting) return;  // the session owns the offer
    if (!m_cloud->hasAccessToken()) {
        emit changed();  // signInRequired() turns true
        return;
    }
    const QString model = m_link->deviceModel();
    const QString version = reportedVersion();
    if (model.isEmpty() || version.isEmpty()) {
        UPDATE_WARN(QStringLiteral("Not checking for firmware: the refractometer reported no %1")
                        .arg(model.isEmpty() ? QStringLiteral("model") : QStringLiteral("version")));
        return;
    }
    if (m_checkedModel != model || m_checkedVersion != version) clearAvailability();
    if (m_versionReply) m_versionReply->abort();
    if (version != m_link->firmwareVersion())
        UPDATE_INFO(QStringLiteral("Reporting firmware %1 instead of %2 (DECENZA_DIFLUID_REPORT_VERSION)")
                        .arg(version, m_link->firmwareVersion()));
    m_versionReply = m_cloud->post(
        QString::fromLatin1(DiFluidCloudClient::VERSION_PATH),
        QJsonObject{{QStringLiteral("deviceModel"), model}, {QStringLiteral("deviceVersion"), version}},
        {QStringLiteral("isNeedUpdate"), QStringLiteral("deviceVersion"), QStringLiteral("deviceBinUrl")},
        [this, model, version](const DiFluidCloudClient::Result& r) {
            if (dropTokenIfUnauthorised(r, QStringLiteral("the update check"))) return;
            onVersionReply(model, version, r.ok, r.data);
        });
    m_checkFailed = false;
    emit changed();  // checking() turned true
}

bool DiFluidFirmwareUpdateController::checking() const {
    return m_versionReply && m_versionReply->isRunning();
}

void DiFluidFirmwareUpdateController::onVersionReply(const QString& model, const QString& version, bool ok,
                                                     const QJsonValue& data) {
    if (!m_link || model != m_link->deviceModel() || version != reportedVersion()) return;
    if (!ok) {  // keep the last result for this device and version
        m_checkFailed = true;
        emit changed();
        return;
    }
    const QJsonObject d = data.toObject();
    const bool needs = truthy(d.value(QLatin1String("isNeedUpdate")));
    const QString url = d.value(QLatin1String("deviceBinUrl")).toString();
    if (needs && url.isEmpty()) {
        UPDATE_WARN(QStringLiteral("The cloud offers an update for %1 %2 but no firmware link; not offering it")
                        .arg(model, version));
        m_checkFailed = true;
        emit changed();  // checking() turned false
        return;
    }
    m_checkedModel = model;
    m_checkedVersion = version;
    m_needsUpdate = needs;
    m_availableVersion = needs ? d.value(QLatin1String("deviceVersion")).toString() : QString();
    m_releaseNotes = needs ? releaseNotesFrom(d) : QString();
    m_firmwareUrl = needs ? url : QString();
    UPDATE_INFO(needs ? QStringLiteral("Firmware %1 is available for %2 (installed %3)").arg(m_availableVersion, model, version)
                      : QStringLiteral("%1 firmware %2 is up to date").arg(model, version));
    emit changed();
}

// === Session ===

QString DiFluidFirmwareUpdateController::startRefusal(const QString& ssid, const QString& password) const {
    if (m_state == State::Unlocking || m_state == State::Connecting) return QStringLiteral("busy");
    if (!updateAvailable()) return QStringLiteral("unavailable");
    if (ssid.isEmpty()) return QStringLiteral("noNetworkName");
    if (!DiFluidFrame::otaWifiConnectPayload(ssid, password, m_firmwareUrl)) return QStringLiteral("tooLong");
    return {};
}

QJsonObject DiFluidFirmwareUpdateController::deviceIdentity() const {
    return {{QStringLiteral("deviceModel"), m_link->deviceModel()},
            {QStringLiteral("mac"), m_mac},
            {QStringLiteral("sn"), m_serial}};
}

void DiFluidFirmwareUpdateController::startUpdate(const QString& ssid, const QString& password) {
    const QString refusal = startRefusal(ssid, password);
    if (!refusal.isEmpty()) {
        UPDATE_WARN(QStringLiteral("Not starting the firmware update: %1").arg(refusal));
        return;
    }
    m_ssid = ssid;
    m_password = password;
    m_sessionFirmwareUrl = m_firmwareUrl;
    m_state = State::Unlocking;
    m_failure = Failure::None;
    m_serverMessage.clear();
    m_pollFailures = 0;
    m_unansweredPolls = 0;
    UPDATE_INFO(QStringLiteral("Starting the WiFi update of %1 %2 to %3")
                    .arg(m_link->deviceModel(), m_link->firmwareVersion(), m_availableVersion));
    emit changed();
    sendStep(Step::SnAndMac, DiFluidFrame::GET_SN_AND_MAC, {});
}

void DiFluidFirmwareUpdateController::sendStep(Step step, const DiFluidFrame::Command& command,
                                               const QByteArray& payload) {
    m_step = step;
    if (!m_link || !m_link->send(command, payload, DiFluidFrame::KEY_LEVEL)) {
        fail(Failure::NoAnswer, QStringLiteral("could not write func=%1 reg=%2").arg(command.func).arg(command.reg));
        return;
    }
    m_replyTimer.start();
}

void DiFluidFirmwareUpdateController::onReply(const DiFluidFrame::Message& m) {
    // The capture record: every update-register reply, its content only where it holds no
    // secret. Judged by the reply's register, not the session step, so a late reply cannot
    // slip through: the challenge answer, and the WiFi connect echo with its password.
    const bool secret = m.is(DiFluidFrame::CHALLENGE_ANSWER_REPLY) || m.is(DiFluidFrame::OTA_WIFI_WITH_CONNECT);
    UPDATE_INFO(QStringLiteral("Device reply func=%1 reg=%2 level %3 addr %4, %5 bytes%6")
                    .arg(m.func).arg(m.reg).arg(m.keyLevel).arg(m.addr).arg(m.payload.size())
                    .arg(secret ? QString() : QStringLiteral(": ") + QString(m.payload.toHex(' '))));

    if (m.func == 6) {
        // Each step takes only its own reply, so a late one from an earlier attempt is ignored.
        if (m_step == Step::SnAndMac && m.is(DiFluidFrame::SN_AND_MAC_REPLY)) {
            m_replyTimer.stop();
            const auto id = DiFluidFrame::parseSnAndMac(m.payload);
            if (!id || id->serial.isEmpty()) {
                fail(Failure::NoAnswer, QStringLiteral("serial/MAC reply unreadable"));
                return;
            }
            m_serial = id->serial;
            m_mac = id->mac;
            requestRandom();
        } else if (m_step == Step::Cipher && m.is(DiFluidFrame::CHALLENGE_ANSWER_REPLY)) {
            m_replyTimer.stop();
            m_cipher = m.payload.left(16);
            if (m_cipher.isEmpty()) {
                fail(Failure::NoAnswer, QStringLiteral("empty challenge answer"));
                return;
            }
            requestBleKey();
        } else if (m_step == Step::KeyCheck && m.is(DiFluidFrame::KEY_CHECK_REPLY)) {
            m_replyTimer.stop();
            // CoffeeOS does not gate on this reply (dev_ota.dart 0x136e138-0x136e17c); the
            // WiFi request's answer is the real test of the key.
            startWifi();
        }
        return;
    }
    if (m_step == Step::Polling && m.is(DiFluidFrame::OTA_WIFI_ASK_STATE) && !m.payload.isEmpty()) {
        m_unansweredPolls = 0;
        m_lastPollValue = quint8(m.payload[0]);
        switch (DiFluidFrame::classifyOtaWifiState(m_lastPollValue)) {
        case DiFluidFrame::OtaWifiState::Connecting: return;
        case DiFluidFrame::OtaWifiState::Begun: finishSession(State::Begun); return;
        case DiFluidFrame::OtaWifiState::WifiFailed:
        case DiFluidFrame::OtaWifiState::NetworkFailed:
            if (++m_pollFailures < MAX_POLL_FAILURES) return;
            fail(DiFluidFrame::classifyOtaWifiState(m_lastPollValue) == DiFluidFrame::OtaWifiState::WifiFailed
                     ? Failure::WrongPassword : Failure::NoInternet,
                 QStringLiteral("state %1 after %2 failed reports").arg(m_lastPollValue).arg(m_pollFailures));
            return;
        }
    }
}

void DiFluidFirmwareUpdateController::requestRandom() {
    m_step = Step::Random;
    m_sessionReply = m_cloud->post(QString::fromLatin1(DiFluidCloudClient::RANDOM_PATH), deviceIdentity(), {},
                                   [this](const DiFluidCloudClient::Result& r) {
        if (m_step != Step::Random) return;
        if (!r.ok) {
            dropTokenIfUnauthorised(r, QStringLiteral("the update unlock"));
            m_serverMessage = r.msg;
            fail(Failure::ServerRefused, QStringLiteral("random: %1").arg(r.whyNot));
            return;
        }
        m_random = DiFluidCloudClient::stringField(r, QStringLiteral("random"));
        const auto field = DiFluidFrame::fixedField(m_random.toUtf8(), 16);
        if (m_random.isEmpty() || !field) {
            fail(Failure::ServerRefused, QStringLiteral("random is %1 bytes, not 1-16").arg(m_random.toUtf8().size()));
            return;
        }
        sendStep(Step::Cipher, DiFluidFrame::VERIFICATION_RANDOM, *field);
    });
}

void DiFluidFirmwareUpdateController::requestBleKey() {
    m_step = Step::BleKey;
    QJsonObject body = deviceIdentity();
    // Lower-case hex of the 16 bytes (live, 2026-11-29). The same bytes as text got code
    // 20011 "The cipher validation failed", and as a JSON array 400 "Parameter
    // verification failed".
    body.insert(QStringLiteral("cipher"), QString::fromLatin1(m_cipher.toHex()));
    m_sessionReply = m_cloud->post(QString::fromLatin1(DiFluidCloudClient::BLE_KEY_PATH), body, {},
                                   [this](const DiFluidCloudClient::Result& r) {
        if (m_step != Step::BleKey) return;
        if (!r.ok) {
            dropTokenIfUnauthorised(r, QStringLiteral("the update unlock"));
            m_serverMessage = r.msg;
            fail(Failure::ServerRefused, QStringLiteral("bleKey: %1").arg(r.whyNot));
            return;
        }
        QString whyNot;
        const auto unlock = DiFluidFrame::deriveLevel2(DiFluidCloudClient::stringField(r, QStringLiteral("bleKey")),
                                                       m_random, m_link->padding(), &whyNot);
        if (!unlock) {
            fail(Failure::ServerRefused, QStringLiteral("bleKey unusable: %1").arg(whyNot));
            return;
        }
        m_link->setLevel2Cipher(unlock->cipher);
        sendStep(Step::KeyCheck, DiFluidFrame::CHECK_2_LEVEL_KEY, unlock->proof);
    });
}

void DiFluidFirmwareUpdateController::startWifi() {
    const auto payload = DiFluidFrame::otaWifiConnectPayload(m_ssid, m_password, m_sessionFirmwareUrl);
    m_password.clear();
    if (!payload || !m_link->send(DiFluidFrame::OTA_WIFI_WITH_CONNECT, *payload, DiFluidFrame::OTA_KEY_LEVEL)) {
        fail(Failure::NoAnswer, QStringLiteral("could not write the WiFi request"));
        return;
    }
    m_step = Step::Polling;
    m_state = State::Connecting;
    UPDATE_INFO(QStringLiteral("WiFi details sent; asking the refractometer for its state every %1 ms")
                    .arg(POLL_INTERVAL_MS));
    emit changed();
    m_pollTimer.start();
}

void DiFluidFirmwareUpdateController::onPollTick() {
    if (m_unansweredPolls >= MAX_UNANSWERED_POLLS) {
        fail(Failure::NoAnswer, QStringLiteral("no reply to %1 state queries").arg(m_unansweredPolls));
        return;
    }
    ++m_unansweredPolls;
    if (!m_link || !m_link->send(DiFluidFrame::OTA_WIFI_ASK_STATE, {}, DiFluidFrame::OTA_KEY_LEVEL))
        fail(Failure::NoAnswer, QStringLiteral("could not write a state query"));
}

void DiFluidFirmwareUpdateController::onReplyTimeout() {
    fail(Failure::NoAnswer, QStringLiteral("no reply within %1 ms at step %2")
                                .arg(REPLY_TIMEOUT_MS).arg(int(m_step)));
}

void DiFluidFirmwareUpdateController::fail(Failure failure, const QString& logReason) {
    m_failure = failure;
    UPDATE_WARN(QStringLiteral("Firmware update did not start (%1): %2").arg(failureName(), logReason));
    finishSession(State::Failed);
}

void DiFluidFirmwareUpdateController::finishSession(State state) {
    m_replyTimer.stop();
    m_pollTimer.stop();
    if (m_sessionReply) m_sessionReply->abort();
    m_step = Step::None;
    m_password.clear();
    m_random.clear();
    m_cipher.clear();
    m_sessionFirmwareUrl.clear();
    if (m_link) m_link->clearLevel2Cipher();
    m_state = state;
    if (state == State::Begun)
        UPDATE_INFO(QStringLiteral("The refractometer reached the network and is updating on its own"));
    emit changed();
}

// === DiFluid sign-in ===

bool DiFluidFirmwareUpdateController::deviceReady() const {
    return m_link && m_link->isReady();
}

bool DiFluidFirmwareUpdateController::signInRequired() const {
    return deviceReady() && !m_cloud->hasAccessToken() && !m_silentSignIn;
}

bool DiFluidFirmwareUpdateController::upToDate() const {
    return deviceReady() && !m_checkedModel.isEmpty() && !m_needsUpdate
           && m_checkedModel == m_link->deviceModel() && m_checkedVersion == reportedVersion();
}

QString DiFluidFirmwareUpdateController::signInRefusal(const QString& email, const QString& password) const {
    if (m_signingIn || m_silentSignIn) return QStringLiteral("busy");
    if (email.trimmed().isEmpty() || password.isEmpty()) return QStringLiteral("missingCredentials");
    return {};
}

void DiFluidFirmwareUpdateController::setToken(const QString& token) {
    m_cloud->setAccessToken(token);
    m_tokenFromRenewal = false;
    if (token.isEmpty()) {
        m_store.remove(kTokenKey);
        m_store.remove(kSignedInAtKey);
    } else {
        m_store.setValue(kTokenKey, token);
        m_store.setValue(kSignedInAtKey, QDateTime::currentDateTimeUtc());
    }
}

bool DiFluidFirmwareUpdateController::remembersSignIn() const {
    return !m_store.value(kEmailKey).toString().isEmpty() && !m_store.value(kPasswordKey).toString().isEmpty();
}

void DiFluidFirmwareUpdateController::forgetSavedSignIn() {
    m_store.remove(kEmailKey);
    m_store.remove(kPasswordKey);
}

void DiFluidFirmwareUpdateController::signIn(const QString& email, const QString& password, bool remember) {
    const QString refusal = signInRefusal(email, password);
    if (!refusal.isEmpty()) {
        UPDATE_WARN(QStringLiteral("Not signing in to DiFluid: %1").arg(refusal));
        return;
    }
    m_signingIn = true;
    m_signInFailure.clear();
    emit changed();
    const QString trimmed = email.trimmed();
    postSignIn(trimmed, password, [this, trimmed, password, remember](const QString& error, bool refused) {
        m_signingIn = false;
        m_signInFailure = error.isEmpty() ? QString()
                          : refused       ? QStringLiteral("refused")
                                          : QStringLiteral("unreachable");
        if (error.isEmpty()) {
            if (remember) {
                m_store.setValue(kEmailKey, trimmed);
                m_store.setValue(kPasswordKey, password);
            } else {
                forgetSavedSignIn();
            }
            UPDATE_INFO(remember ? QStringLiteral("The DiFluid sign-in is remembered for renewal")
                                 : QStringLiteral("The DiFluid sign-in is not remembered"));
        }
        emit changed();
        if (error.isEmpty()) checkForUpdates();
    });
}

void DiFluidFirmwareUpdateController::postSignIn(const QString& email, const QString& password,
                                                 std::function<void(const QString&, bool)> done) {
    QString installId = m_store.value(kInstallIdKey).toString();
    if (installId.isEmpty()) {
        installId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_store.setValue(kInstallIdKey, installId);
    }
    // The fields DFUserController::login sends (user.dart), with this install's own id
    // and name in place of the phone's.
    const QJsonObject body{{QStringLiteral("email"), email},
                           {QStringLiteral("password"), password},
                           {QStringLiteral("deviceId"), installId},
                           {QStringLiteral("installedId"), installId},
                           {QStringLiteral("code"), QString()},
                           {QStringLiteral("phoneName"), QStringLiteral("Decenza")},
                           {QStringLiteral("phoneBrand"), QSysInfo::productType()},
                           {QStringLiteral("analyticsAppId"), QStringLiteral("coffeeos")}};
    m_signInReply = m_cloud->post(QString::fromLatin1(DiFluidCloudClient::LOGIN_PATH), body, {},
                                  [this, onDone = std::move(done)](const DiFluidCloudClient::Result& r) {
        const QString token = r.ok ? DiFluidCloudClient::stringField(r, QStringLiteral("accessToken")) : QString();
        if (token.isEmpty()) {
            const QString error = !r.ok ? (r.msg.isEmpty() ? r.whyNot : r.msg)
                                        : QStringLiteral("DiFluid's reply carried no access token");
            UPDATE_WARN(QStringLiteral("DiFluid sign-in failed: %1").arg(r.ok ? error : r.whyNot));
            // A result code means DiFluid answered and turned the account down; no code
            // means the request never got an answer (network, timeout, server error).
            onDone(error, r.code.has_value() && r.httpStatus >= 200 && r.httpStatus < 300);
            return;
        }
        setToken(token);
        UPDATE_INFO(QStringLiteral("Signed in to DiFluid; %1").arg(describeTokenLifetime(token)));
        clearAvailability();
        onDone({}, false);
    });
}

bool DiFluidFirmwareUpdateController::dropTokenIfUnauthorised(const DiFluidCloudClient::Result& result,
                                                              const QString& during) {
    if (!DiFluidCloudClient::isUnauthorised(result)) {
        if (result.ok) m_tokenFromRenewal = false;  // DiFluid took it, so it may be renewed again
        return false;
    }
    const QDateTime signedInAt = m_store.value(kSignedInAtKey).toDateTime();
    UPDATE_INFO(QStringLiteral("DiFluid refused the saved sign-in during %1%2; signing in again is needed")
                    .arg(during, signedInAt.isValid()
                                     ? QStringLiteral(", %1 hours after it was made")
                                           .arg(signedInAt.secsTo(QDateTime::currentDateTimeUtc()) / 3600)
                                     : QString()));
    const bool renewedTokenRefused = m_tokenFromRenewal;
    setToken({});
    clearAvailability();
    // A remembered sign-in renews the token without asking, but not a renewed token DiFluid
    // never accepted: that ends at the sign-in step rather than in a loop.
    if (renewedTokenRefused) {
        UPDATE_WARN(QStringLiteral("DiFluid refused the token a renewal had just issued; signing in again is needed"));
    } else if (remembersSignIn() && !m_silentSignIn && !m_signingIn) {
        m_silentSignIn = true;
        UPDATE_INFO(QStringLiteral("Renewing the DiFluid sign-in with the remembered account"));
        postSignIn(m_store.value(kEmailKey).toString(), m_store.value(kPasswordKey).toString(),
                   [this](const QString& error, bool refused) {
            m_silentSignIn = false;
            if (error.isEmpty()) m_tokenFromRenewal = true;
            // Forgotten only when DiFluid turned it down; a network failure keeps it for next time.
            if (refused) forgetSavedSignIn();
            emit changed();
            if (error.isEmpty()) checkForUpdates();
        });
    }
    emit changed();
    return true;
}

QString DiFluidFirmwareUpdateController::stateName() const {
    switch (m_state) {
    case State::Idle: return QStringLiteral("idle");
    case State::Unlocking: return QStringLiteral("unlocking");
    case State::Connecting: return QStringLiteral("connecting");
    case State::Begun: return QStringLiteral("begun");
    case State::Failed: return QStringLiteral("failed");
    }
    return {};
}

QString DiFluidFirmwareUpdateController::failureName() const {
    switch (m_failure) {
    case Failure::None: return {};
    case Failure::ServerRefused: return QStringLiteral("serverRefused");
    case Failure::NoAnswer: return QStringLiteral("noAnswer");
    case Failure::WrongPassword: return QStringLiteral("wrongPassword");
    case Failure::NoInternet: return QStringLiteral("noInternet");
    case Failure::DeviceLost: return QStringLiteral("deviceLost");
    }
    return {};
}
