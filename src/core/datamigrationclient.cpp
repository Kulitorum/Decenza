#include "core/diagnosticlogging.h"
#include "datamigrationclient.h"
#include "appsettings.h"
#include "settings.h"
#include "settingsserializer.h"
#include "fullbackuprestore.h"
#include "translationmanager.h"
#include "../network/localnetworkaccess.h"
#include "profilestorage.h"
#include "../profile/profile.h"
#include "../profile/profilesavehelper.h"
#include "../history/shothistorystorage.h"
#include "../screensaver/screensavervideomanager.h"
#include "../ai/aimanager.h"
#include "../ai/aiconversation.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QDir>
#include <QDebug>
#include <QFileInfo>
#include <QUrl>
#include <QNetworkInterface>
#include <QTcpSocket>
#include <QHostAddress>
#include <QSslError>
#include <QSslConfiguration>
#include <QSettings>
#include <QSet>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QRunnable>
#include <QThreadPool>
#include <QUuid>

static QString sourceTooOldError(TranslationManager* translations)
{
    return translateOrFallback(translations, QString::fromLatin1(UpgradeFloor::kSourceTooOldKey),
                               UpgradeFloor::sourceTooOldMessage());
}

struct DataMigrationClient::FullBackupDownload {
    std::shared_ptr<QTemporaryDir> directory = std::make_shared<QTemporaryDir>();
    bool writing = false;
    bool failed = false;
};

DataMigrationClient::DataMigrationClient(QNetworkAccessManager* networkManager, QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
{
    Q_ASSERT(networkManager);
}

DataMigrationClient::~DataMigrationClient()
{
    stopDiscovery();
    cancel();
    delete m_tempDir;
}

void DataMigrationClient::setFullBackupRestore(FullBackupRestore* restore)
{
    m_fullRestore = restore;
}

void DataMigrationClient::setupSslHandling(QNetworkReply* reply)
{
    // LAN migration servers use self-signed certificates.
    connect(reply, &QNetworkReply::sslErrors, this, [reply](const QList<QSslError>& errors) {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Ignoring SSL errors for LAN migration:" << errors.size();
        reply->ignoreSslErrors();
    });
}

void DataMigrationClient::addSessionCookie(QNetworkRequest& request)
{
    if (!m_sessionToken.isEmpty()) {
        request.setRawHeader("Cookie", QString("decenza_session=%1").arg(m_sessionToken).toUtf8());
    }
}

void DataMigrationClient::saveSessionToken(const QString& serverHost, const QString& token)
{
    AppSettings settings;
    settings.beginGroup("migration_sessions");
    settings.setValue(serverHost, token);
    settings.endGroup();
}

QString DataMigrationClient::loadSessionToken(const QString& serverHost)
{
    AppSettings settings;
    settings.beginGroup("migration_sessions");
    QString token = settings.value(serverHost).toString();
    settings.endGroup();
    return token;
}

void DataMigrationClient::connectToServer(const QString& serverUrl)
{
    if (m_connecting || isImporting()) {
        return;
    }
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::DeviceMigration);

    m_serverUrl = serverUrl;
    if (!m_serverUrl.startsWith("http://") && !m_serverUrl.startsWith("https://")) {
        m_serverUrl = "http://" + m_serverUrl;
    }
    if (m_serverUrl.endsWith("/")) {
        m_serverUrl.chop(1);
    }

    if (!m_manifest.isEmpty()) {
        m_manifest.clear();
        emit manifestChanged();
    }
    m_connecting = true;
    m_errorMessage.clear();
    if (m_needsAuthentication) {
        m_needsAuthentication = false;
        emit needsAuthenticationChanged();
    }
    emit isConnectingChanged();
    emit serverUrlChanged();
    emit errorMessageChanged();

    setCurrentOperation(tr("Connecting..."));

    QUrl parsedUrl(m_serverUrl);
    m_connectHost = parsedUrl.host();
    m_connectPort = static_cast<quint16>(
        parsedUrl.port(parsedUrl.scheme() == QLatin1String("https") ? 443 : 80));
    m_sessionToken = loadSessionToken(m_connectHost);
    m_manifestRetriesLeft = MANIFEST_MAX_RETRIES;
    // A stale flag makes tryNextProbeCandidate() early-return, hanging the
    // preflight (m_connecting stuck true) on a reconnect to a multi-homed peer.
    m_cancelled = false;

    // On a host multi-homed on the peer's subnet an unbound request can fail
    // with EHOSTUNREACH.
    startReachabilityPreflight();
}

void DataMigrationClient::fetchManifest()
{
    QUrl url(m_serverUrl + "/api/backup/manifest");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Decenza-Migration/1.0");
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onManifestReply);
}

// ============================================================================
// Interface-aware reachability preflight
// ============================================================================

QList<QHostAddress> DataMigrationClient::gatherSubnetCandidates(const QHostAddress& target,
                                                                quint16 port) const
{
    QList<QPair<QHostAddress, int>> localV4;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) ||
            !(flags & QNetworkInterface::IsRunning) ||
            (flags & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                localV4.append({entry.ip(), entry.prefixLength()});
            }
        }
    }

    // Connecting a UDP socket resolves the kernel's default source without sending
    // any traffic.
    QHostAddress preferred;
    QUdpSocket sourceProbe;
    sourceProbe.connectToHost(target, port ? port : quint16(9));
    if (sourceProbe.state() == QAbstractSocket::ConnectedState) {
        preferred = sourceProbe.localAddress();
    }
    sourceProbe.close();

    return orderedSubnetCandidates(target, localV4, preferred);
}

void DataMigrationClient::startReachabilityPreflight()
{
    const QHostAddress target(m_connectHost);

    // Only an IPv4 literal with two or more local addresses on its subnet is
    // ambiguous; everything else takes the direct path with no probe (an IPv4
    // literal still does a sub-millisecond local route lookup here).
    QList<QHostAddress> candidates;
    if (!target.isNull() && target.protocol() == QAbstractSocket::IPv4Protocol) {
        candidates = gatherSubnetCandidates(target, m_connectPort);
    }

    if (candidates.size() < 2) {
        fetchManifest();
        return;
    }

    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "multi-homed on target subnet, probing"
             << candidates.size() << "candidate interfaces for" << m_connectHost;
    m_probeCandidates = candidates;
    m_probeIndex = 0;
    tryNextProbeCandidate();
}

void DataMigrationClient::tryNextProbeCandidate()
{
    if (m_cancelled) {
        return;
    }
    if (m_probeIndex >= m_probeCandidates.size()) {
        finishProbe(false);
        return;
    }

    const QHostAddress source = m_probeCandidates.at(m_probeIndex);

    teardownProbeSocket();
    m_probeSocket = new QTcpSocket(this);

    if (!m_probeTimer) {
        m_probeTimer = new QTimer(this);
        m_probeTimer->setSingleShot(true);
        connect(m_probeTimer, &QTimer::timeout, this, &DataMigrationClient::onProbeFailed);
    }

    connect(m_probeSocket, &QTcpSocket::connected, this, &DataMigrationClient::onProbeSucceeded);
    connect(m_probeSocket, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) { onProbeFailed(); });

    if (!m_probeSocket->bind(source)) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "could not bind probe to" << source.toString()
                   << "-" << m_probeSocket->errorString();
        onProbeFailed();
        return;
    }

    m_probeSocket->connectToHost(m_connectHost, m_connectPort);
    m_probeTimer->start(PROBE_TIMEOUT_MS);
}

