#include "hdsfirmwareupdatecontroller.h"

#include "githubreleaseclient.h"
#include "logfields.h"
#include "ble/scaledevice.h"
#include "ble/scales/scalelogging.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>

namespace {

// Aliases, not copies — the shared helpers already carry the registered marker
// and the tier rules (see scalelogging.h).
#define HDS_UPDATE_WARN(msg) SCALE_WARN_TAGGED("HDS Update", msg)
// INFO tier: a check's OUTCOME is the user's story (did we find an update, and
// to what) — see scalelogging.h's audience rule.
#define HDS_UPDATE_INFO(msg) SCALE_INFO_TAGGED("HDS Update", msg)

constexpr auto kManifestUrl = "https://github.com/decentespresso/openscale/releases/latest/download/manifest.json";
constexpr auto kOpenScaleRepository = "decentespresso/openscale";

QString releaseTag(const QString& version)
{
    return version.startsWith(QLatin1Char('v')) ? version : QStringLiteral("v") + version;
}

} // namespace

HdsFirmwareUpdateController::HdsFirmwareUpdateController(QNetworkAccessManager* networkManager, QObject* parent)
    : QObject(parent)
    , m_network(networkManager)
{
    Q_ASSERT(m_network);
}

// Only the HDS transports report a firmware version (ScaleDevice::supportsFirmwareUpdate).
bool HdsFirmwareUpdateController::hdsConnected() const
{
    return m_scale && m_scale->isConnected() && m_scale->supportsFirmwareUpdate();
}

QString HdsFirmwareUpdateController::installedVersion() const
{
    if (!m_scale)
        return {};
    const QString reported = m_scale->firmwareVersion();
    return m_catalog && m_scale->firmwareVersionIsLedPacked()
        ? m_catalog->resolveLedPackedVersion(reported)
        : reported;
}

QString HdsFirmwareUpdateController::availableVersion() const
{
    return m_availableRelease ? m_availableRelease->version : QString();
}

void HdsFirmwareUpdateController::setScaleDevice(ScaleDevice* scale)
{
    if (m_scale == scale)
        return;
    if (m_scale)
        disconnect(m_scale, nullptr, this, nullptr);
    cancelReleaseNotesRequest();
    // Unconditional, not left to reevaluateAvailability()'s reset, which fires
    // only when availability or its version differs: two scales on the same
    // stale firmware would otherwise carry updateStarted/updateError from the
    // OLD scale onto the new one.
    if (m_updateStarted) {
        m_updateStarted = false;
        emit updateStartedChanged();
    }
    if (!m_updateError.isEmpty()) {
        m_updateError.clear();
        emit updateErrorChanged();
    }
    m_scale = scale;
    if (m_scale) {
        connect(m_scale, &ScaleDevice::connectedChanged, this, &HdsFirmwareUpdateController::reevaluateAvailability);
        connect(m_scale, &ScaleDevice::firmwareVersionChanged, this, &HdsFirmwareUpdateController::reevaluateAvailability);
        connect(m_scale, &ScaleDevice::firmwareUpdateRejected, this, &HdsFirmwareUpdateController::onFirmwareUpdateRejected);
    }
    reevaluateAvailability();
    emit activeScaleChanged();
}

// The hourly app-update check calls this too; with no HDS it does nothing (#2253:
// a Skale owner's log held 19 GitHub fetches it could never use).
void HdsFirmwareUpdateController::checkForUpdates()
{
    if (!hdsConnected())
        return;
    if (m_manifestReply)
        m_manifestReply->abort();
    m_checking = true;
    emit checkingChanged();

    QNetworkReply* reply = m_network->get(GitHubReleaseClient::requestForUrl(
        QUrl(QString::fromLatin1(kManifestUrl))));
    m_manifestReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply != m_manifestReply) {
            reply->deleteLater();
            return;
        }
        m_manifestReply = nullptr;
        m_checking = false;
        emit checkingChanged();
        if (!reply)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            // INFO: almost always the tablet being offline, which the next check retries.
            reportManifest(QStringLiteral("Manifest check failed: stage=manifest host=%1 networkError=%2 httpStatus=%3")
                .arg(DecenzaLog::field(reply->url().host())).arg(static_cast<int>(reply->error()))
                .arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()), false);
            reply->deleteLater();
            return;
        }
        QString error;
        const auto catalog = HdsFirmwareCatalog::fromJson(reply->readAll(), &error);
        reply->deleteLater();
        if (!catalog) {
            reportManifest(QStringLiteral("Manifest ignored: %1").arg(error), true);
            return;
        }
        m_catalog = catalog;
        reevaluateAvailability();
        if (!hdsConnected()) {
            reportManifest(QStringLiteral("Checked manifest: the HDS disconnected before it arrived"), false);
        } else if (m_updateAvailable) {
            reportManifest(QStringLiteral("Checked manifest: update available, %1 -> %2")
                               .arg(installedVersion(), availableVersion()), false);
        } else {
            reportManifest(QStringLiteral("Checked manifest: up to date at %1").arg(installedVersion()), false);
        }
    });
}