void DataMigrationClient::onProbeSucceeded()
{
    if (!m_probeSocket) {
        return;
    }
    if (m_probeTimer) {
        m_probeTimer->stop();
    }
    const QHostAddress via = m_probeSocket->localAddress();
    teardownProbeSocket();
    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "reachable via local source" << via.toString();
    finishProbe(true);
}

void DataMigrationClient::onProbeFailed()
{
    if (!m_probeSocket) {
        return;  // already torn down (e.g. connected and error both queued)
    }
    if (m_probeTimer) {
        m_probeTimer->stop();
    }
    const QHostAddress tried = m_probeIndex < m_probeCandidates.size()
                                   ? m_probeCandidates.at(m_probeIndex)
                                   : QHostAddress();
    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "candidate source" << tried.toString()
             << "cannot reach" << m_connectHost;
    teardownProbeSocket();
    m_probeIndex++;
    tryNextProbeCandidate();
}

void DataMigrationClient::teardownProbeSocket()
{
    if (m_probeSocket) {
        m_probeSocket->disconnect(this);
        m_probeSocket->abort();
        m_probeSocket->deleteLater();
        m_probeSocket = nullptr;
    }
}

void DataMigrationClient::finishProbe(bool reachable)
{
    m_probeCandidates.clear();
    m_probeIndex = 0;

    if (!reachable) {
        m_connecting = false;
        emit isConnectingChanged();
        setError(tr("Connection failed: device is not reachable on your local network"));
        setCurrentOperation(tr("Connection failed"));
        emit connectionFailed(m_errorMessage);
        return;
    }

    fetchManifest();
}

void DataMigrationClient::disconnect()
{
    if (m_fullRestoreInFlight) return;
    cancel();
    m_serverUrl.clear();
    m_manifest.clear();
    emit serverUrlChanged();
    emit manifestChanged();
}

void DataMigrationClient::onManifestReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError err = reply->error();

    // A cold neighbour on a multi-homed subnet can drop the first attempt. HTTP
    // status codes and parse errors mean the connection worked — never retried.
    if (statusCode != 401 && err != QNetworkReply::NoError &&
        isTransientNetworkError(err) && m_manifestRetriesLeft > 0) {
        m_manifestRetriesLeft--;
        const QString transientMsg = reply->errorString();
        reply->deleteLater();
        m_currentReply = nullptr;
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "transient manifest error (" << transientMsg
                 << ") — retrying," << m_manifestRetriesLeft << "left";
        fetchManifest();
        return;
    }

    m_connecting = false;
    emit isConnectingChanged();

    if (statusCode == 401) {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Server requires authentication (401)";
        reply->deleteLater();
        m_currentReply = nullptr;

        m_sessionToken.clear();
        QUrl parsedUrl(m_serverUrl);
        saveSessionToken(parsedUrl.host(), QString());

        m_needsAuthentication = true;
        emit needsAuthenticationChanged();
        setCurrentOperation(tr("Authentication required"));
        return;
    }

    if (err != QNetworkReply::NoError) {
        // The raw error string stays in the reachability case too: UnknownNetworkError
        // is a Qt grab-bag (EHOSTUNREACH lands here, but so do other transport faults).
        const QString msg = isTransientNetworkError(err)
            ? tr("Connection failed: device is not reachable on your local network (%1)")
                  .arg(reply->errorString())
            : tr("Connection failed: %1").arg(reply->errorString());
        setError(msg);
        emit connectionFailed(m_errorMessage);
        reply->deleteLater();
        m_currentReply = nullptr;
        return;
    }

    QByteArray data = reply->readAll();
    reply->deleteLater();
    m_currentReply = nullptr;

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        setError(tr("Invalid response from server"));
        emit connectionFailed(m_errorMessage);
        return;
    }

    // Dormant until the floor is next raised: any source that reports a schema
    // runs a build that already refuses data below today's floor. A source too
    // old to report one has its database checked first (startImport).
    const int sourceSchema = doc.object().value(QStringLiteral("shotSchemaVersion")).toInt();
    m_sourceSchemaReported = sourceSchema > 0;
    if (sourceSchema > 0 && sourceSchema < UpgradeFloor::kSchemaVersion) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "source shot schema" << sourceSchema
                 << "is below the upgrade floor" << UpgradeFloor::kSchemaVersion << "; transfer refused";
        setError(sourceTooOldError(m_translationManager));
        emit connectionFailed(m_errorMessage);
        return;
    }

    m_manifest = doc.object().toVariantMap();
    emit manifestChanged();

    setCurrentOperation(tr("Connected"));
    emit connected();

    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Connected to" << m_serverUrl
             << "- Device:" << m_manifest["deviceName"].toString()
             << "- Profiles:" << m_manifest["profileCount"].toInt()
             << "- Shots:" << m_manifest["shotCount"].toInt()
             << "- Media:" << m_manifest["mediaCount"].toInt();
}

void DataMigrationClient::authenticate(const QString& totpCode)
{
    if (m_serverUrl.isEmpty()) {
        return;
    }

    m_connecting = true;
    m_errorMessage.clear();
    emit isConnectingChanged();
    emit errorMessageChanged();
    setCurrentOperation(tr("Authenticating..."));

    QUrl url(m_serverUrl + "/api/auth/login");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, "Decenza-Migration/1.0");

    QJsonObject body;
    body["code"] = totpCode.trimmed();
    QByteArray postData = QJsonDocument(body).toJson(QJsonDocument::Compact);

    m_currentReply = m_networkManager->post(request, postData);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onAuthReply);
}

void DataMigrationClient::onAuthReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    m_connecting = false;
    emit isConnectingChanged();

    if (reply->error() != QNetworkReply::NoError) {
        QString errorMsg = tr("Connection failed: %1").arg(reply->errorString());
        reply->deleteLater();
        m_currentReply = nullptr;
        setError(errorMsg);
        emit authenticationFailed(errorMsg);
        return;
    }

    int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray data = reply->readAll();
    QString setCookie = QString::fromUtf8(reply->rawHeader("Set-Cookie"));
    reply->deleteLater();
    m_currentReply = nullptr;

    if (statusCode == 200) {
        QRegularExpression re("decenza_session=([^;]+)");
        QRegularExpressionMatch match = re.match(setCookie);
        if (match.hasMatch()) {
            m_sessionToken = match.captured(1);

            QUrl parsedUrl(m_serverUrl);
            saveSessionToken(parsedUrl.host(), m_sessionToken);

            DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Authenticated successfully, session cached";
        }

        m_needsAuthentication = false;
        emit needsAuthenticationChanged();
        emit authenticationSucceeded();

        connectToServer(m_serverUrl);
    } else {
        QJsonDocument doc = QJsonDocument::fromJson(data);
        QString errorMsg = tr("Authentication failed");
        if (doc.isObject() && doc.object().contains("error")) {
            errorMsg = doc.object()["error"].toString();
        }
        setError(errorMsg);
        emit authenticationFailed(errorMsg);
    }
}

void DataMigrationClient::startImport(const QStringList& types)
{
    if (isImporting() || m_serverUrl.isEmpty()) {
        return;
    }

    ++m_importGeneration;
    m_lastImportWasReplacement = false;
    m_importing = true;
    m_cancelled = false;
    m_settingsImported = 0;
    m_profilesImported = 0;
    m_shotsImported = 0;
    m_mediaImported = 0;
    m_aiConversationsImported = 0;
    setAiConversationNote(QString());
    // importDatabaseStatic may return before writing outResult, so it cannot be
    // relied on to overwrite this.
    m_shotImport = {};
    m_progress = 0.0;
    m_errorMessage.clear();

    emit isImportingChanged();
    emit progressChanged();
    emit errorMessageChanged();

    m_totalBytes = 0;
    if (types.contains("settings")) {
        m_totalBytes += m_manifest["settingsSize"].toLongLong();
    }
    if (types.contains("profiles")) {
        m_totalBytes += m_manifest["profilesSize"].toLongLong();
    }
    if (types.contains("shots")) {
        m_totalBytes += m_manifest["shotsSize"].toLongLong();
    }
    if (types.contains("media")) {
        m_totalBytes += m_manifest["mediaSize"].toLongLong();
    }
    if (types.contains("ai_conversations")) {
        m_totalBytes += m_manifest["aiConversationsSize"].toLongLong();
    }
    m_receivedBytes = 0;

    // An unreported source is checked by its database before anything else is
    // applied: by the shots step if queued, otherwise by a check-only step.
    m_importQueue = types;
    if (const qsizetype shots = m_importQueue.indexOf(QStringLiteral("shots")); shots > 0) {
        m_importQueue.move(shots, 0);
    } else if (shots < 0 && !m_sourceSchemaReported && !types.isEmpty()) {
        m_importQueue.prepend(QStringLiteral("schema_check"));
        m_totalBytes += m_manifest["shotsSize"].toLongLong();
    }

    startNextImport();
}

void DataMigrationClient::importAll(bool replace)
{
    if (replace) {
        if (isImporting() || m_serverUrl.isEmpty()) return;
        m_fullBackupDownload = std::make_shared<FullBackupDownload>();
        if (!m_fullBackupDownload->directory->isValid()) {
            m_fullBackupDownload.reset();
            setError(tr("The downloaded backup could not be saved."));
            emit importFailed(m_errorMessage);
            return;
        }
        ++m_importGeneration;
        m_lastImportWasReplacement = true;
        m_cancelled = false;
        m_importing = true;
        m_errorMessage.clear();
        m_totalBytes = 0;
        m_receivedBytes = 0;
        setAiConversationNote(QString());
        setProgress(0.0);
        setCurrentOperation(tr("Downloading backup for replacement..."));
        emit errorMessageChanged();
        emit isImportingChanged();
        QNetworkRequest request{QUrl(m_serverUrl + "/api/backup/full")};
        addSessionCookie(request);
        m_currentReply = m_networkManager->get(request);
        m_currentReply->setReadBufferSize(64 * 1024);
        setupSslHandling(m_currentReply);
        connect(m_currentReply, &QNetworkReply::readyRead, this, &DataMigrationClient::pumpFullBackupDownload);
        connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onFullBackupReply);
        connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
        return;
    }
    QStringList types;
    if (m_manifest["hasSettings"].toBool()) {
        types << "settings";
    }
    if (m_manifest["profileCount"].toInt() > 0) {
        types << "profiles";
    }
    if (m_manifest["shotCount"].toInt() > 0 || m_manifest["recipeCount"].toInt() > 0
        || m_manifest["bagCount"].toInt() > 0 || m_manifest["equipmentCount"].toInt() > 0) {
        types << "shots";
    }
    if (m_manifest["mediaCount"].toInt() > 0) {
        types << "media";
    }
    if (m_manifest["aiConversationCount"].toInt() > 0) {
        types << "ai_conversations";
    }

    startImport(types);
}

void DataMigrationClient::onFullBackupReply()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply || reply != m_currentReply || m_cancelled) return;
    pumpFullBackupDownload();
}

void DataMigrationClient::pumpFullBackupDownload()
{
    const auto download = m_fullBackupDownload;
    QNetworkReply* reply = m_currentReply;
    if (!download || !reply || download->writing || m_cancelled) return;
    const QString path = download->directory->filePath(QStringLiteral("transfer.dcbackup"));
    const QByteArray chunk = download->failed ? QByteArray{} : reply->read(64 * 1024);
    if (!chunk.isEmpty()) {
        download->writing = true;
        const quint64 generation = m_importGeneration;
        const QPointer<DataMigrationClient> guard(this);
        QCoreApplication* const application = QCoreApplication::instance();
        if (!application) return;
        QThreadPool::globalInstance()->start(QRunnable::create([guard, application, download, path, chunk, generation] {
            QFile file(path);
            const bool saved = file.open(QIODevice::WriteOnly | QIODevice::Append)
                && file.write(chunk) == chunk.size() && file.flush();
            file.close();
            QMetaObject::invokeMethod(application, [guard, download, saved, generation] {
                if (!guard || guard->m_cancelled || guard->m_importGeneration != generation
                    || guard->m_fullBackupDownload != download) return;
                download->writing = false;
                download->failed = !saved;
                guard->pumpFullBackupDownload();
            }, Qt::QueuedConnection);
        }));
        return;
    }
    if (!reply->isFinished() && !download->failed) return;
    const bool failed = download->failed || reply->error() != QNetworkReply::NoError || !m_fullRestore;
    m_currentReply = nullptr;
    reply->deleteLater();
    m_fullBackupDownload.reset();
    if (failed) {
        m_importing = false;
        setError(tr("The backup could not be fetched or restored. Your existing data was not changed."));
        emit isImportingChanged();
        emit importFailed(m_errorMessage);
        return;
    }
    const auto directory = download->directory;
    const QPointer<DataMigrationClient> guard(this);
    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_fullRestoreInFlight = true;
    setCurrentOperation(tr("Restoring backup..."));
    emit isImportingChanged();
    const auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = QObject::connect(m_fullRestore.data(), &FullBackupRestore::finished, this,
        [guard, requestId, connection](const QString& id, bool success, const QVariantMap& result,
                                       const QString& reason, int) {
        if (id != requestId) return;
        QObject::disconnect(*connection);
        if (!guard) return;
        auto* client = guard.data();
        client->m_fullRestoreInFlight = false;
        client->m_importing = false;
        client->setAiConversationNote(result.value(QStringLiteral("aiConversationsNote")).toString());
        if (success)
            client->setProgress(1.0);
        else
            client->setError(result.value(QStringLiteral("error"), reason).toString());
        emit client->isImportingChanged();
        if (!success) emit client->importFailed(client->m_errorMessage);
        else emit client->importComplete(result.value(QStringLiteral("settings")).toBool() ? 1 : 0,
            result.value(QStringLiteral("profilesImported")).toInt(),
            result.value(QStringLiteral("shotsImported")).toBool() ? 1 : 0,
            result.value(QStringLiteral("mediaImported")).toInt(),
            result.value(QStringLiteral("aiConversationsImported")).toInt());
    });
    FullBackupRestore::Options options;
    options.merge = false;
    options.preserveFlowCalibration = true;
    if (!m_fullRestore->restoreFile(requestId, path, options, directory)) {
        QObject::disconnect(*connection);
        m_fullRestoreInFlight = false;
        m_importing = false;
        setError(tr("The backup could not be restored while another operation is active."));
        emit isImportingChanged();
        emit importFailed(m_errorMessage);
    }
}

void DataMigrationClient::importOnlySettings()
{
    if (m_manifest["hasSettings"].toBool()) {
        startImport(QStringList{"settings"});
    }
}

void DataMigrationClient::importOnlyProfiles()
{
    if (m_manifest["profileCount"].toInt() > 0) {
        startImport(QStringList{"profiles"});
    }
}