// Checked hourly with the same answer almost every time (56 identical lines in two
// days), so only a changed result is logged, carrying the count it replaced.
void HdsFirmwareUpdateController::reportManifest(const QString& text, bool failure)
{
    LogCollapse::Collapsed collapsed;
    if (!m_manifestLog.shouldLog(QStringLiteral("manifest"), text, QDateTime::currentMSecsSinceEpoch(), &collapsed))
        return;
    if (failure)
        HDS_UPDATE_WARN(text + LogCollapse::suffix(collapsed));
    else
        HDS_UPDATE_INFO(text + LogCollapse::suffix(collapsed));
}

void HdsFirmwareUpdateController::loadReleaseNotes()
{
    if (!m_availableRelease || m_releaseNotesLoading || !m_releaseNotes.isEmpty())
        return;
    m_releaseNotesLoading = true;
    emit releaseNotesLoadingChanged();
    QNetworkReply* reply = m_network->get(GitHubReleaseClient::releaseRequest(
        QString::fromLatin1(kOpenScaleRepository), releaseTag(m_availableRelease->version)));
    m_releaseNotesReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply != m_releaseNotesReply) {
            reply->deleteLater();
            return;
        }
        m_releaseNotesReply = nullptr;
        m_releaseNotesLoading = false;
        emit releaseNotesLoadingChanged();
        if (!reply)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            HDS_UPDATE_WARN(QStringLiteral("Release notes check failed: %1").arg(reply->errorString()));
            reply->deleteLater();
            return;
        }
        QString error;
        const auto release = GitHubReleaseClient::parseRelease(reply->readAll(), &error);
        reply->deleteLater();
        if (!release) {
            HDS_UPDATE_WARN(QStringLiteral("Release notes ignored: %1").arg(error));
            return;
        }
        m_releaseNotes = release->body;
        emit releaseNotesChanged();
    });
}

void HdsFirmwareUpdateController::startUpdate()
{
    reevaluateAvailability();
    if (!m_updateAvailable || !m_scale || m_updateStarted)
        return;
    if (!m_updateError.isEmpty()) {
        m_updateError.clear();
        emit updateErrorChanged();
    }
    // Set BEFORE dispatching: DecentScaleWifi can emit firmwareUpdateRejected()
    // synchronously from inside startFirmwareUpdate() when the send fails
    // outright (socket not connected), and onFirmwareUpdateRejected()'s
    // "nothing in flight" guard would otherwise drop it.
    m_updateStarted = true;
    emit updateStartedChanged();
    // Name the release. The scale then installs it without showing its own
    // picker or asking for a hold-to-confirm, and re-resolves the version
    // against its own signed catalog before writing anything.
    m_scale->startFirmwareUpdate(m_availableRelease->version);
}

void HdsFirmwareUpdateController::onFirmwareUpdateRejected(const QString& reason)
{
    // Accepted gap: reevaluateAvailability() can also reset m_updateStarted
    // (e.g. the scale reconnecting) without setting m_updateError, so a
    // rejection racing that reset is dropped silently. Narrow — the WiFi reply
    // is near-immediate — and within this class's "silence is not success"
    // contract.
    if (!m_updateStarted)
        return;
    m_updateStarted = false;
    m_updateError = reason;
    emit updateStartedChanged();
    emit updateErrorChanged();
}

void HdsFirmwareUpdateController::cancelReleaseNotesRequest()
{
    if (m_releaseNotesReply) {
        QNetworkReply* reply = m_releaseNotesReply;
        m_releaseNotesReply = nullptr;
        reply->abort();
    }
    if (!m_releaseNotesLoading)
        return;
    m_releaseNotesLoading = false;
    emit releaseNotesLoadingChanged();
}

void HdsFirmwareUpdateController::reevaluateAvailability()
{
    const auto oldVersion = availableVersion();
    const bool wasAvailable = m_updateAvailable;
    const QString installed = installedVersion();
    const bool installedChanged = installed != m_shownInstalledVersion;
    m_shownInstalledVersion = installed;
    m_availableRelease.reset();
    if (m_catalog && hdsConnected())
        m_availableRelease = m_catalog->newestEligibleRelease(installed);
    setUpdateAvailable(m_availableRelease.has_value());
    if (wasAvailable != m_updateAvailable || oldVersion != availableVersion()) {
        cancelReleaseNotesRequest();
        m_releaseNotes.clear();
        m_updateStarted = false;
        m_updateError.clear();
        emit releaseNotesChanged();
        emit updateStartedChanged();
        emit updateErrorChanged();
        emit availabilityChanged();
    } else if (installedChanged) {
        emit availabilityChanged();
    }
    if (!m_catalog && !m_manifestReply && hdsConnected())
        checkForUpdates();
}

void HdsFirmwareUpdateController::setUpdateAvailable(bool available)
{
    if (m_updateAvailable == available)
        return;
    m_updateAvailable = available;
    emit updateAvailableChanged();
}