void DataMigrationClient::importOnlyShots()
{
    if (m_manifest["shotCount"].toInt() > 0 || m_manifest["recipeCount"].toInt() > 0
        || m_manifest["bagCount"].toInt() > 0 || m_manifest["equipmentCount"].toInt() > 0) {
        startImport(QStringList{"shots"});
    }
}

void DataMigrationClient::importOnlyMedia()
{
    if (m_manifest["mediaCount"].toInt() > 0) {
        startImport(QStringList{"media"});
    }
}

void DataMigrationClient::importOnlyAIConversations()
{
    if (m_manifest["aiConversationCount"].toInt() > 0) {
        startImport(QStringList{"ai_conversations"});
    }
}

void DataMigrationClient::doImportAIConversations()
{
    setCurrentOperation(tr("Importing AI conversations..."));

    QUrl url(m_serverUrl + "/api/backup/ai-conversations");
    QNetworkRequest request(url);

    m_currentReply = m_networkManager->get(request);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onAIConversationsReply);
    connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
}

void DataMigrationClient::onAIConversationsReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        // Reported, not just logged: without this the run ends `clean` and the
        // dialog prints a green "Import complete" for a transfer that failed.
        setErrorIfFirst(tr("The AI conversations could not be fetched from the other device."));
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to import AI conversations:" << reply->errorString();
    } else {
        QByteArray data = reply->readAll();
        m_receivedBytes += data.size();

        QJsonDocument doc = QJsonDocument::fromJson(data);
        if (!doc.isArray()) {
            setErrorIfFirst(tr("The other device did not return a usable list of "
                               "AI conversations."));
            DIAG_WARN(STORAGE, "DataMigrationClient") << "AI conversations payload was not a JSON array ("
                       << data.size() << "bytes )";
        }
        if (doc.isArray()) {
            AppSettings settings;

            // A REFUSAL must NOT import. The guards fire on a transient condition,
            // so the user's next move is to retry — and importing now with every
            // id cleared makes that retry useless: the keys would already exist
            // and be skipped as duplicates.
            if (m_shotImport.refused()) {
                // SAID, or the retry that recovers both looks optional.
                setAiConversationNote(
                    AIConversation::importHeldBackNote(doc.array().size(), m_translationManager));
                DIAG_WARN(STORAGE, "DataMigrationClient") << "shot import was refused, so AI conversations"
                           << "were NOT imported — retry the migration rather than lose their"
                           << "shot links";
            } else {
                // No map clears every turn's shotId: the ids name the source
                // device's database. Equipment packages arrive with the shots, so
                // a conversations-only migration carries only unpackaged threads.
                const AIConversation::ImportTally tally =
                    AIConversation::importConversationsStatic(settings, doc.array(),
                                                              m_shotImport.idMapOrNull(),
                                                              m_shotImport.equipmentIdMapOrNull());
                m_aiConversationsImported += tally.conversationsImported;
                setAiConversationNote(AIConversation::importRefusalNote(tally, m_translationManager));

                if (tally.conversationsImported > 0 && m_aiManager)
                    m_aiManager->reloadConversations();

                DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Imported" << m_aiConversationsImported
                         << "AI conversations;" << tally.turnsRemapped
                         << "shot reference(s) remapped," << tally.turnsCleared << "cleared";
            }
        }
    }

    reply->deleteLater();
    m_currentReply = nullptr;
    startNextImport();
}

void DataMigrationClient::startNextImport()
{
    if (m_cancelled) {
        m_importing = false;
        emit isImportingChanged();
        return;
    }

    if (m_importQueue.isEmpty()) {
        // "Complete" only when nothing failed, or the user reads "Shots were not
        // imported" in red directly above a green "Import complete".
        m_importing = false;
        setProgress(1.0);
        const bool clean = m_errorMessage.isEmpty();
        setCurrentOperation(clean ? tr("Import complete")
                                  : tr("Import finished with errors"));
        emit isImportingChanged();
        if (clean) {
            emit importComplete(m_settingsImported, m_profilesImported, m_shotsImported,
                                m_mediaImported, m_aiConversationsImported);
        } else {
            DIAG_WARN(STORAGE, "DataMigrationClient") << "import finished with errors -" << m_errorMessage;
            emit importFailed(m_errorMessage);
        }
        return;
    }

    QString next = m_importQueue.takeFirst();

    if (next == "settings") {
        doImportSettings();
    } else if (next == "profiles") {
        doImportProfiles();
    } else if (next == "shots") {
        doImportShots();
    } else if (next == "schema_check") {
        doCheckSourceSchema();
    } else if (next == "media") {
        doImportMedia();
    } else if (next == "ai_conversations") {
        doImportAIConversations();
    }
}

void DataMigrationClient::doImportSettings()
{
    setCurrentOperation(tr("Importing settings..."));

    QUrl url(m_serverUrl + "/api/backup/settings");
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onSettingsReply);
    connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
}

void DataMigrationClient::onSettingsReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to import settings:" << reply->errorString();
        setErrorIfFirst(tr("The settings could not be fetched from the other device."));
    } else {
        QByteArray data = reply->readAll();
        m_receivedBytes += data.size();

        QJsonDocument doc = QJsonDocument::fromJson(data);
        if (doc.isObject() && m_settings) {
            // The endpoint forces includeSensitive=false, so credentials must be
            // re-entered on this device. Flow calibration is machine-specific;
            // mqttPassword is re-excluded defensively.
            if (SettingsSerializer::importFromJson(m_settings, doc.object(), {"flowCalibration", "mqttPassword"})) {
                m_settingsImported = 1;
                DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Settings imported successfully";
            } else {
                DIAG_WARN(STORAGE, "DataMigrationClient") << "Settings import returned failure";
                setErrorIfFirst(tr("The settings could not be applied."));
            }
        } else {
            setErrorIfFirst(doc.isObject() ? tr("The settings store is unavailable.")
                                          : tr("The other device did not return usable settings."));
        }
    }

    reply->deleteLater();
    m_currentReply = nullptr;
    // Advances the queue itself when done.
    doImportExtraSettings();
}

void DataMigrationClient::doImportExtraSettings()
{
    QUrl url(m_serverUrl + "/api/backup/extra-settings");
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onExtraSettingsReply);
}

void DataMigrationClient::onExtraSettingsReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;
    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "extra-settings not available:" << reply->errorString();
        reply->deleteLater();
        m_currentReply = nullptr;
        startNextImport();
        return;
    }
    const QByteArray data = reply->readAll();
    m_receivedBytes += data.size();
    reply->deleteLater();
    m_currentReply = nullptr;
    const QPointer<TranslationManager> manager(m_translationManager);
    const bool hasManager = !manager.isNull();
    const auto snapshot = hasManager ? manager->captureFileSnapshot() : TranslationManager::FileSnapshot{};
    const auto directory = std::make_shared<QTemporaryDir>();
    const quint64 generation = m_importGeneration;
    const QPointer<DataMigrationClient> guard(this);
    QCoreApplication* const application = QCoreApplication::instance();
    if (!directory->isValid() || !application) {
        setErrorIfFirst(tr("The language customizations could not be prepared."));
        startNextImport();
        return;
    }
    QThreadPool::globalInstance()->start(QRunnable::create(
        [guard, manager, hasManager, application, directory, data, snapshot, generation] {
        const QJsonDocument document = data.size() <= 16 * 1024 * 1024
            ? QJsonDocument::fromJson(data) : QJsonDocument();
        const QJsonObject extra = document.object();
        const bool hasLanguage = extra.contains(QStringLiteral("languageTranslation"));
        bool valid = document.isObject() && !extra.value(QStringLiteral("languageTranslationError")).toBool();
        QStringList overrides;
        TranslationManager::PreparedImport prepared;
        if (hasLanguage) {
            const QJsonObject language = extra.value(QStringLiteral("languageTranslation")).toObject();
            valid = valid && hasManager && !language.isEmpty()
                && TranslationManager::readBackupOverrides(language, extra.value(QStringLiteral("languageOverrides")), &overrides);
            const QByteArray payload = QJsonDocument(language).toJson(QJsonDocument::Compact);
            const QString path = directory->filePath(QStringLiteral("language.json"));
            QFile file(path);
            if (valid && file.open(QIODevice::WriteOnly) && file.write(payload) == payload.size() && file.flush()) {
                file.close();
                prepared = TranslationManager::prepareTranslationImport(snapshot, path,
                    extra.value(QStringLiteral("language")).toString());
                valid = prepared.reason.isEmpty();
            } else {
                valid = false;
            }
        }
        QMetaObject::invokeMethod(application, [guard, manager, directory, generation, extra, hasLanguage, valid, prepared, overrides] {
            Q_UNUSED(directory)
            if (!guard || guard->m_cancelled || guard->m_importGeneration != generation) return;
            if (!valid) {
                guard->setErrorIfFirst(guard->tr("The other device returned invalid language customizations."));
            } else if (hasLanguage && manager && manager->isAutoTranslating()) {
                guard->setErrorIfFirst(guard->tr("Language customizations cannot be imported while AI translation is running."));
            } else {
                AppSettings settings;
                const QJsonObject sm = extra.value(QStringLiteral("shotMap")).toObject();
                if (!sm.isEmpty()) {
                    settings.setValue("shotMap/manualCity", sm["manualCity"].toString());
                    settings.setValue("shotMap/manualLat", sm["manualLat"].toDouble());
                    settings.setValue("shotMap/manualLon", sm["manualLon"].toDouble());
                    settings.setValue("shotMap/manualCountryCode", sm["manualCountryCode"].toString());
                    settings.setValue("shotMap/manualGeocoded", sm["manualGeocoded"].toBool());
                }
                const QJsonObject accessibility = extra.value(QStringLiteral("accessibility")).toObject();
                const QStringList fields{QStringLiteral("enabled"), QStringLiteral("ttsEnabled"),
                    QStringLiteral("tickEnabled"), QStringLiteral("tickSoundIndex"), QStringLiteral("tickVolume"),
                    QStringLiteral("extractionAnnouncementsEnabled"), QStringLiteral("extractionAnnouncementInterval"),
                    QStringLiteral("extractionAnnouncementMode")};
                for (const QString& field : fields)
                    if (accessibility.contains(field))
                        settings.setValue(QStringLiteral("accessibility/") + field, accessibility.value(field).toVariant());
                if (extra.contains(QStringLiteral("language")))
                    settings.setValue(QStringLiteral("localization/language"), extra.value(QStringLiteral("language")).toString());
                if (hasLanguage) {
                    const bool imported = manager && manager->commitTranslationImport(prepared)
                        .value(QStringLiteral("success")).toBool();
                    if (imported && manager) manager->setCurrentLanguage(prepared.language);
                    if (!imported || !manager || manager->currentLanguage() != prepared.language
                        || !manager->applyTransferredOverrides(overrides))
                        guard->setErrorIfFirst(guard->tr("The language customizations could not be imported."));
                }
            }
            guard->startNextImport();
        }, Qt::QueuedConnection);
    }));
}

void DataMigrationClient::doImportProfiles()
{
    setCurrentOperation(tr("Fetching profile list..."));

    QUrl url(m_serverUrl + "/api/backup/profiles");
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onProfileListReply);
}

void DataMigrationClient::onProfileListReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to fetch profile list:" << reply->errorString();
        setErrorIfFirst(tr("The profiles could not be fetched from the other device."));
        reply->deleteLater();
        m_currentReply = nullptr;
        startNextImport();
        return;
    }

    QByteArray data = reply->readAll();
    reply->deleteLater();
    m_currentReply = nullptr;

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isArray()) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Invalid profile list response";
        setErrorIfFirst(tr("The other device did not return a usable profile list."));
        startNextImport();
        return;
    }

    m_pendingProfiles.clear();
    QJsonArray profiles = doc.array();
    for (const QJsonValue& val : profiles) {
        QJsonObject obj = val.toObject();
        ProfileDownload pd;
        pd.category = obj["category"].toString();
        pd.filename = obj["filename"].toString();
        pd.size = obj["size"].toInt();
        m_pendingProfiles.append(pd);
    }

    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Found" << m_pendingProfiles.size() << "profiles to download";
    downloadNextProfile();
}

void DataMigrationClient::downloadNextProfile()
{
    if (m_cancelled) {
        m_pendingProfiles.clear();
        startNextImport();
        return;
    }

    if (m_pendingProfiles.isEmpty()) {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Imported" << m_profilesImported << "profiles";
        startNextImport();
        return;
    }

    ProfileDownload pd = m_pendingProfiles.takeFirst();
    setCurrentOperation(tr("Importing profile: %1").arg(pd.filename));

    QString encodedFilename = QUrl::toPercentEncoding(pd.filename);
    QUrl url(m_serverUrl + "/api/backup/profile/" + pd.category + "/" + encodedFilename);
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    m_currentReply->setProperty("category", pd.category);
    m_currentReply->setProperty("filename", pd.filename);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onProfileFileReply);
    connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
}

void DataMigrationClient::onProfileFileReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    QString category = reply->property("category").toString();
    QString filename = reply->property("filename").toString();

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to download profile" << filename << ":" << reply->errorString();
        setErrorIfFirst(tr("A profile could not be fetched from the other device."));
    } else if (m_profileStorage) {
        QByteArray content = reply->readAll();
        m_receivedBytes += content.size();

        // The category says where it came FROM, not where to save.
        Q_UNUSED(category)
        QString basePath = m_profileStorage->externalProfilesPath();
        if (basePath.isEmpty()) {
            basePath = m_profileStorage->fallbackPath();
        }

        QDir().mkpath(basePath);
        QString targetPath = basePath + "/" + filename;

        // Loading strips the "*" prefix.
        Profile incomingProfile = Profile::loadFromJsonString(QString::fromUtf8(content));

        if (!incomingProfile.isValid()) {
            DIAG_WARN(STORAGE, "DataMigrationClient") << "Invalid profile, skipping:" << filename;
            setErrorIfFirst(tr("A profile from the other device is invalid."));
            reply->deleteLater();
            m_currentReply = nullptr;
            downloadNextProfile();
            return;
        }

        bool shouldSkip = false;
        QString builtinPath = QStringLiteral(":/profiles/") + filename;
        if (QFile::exists(builtinPath)) {
            Profile builtIn = Profile::loadFromFile(builtinPath);
            if (builtIn.isValid() && ProfileSaveHelper::compareProfiles(incomingProfile, builtIn)) {
                DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Skipping profile identical to built-in:" << filename;
                shouldSkip = true;
            }
        }

        if (!shouldSkip && QFile::exists(targetPath)) {
            Profile existingProfile = Profile::loadFromFile(targetPath);

            if (existingProfile.isValid() &&
                ProfileSaveHelper::compareProfiles(existingProfile, incomingProfile)) {
                DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Skipping duplicate profile:" << filename;
                shouldSkip = true;
            }

            if (!shouldSkip) {
                QString baseName = QFileInfo(targetPath).completeBaseName();
                QString suffix = QFileInfo(targetPath).suffix();
                int counter = 1;
                do {
                    targetPath = QString("%1/%2_imported%3.%4")
                        .arg(basePath, baseName)
                        .arg(counter > 1 ? QString::number(counter) : "")
                        .arg(suffix);
                    counter++;
                } while (QFile::exists(targetPath));
            }
        }

        if (!shouldSkip) {
            // A profile that failed to parse is default-constructed (zero frames),
            // and a `"steps": []` file is rejected by stricter readers.
            if (!incomingProfile.isValid()) {
                DIAG_WARN(STORAGE, "DataMigrationClient") << "Refusing to import invalid profile"
                           << incomingProfile.title() << "->" << targetPath
                           << "- no frames; source is malformed or unsupported";
                reply->deleteLater();
                m_currentReply = nullptr;
                downloadNextProfile();
                return;
            }
            if (incomingProfile.saveToFile(targetPath)) {
                m_profilesImported++;
                DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Imported profile:" << incomingProfile.title();
            } else {
                DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to save profile:" << targetPath;
                setErrorIfFirst(tr("A profile could not be saved."));
            }
        }
    }

    if (reply->error() == QNetworkReply::NoError && !m_profileStorage)
        setErrorIfFirst(tr("The profile store is unavailable."));
    reply->deleteLater();
    m_currentReply = nullptr;
    downloadNextProfile();
}

void DataMigrationClient::doImportShots()
{
    setCurrentOperation(tr("Importing shot history..."));

    QUrl url(m_serverUrl + "/api/backup/shots");
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onShotsReply);
    connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
}

void DataMigrationClient::onShotsReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    // A source that did not report its schema was never confirmed at the floor
    // unless its database imports, so nothing else from it may follow a failure.
    const auto failShotsStep = [this](const QString& message) {
        setErrorIfFirst(message);
        if (!m_sourceSchemaReported)
            m_importQueue.clear();
        startNextImport();
    };

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to import shots:" << reply->errorString();
        reply->deleteLater();
        m_currentReply = nullptr;
        failShotsStep(tr("The shot history could not be fetched from the other device."));
        return;
    }

    if (!m_shotHistory) {
        reply->deleteLater();
        m_currentReply = nullptr;
        failShotsStep(tr("The shot history store is unavailable."));
        return;
    }

    QByteArray dbData = reply->readAll();
    m_receivedBytes += dbData.size();

    reply->deleteLater();
    m_currentReply = nullptr;

    auto directory = std::make_shared<QTemporaryDir>();
    QObject* context = QCoreApplication::instance();
    if (!directory->isValid() || !context) {
        failShotsStep(tr("The shot history download could not be saved."));
        return;
    }
    const QString tempDbPath = directory->filePath(QStringLiteral("shots.db"));
    const QString destDbPath = m_shotHistory->databasePath();
    const int beforeCount = m_shotHistory->totalShots();
    const quint64 generation = m_importGeneration;
    const QPointer<DataMigrationClient> guard(this);
    m_shotImportInFlight = true;
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_shotImportCancelled = cancelled;
    // The global pool is joined during application destruction (Qt 6.12,
    // qtbase/src/corelib/kernel/qcoreapplication.cpp:959-968). Workers only
    // capture values; the weak client is inspected on the application thread.
    QThreadPool::globalInstance()->start(QRunnable::create(
        [guard, context, directory, dbData, destDbPath, tempDbPath, beforeCount, generation, cancelled] {
        ShotHistoryStorage::ImportResult shotImport;
        bool saved = false;
        if (!cancelled->load(std::memory_order_relaxed)) {
            QFile file(tempDbPath);
            saved = file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
                && file.write(dbData) == dbData.size() && file.flush();
        }
        const bool success = saved && !cancelled->load(std::memory_order_relaxed)
            && ShotHistoryStorage::importDatabaseStatic(
            destDbPath, tempDbPath, true, &shotImport);
        const int afterCount = success ? ShotHistoryStorage::getShotCountStatic(destDbPath) : 0;
        QMetaObject::invokeMethod(context,
            [guard, directory, saved, success, beforeCount, afterCount, generation, shotImport] {
            Q_UNUSED(directory)
            if (!guard) return;
            auto* self = guard.data();
            self->m_shotImportInFlight = false;
            self->m_shotImportCancelled.reset();
            // Cancel cannot undo a started DB transaction, so refresh what landed
            // before the stale-run check below.
            if (success && self->m_shotHistory) {
                self->m_shotHistory->refreshTotalShots();
                emit self->m_shotHistory->importedDatabaseChanged();
            }
            emit self->isImportingChanged();
            if (self->m_importGeneration != generation || self->m_cancelled) return;
            self->m_shotImport = shotImport;
            // As failShotsStep.
            if (!success && (shotImport.sourceTooOld || !self->m_sourceSchemaReported))
                self->m_importQueue.clear();
            if (!saved) {
                self->setErrorIfFirst(self->tr("The shot history download could not be saved."));
            } else if (!success) {
                if (shotImport.sourceTooOld) {
                    self->setErrorIfFirst(sourceTooOldError(self->m_translationManager));
                } else if (!shotImport.integrityFailure.isEmpty())
                    self->setErrorIfFirst(self->tr("Shots were not imported: %1").arg(shotImport.integrityFailure));
                else
                    self->setErrorIfFirst(self->tr("Shots could not be imported. Your existing shots were not changed."));
            } else {
                self->m_shotsImported = afterCount > beforeCount ? afterCount - beforeCount : 0;
            }
            self->startNextImport();
        }, Qt::QueuedConnection);
    }));
}

void DataMigrationClient::doCheckSourceSchema()
{
    setCurrentOperation(tr("Checking the other device's data..."));
    QNetworkRequest request(QUrl(m_serverUrl + "/api/backup/shots"));
    addSessionCookie(request);
    QNetworkReply* reply = m_networkManager->get(request);
    m_currentReply = reply;
    setupSslHandling(reply);
    connect(reply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (m_cancelled || reply != m_currentReply) return;
        m_currentReply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            DIAG_WARN(STORAGE, "DataMigrationClient") << "source database check download failed:" << reply->errorString();
            refuseUncheckedSource(false);
            return;
        }
        const QByteArray dbData = reply->readAll();
        m_receivedBytes += dbData.size();
        auto directory = std::make_shared<QTemporaryDir>();
        const quint64 generation = m_importGeneration;
        const QPointer<DataMigrationClient> guard(this);
        QObject* context = QCoreApplication::instance();
        QThreadPool::globalInstance()->start(QRunnable::create([guard, context, directory, dbData, generation] {
            using Probe = ShotHistoryStorage::UpgradeFloorProbe;
            Probe probe = Probe::Unknown;
            const QString path = directory->filePath(QStringLiteral("shots.db"));
            QFile file(path);
            if (directory->isValid() && file.open(QIODevice::WriteOnly | QIODevice::NewOnly)
                && file.write(dbData) == dbData.size() && file.flush()) {
                file.close();
                probe = ShotHistoryStorage::probeUpgradeFloor(path);
            }
            QMetaObject::invokeMethod(context, [guard, directory, generation, probe] {
                Q_UNUSED(directory)
                if (!guard || guard->m_importGeneration != generation || guard->m_cancelled) return;
                if (probe == Probe::Supported)
                    guard->startNextImport();
                else
                    guard->refuseUncheckedSource(probe == Probe::BelowFloor);
            }, Qt::QueuedConnection);
        }));
    });
}

void DataMigrationClient::refuseUncheckedSource(bool belowFloor)
{
    if (belowFloor) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "source is below the upgrade floor"
                                                  << UpgradeFloor::kSchemaVersion << "- nothing imported";
        setErrorIfFirst(sourceTooOldError(m_translationManager));
    } else {
        setErrorIfFirst(tr("The other device's data could not be checked, so nothing was imported."));
    }
    m_importQueue.clear();
    startNextImport();
}

void DataMigrationClient::doImportMedia()
{
    setCurrentOperation(tr("Fetching media list..."));

    QUrl url(m_serverUrl + "/api/backup/media");
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onMediaListReply);
}

void DataMigrationClient::onMediaListReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to fetch media list:" << reply->errorString();
        setErrorIfFirst(tr("The media list could not be fetched from the other device."));
        reply->deleteLater();
        m_currentReply = nullptr;
        startNextImport();
        return;
    }

    QByteArray data = reply->readAll();
    reply->deleteLater();
    m_currentReply = nullptr;

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isArray()) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Invalid media list response";
        setErrorIfFirst(tr("The other device did not return a usable media list."));
        startNextImport();
        return;
    }

    m_pendingMedia.clear();
    QJsonArray mediaFiles = doc.array();
    for (const QJsonValue& val : mediaFiles) {
        QJsonObject obj = val.toObject();
        MediaDownload md;
        md.filename = obj["filename"].toString();
        md.size = obj["size"].toInt();
        m_pendingMedia.append(md);
    }

    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Found" << m_pendingMedia.size() << "media files to download";
    downloadNextMedia();
}

void DataMigrationClient::downloadNextMedia()
{
    if (m_cancelled) {
        m_pendingMedia.clear();
        startNextImport();
        return;
    }

    if (m_pendingMedia.isEmpty()) {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Imported" << m_mediaImported << "media files";
        startNextImport();
        return;
    }

    MediaDownload md = m_pendingMedia.takeFirst();
    setCurrentOperation(tr("Importing media: %1").arg(md.filename));

    QString encodedFilename = QUrl::toPercentEncoding(md.filename);
    QUrl url(m_serverUrl + "/api/backup/media/" + encodedFilename);
    QNetworkRequest request(url);
    addSessionCookie(request);

    m_currentReply = m_networkManager->get(request);
    setupSslHandling(m_currentReply);
    m_currentReply->setProperty("filename", md.filename);
    connect(m_currentReply, &QNetworkReply::finished, this, &DataMigrationClient::onMediaFileReply);
    connect(m_currentReply, &QNetworkReply::downloadProgress, this, &DataMigrationClient::onDownloadProgress);
}

void DataMigrationClient::onMediaFileReply()
{
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) return;

    if (m_cancelled || reply != m_currentReply) {
        reply->deleteLater();
        return;
    }

    QString filename = reply->property("filename").toString();

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to download media" << filename << ":" << reply->errorString();
        setErrorIfFirst(tr("A media file could not be fetched from the other device."));
    } else if (m_screensaver) {
        QByteArray content = reply->readAll();
        m_receivedBytes += content.size();

        delete m_tempDir;
        m_tempDir = new QTemporaryDir();
        QString tempPath = m_tempDir->path() + "/" + filename;

        QFile outFile(tempPath);
        if (outFile.open(QIODevice::WriteOnly)) {
            const bool written = outFile.write(content) == content.size() && outFile.flush();
            outFile.close();

            if (!written) {
                setErrorIfFirst(tr("A media file could not be saved."));
            } else if (!m_screensaver->hasPersonalMediaWithName(filename)) {
                if (m_screensaver->addPersonalMedia(tempPath, filename)) m_mediaImported++;
                else setErrorIfFirst(tr("A media file could not be saved."));
            }
        } else {
            setErrorIfFirst(tr("A media file could not be saved."));
        }
    } else {
        setErrorIfFirst(tr("The media store is unavailable."));
    }

    reply->deleteLater();
    m_currentReply = nullptr;
    downloadNextMedia();
}

void DataMigrationClient::cancel()
{
    if (m_fullRestoreInFlight) return;
    ++m_importGeneration;
    m_cancelled = true;
    if (m_shotImportCancelled)
        m_shotImportCancelled->store(true, std::memory_order_relaxed);

    if (m_probeTimer) {
        m_probeTimer->stop();
    }
    teardownProbeSocket();
    m_probeCandidates.clear();
    m_probeIndex = 0;

    if (m_currentReply) {
        // Clear the member FIRST so queued handlers see reply != m_currentReply.
        QNetworkReply* reply = m_currentReply;
        m_currentReply = nullptr;

        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_fullBackupDownload.reset();

    if (m_connecting) {
        m_connecting = false;
        emit isConnectingChanged();
    }

    if (m_importing) {
        m_importing = false;
        emit isImportingChanged();
    }

    m_importQueue.clear();
    m_pendingProfiles.clear();
    m_pendingMedia.clear();
    setCurrentOperation(tr("Cancelled"));
}

void DataMigrationClient::onDownloadProgress(qint64 received, qint64 total)
{
    Q_UNUSED(total)

    if (m_totalBytes > 0) {
        double progress = static_cast<double>(m_receivedBytes + received) / m_totalBytes;
        setProgress(qMin(progress, 0.99));
    }
}

void DataMigrationClient::setProgress(double progress)
{
    if (qAbs(m_progress - progress) > 0.001) {
        m_progress = progress;
        emit progressChanged();
    }
}

void DataMigrationClient::setCurrentOperation(const QString& operation)
{
    if (m_currentOperation != operation) {
        m_currentOperation = operation;
        emit currentOperationChanged();
    }
}

void DataMigrationClient::setAiConversationNote(const QString& note)
{
    if (m_aiConversationNote == note) return;
    m_aiConversationNote = note;
    emit aiConversationNoteChanged();
}

void DataMigrationClient::setError(const QString& error)
{
    m_errorMessage = error;
    emit errorMessageChanged();
    DIAG_WARN(STORAGE, "DataMigrationClient") << error;
}

void DataMigrationClient::setErrorIfFirst(const QString& error)
{
    // ai_conversations runs last, so a late, minor failure would otherwise hide an
    // early, serious one (a refused shot history behind "the conversations list
    // was not usable").
    if (!m_errorMessage.isEmpty()) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "additional failure (not shown, an earlier one "
                      "is already displayed) -" << error;
        return;
    }
    setError(error);
}

// ============================================================================
// Device Discovery
// ============================================================================

void DataMigrationClient::startDiscovery()
{
    if (m_searching) {
        return;
    }
    LocalNetworkAccess::request(LocalNetworkAccess::Feature::DeviceMigration);

    m_searching = true;
    m_discoveredDevices.clear();
    emit isSearchingChanged();
    emit discoveredDevicesChanged();

    setCurrentOperation(tr("Searching for devices..."));

    if (m_discoverySocket) {
        m_discoverySocket->close();
        delete m_discoverySocket;
    }
    m_discoverySocket = new QUdpSocket(this);

    if (!m_discoverySocket->bind(QHostAddress::Any, 0)) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to bind discovery socket:" << m_discoverySocket->errorString();
        stopDiscovery();
        return;
    }

    connect(m_discoverySocket, &QUdpSocket::readyRead, this, &DataMigrationClient::onDiscoveryDatagram);

    m_discoveryRetransmitIndex = 0;
    sendDiscoveryBroadcasts();
    m_discoveryRetransmitIndex = 1;

    if (!m_discoveryRetransmitTimer) {
        m_discoveryRetransmitTimer = new QTimer(this);
        m_discoveryRetransmitTimer->setSingleShot(true);
        connect(m_discoveryRetransmitTimer, &QTimer::timeout, this, &DataMigrationClient::onDiscoveryRetransmit);
    }
    constexpr int retransmitCount = sizeof(DISCOVERY_RETRANSMIT_SCHEDULE_MS) / sizeof(DISCOVERY_RETRANSMIT_SCHEDULE_MS[0]);
    if (m_discoveryRetransmitIndex < retransmitCount) {
        m_discoveryRetransmitTimer->start(DISCOVERY_RETRANSMIT_SCHEDULE_MS[m_discoveryRetransmitIndex]);
    }

    if (!m_discoveryTimer) {
        m_discoveryTimer = new QTimer(this);
        m_discoveryTimer->setSingleShot(true);
        connect(m_discoveryTimer, &QTimer::timeout, this, &DataMigrationClient::onDiscoveryTimeout);
    }
    m_discoveryTimer->start(DISCOVERY_TIMEOUT_MS);
}

void DataMigrationClient::sendDiscoveryBroadcasts()
{
    if (!m_discoverySocket) {
        return;
    }

    QByteArray discoveryMessage = "DECENZA_DISCOVER";
    const int burst = m_discoveryRetransmitIndex;

    qint64 sent = m_discoverySocket->writeDatagram(discoveryMessage, QHostAddress::Broadcast, DISCOVERY_PORT);
    if (sent == -1) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to send broadcast (burst" << burst << "):" << m_discoverySocket->errorString();
        DIAG_WARN(STORAGE, "DataMigrationClient") << "This may be due to firewall, network configuration, or missing permissions";
    } else {
        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Sent discovery broadcast to 255.255.255.255"
                 << "port" << DISCOVERY_PORT << "(burst" << burst << "," << sent << "bytes)";
    }

    // 255.255.255.255 is filtered on many networks; 192.168.x.255 usually gets through.
    int interfaceCount = 0;
    for (const QNetworkInterface& interface : QNetworkInterface::allInterfaces()) {
        if (!(interface.flags() & QNetworkInterface::IsUp) ||
            !(interface.flags() & QNetworkInterface::IsRunning) ||
            (interface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }

        interfaceCount++;
        if (burst == 0) {
            DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Interface" << interface.name() << "is up";
        }

        for (const QNetworkAddressEntry& entry : interface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                QHostAddress broadcast = entry.broadcast();
                if (burst == 0) {
                    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Local IP:" << entry.ip().toString()
                             << "Broadcast:" << (broadcast.isNull() ? "none" : broadcast.toString());
                }
                if (!broadcast.isNull() && broadcast != QHostAddress::Broadcast) {
                    const qint64 bytesSent = m_discoverySocket->writeDatagram(discoveryMessage, broadcast, DISCOVERY_PORT);
                    if (bytesSent > 0) {
                        DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Sent discovery to" << broadcast.toString()
                                 << "(burst" << burst << "," << bytesSent << "bytes)";
                    } else {
                        DIAG_WARN(STORAGE, "DataMigrationClient") << "Failed to send to" << broadcast.toString()
                                   << "(burst" << burst << "):" << m_discoverySocket->errorString();
                    }
                }
            }
        }
    }
    if (interfaceCount == 0 && burst == 0) {
        DIAG_WARN(STORAGE, "DataMigrationClient") << "No active network interfaces found!";
    }
}

void DataMigrationClient::onDiscoveryRetransmit()
{
    if (!m_searching) {
        return;
    }

    sendDiscoveryBroadcasts();
    m_discoveryRetransmitIndex++;

    constexpr int retransmitCount = sizeof(DISCOVERY_RETRANSMIT_SCHEDULE_MS) / sizeof(DISCOVERY_RETRANSMIT_SCHEDULE_MS[0]);
    if (m_discoveryRetransmitIndex < retransmitCount) {
        const int delay = DISCOVERY_RETRANSMIT_SCHEDULE_MS[m_discoveryRetransmitIndex]
                          - DISCOVERY_RETRANSMIT_SCHEDULE_MS[m_discoveryRetransmitIndex - 1];
        m_discoveryRetransmitTimer->start(delay);
    }
}

void DataMigrationClient::stopDiscovery()
{
    if (m_discoveryTimer) {
        m_discoveryTimer->stop();
    }

    if (m_discoveryRetransmitTimer) {
        m_discoveryRetransmitTimer->stop();
    }

    if (m_discoverySocket) {
        m_discoverySocket->close();
        delete m_discoverySocket;
        m_discoverySocket = nullptr;
    }

    if (m_searching) {
        m_searching = false;
        emit isSearchingChanged();
        setCurrentOperation(m_discoveredDevices.isEmpty() ? tr("No devices found") : tr("Search complete"));
    }
}

void DataMigrationClient::onDiscoveryDatagram()
{
    while (m_discoverySocket && m_discoverySocket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(m_discoverySocket->pendingDatagramSize());
        QHostAddress senderAddress;

        m_discoverySocket->readDatagram(datagram.data(), datagram.size(), &senderAddress);

        QJsonDocument doc = QJsonDocument::fromJson(datagram);
        if (!doc.isObject()) {
            continue;
        }

        QJsonObject obj = doc.object();
        if (obj["type"].toString() != "DECENZA_SERVER") {
            continue;
        }

        QString senderIp = senderAddress.toString();
        if (senderIp.startsWith("::ffff:")) {
            senderIp = senderIp.mid(7);
        }
        bool isOurself = false;
        for (const QNetworkInterface& interface : QNetworkInterface::allInterfaces()) {
            for (const QNetworkAddressEntry& entry : interface.addressEntries()) {
                if (entry.ip().toString() == senderIp) {
                    isOurself = true;
                    break;
                }
            }
            if (isOurself) break;
        }
        if (isOurself) {
            DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Ignoring own device at" << senderIp;
            continue;
        }

        QString serverUrl = obj["serverUrl"].toString();
        bool alreadyFound = false;
        for (const QVariant& device : m_discoveredDevices) {
            QVariantMap deviceMap = device.toMap();
            if (deviceMap["serverUrl"].toString() == serverUrl) {
                alreadyFound = true;
                break;
            }
        }

        if (!alreadyFound) {
            QVariantMap device;
            device["deviceName"] = obj["deviceName"].toString();
            device["platform"] = obj["platform"].toString();
            device["appVersion"] = obj["appVersion"].toString();
            device["serverUrl"] = serverUrl;
            device["port"] = obj["port"].toInt();
            device["ipAddress"] = senderIp;

            m_discoveredDevices.append(device);
            emit discoveredDevicesChanged();

            DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Found device:" << device["deviceName"].toString()
                     << "at" << serverUrl;
        }
    }
}

void DataMigrationClient::onDiscoveryTimeout()
{
    DIAG_DEBUG(STORAGE, "DataMigrationClient") << "Discovery timeout, found" << m_discoveredDevices.size() << "devices";
    stopDiscovery();
    emit discoveryComplete();
}
