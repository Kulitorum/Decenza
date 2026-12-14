#include "core/diagnosticlogging.h"
#include "httpauth.h"
#include "core/logfields.h"
#include "visualizerimporter.h"
#include "../controllers/maincontroller.h"
#include "../core/settings.h"
#include "../core/profilestorage.h"
#include "../history/shothistorystorage.h"
#include "../history/shotfileparser.h"
#include "../core/translationmanager.h"
#include "visualizershotlist.h"
#include "../profile/profilesavehelper.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QDir>
#include <QUrl>
#include <QDebug>

// The Visualizer API can emit .5 and 9., which QJsonDocument rejects.
static QByteArray sanitizeVisualizerJson(const QByteArray& data)
{
    QString jsonStr = QString::fromUtf8(data);

    jsonStr.replace(QRegularExpression(R"(([:,\[]\s*)\.(\d))"), "\\10.\\2");

    jsonStr.replace(QRegularExpression(R"((\d)\.([,\]\s}]))"), "\\1.0\\2");

    return jsonStr.toUtf8();
}

VisualizerImporter::VisualizerImporter(QNetworkAccessManager* networkManager, MainController* controller, Settings* settings, QObject* parent)
    : QObject(parent)
    , m_controller(controller)
    , m_settings(settings)
    , m_networkManager(networkManager)
    , m_saveHelper(new ProfileSaveHelper(controller, this))
{
    Q_ASSERT(networkManager);

    connect(m_saveHelper, &ProfileSaveHelper::importSuccess, this, &VisualizerImporter::importSuccess);
    connect(m_saveHelper, &ProfileSaveHelper::importFailed, this, &VisualizerImporter::importFailed);
    connect(m_saveHelper, &ProfileSaveHelper::duplicateFound, this, &VisualizerImporter::duplicateFound);
}

QString VisualizerImporter::tr_(const char* key, const char* fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}

QString VisualizerImporter::authHeader() const {
    if (!m_settings) return QString();

    QString username = m_settings->value("visualizer/username", "").toString();
    QString password = m_settings->value("visualizer/password", "").toString();

    if (username.isEmpty() || password.isEmpty()) {
        return QString();
    }

    return QString::fromLatin1(basicAuthHeader(username, password));
}

void VisualizerImporter::importFromShotId(const QString& shotId) {
    if (shotId.isEmpty()) {
        m_lastError = tr_("visualizer.error.noShotId", "No shot ID provided");
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (m_importing) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "importFromShotId: called while already importing, ignoring";
        return;
    }

    m_importing = true;
    m_requestType = RequestType::None;
    emit importingChanged();

    QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);
    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Fetching profile:" << DecenzaLog::safeUrl(url);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onFetchFinished(reply);
    });
}

void VisualizerImporter::importFromShotIdWithName(const QString& shotId, const QString& customName) {
    if (shotId.isEmpty() || customName.isEmpty()) {
        m_lastError = tr_("visualizer.error.shotIdAndName", "Shot ID and name are required");
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (m_importing) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "importFromShotIdWithName: called while already importing, ignoring";
        return;
    }

    m_importing = true;
    m_requestType = RequestType::RenamedImport;
    m_customImportName = customName;
    emit importingChanged();

    QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);
    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Fetching profile for renamed import:" << DecenzaLog::safeUrl(url);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onFetchFinished(reply);
    });
}

void VisualizerImporter::importFromShareCode(const QString& shareCode) {
    QString code = shareCode.trimmed();

    if (code.isEmpty()) {
        m_lastError = tr_("visualizer.error.noShareCode", "No share code provided");
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (m_importing) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "importFromShareCode: called while already importing, ignoring";
        return;
    }

    m_importing = true;
    m_requestType = RequestType::ShareCode;
    emit importingChanged();

    QString url = QString(VISUALIZER_SHARED_API).arg(code);
    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Fetching shot from share code";

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QString auth = authHeader();
    if (!auth.isEmpty()) {
        request.setRawHeader("Authorization", auth.toUtf8());
    }

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onFetchFinished(reply);
    });
}

void VisualizerImporter::fetchSharedShots() {
    if (m_fetching) {
        return;
    }

    QString auth = authHeader();
    if (auth.isEmpty()) {
        m_lastError = tr_("visualizer.error.credentialsMissing", "Visualizer credentials not configured");
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    m_fetching = true;
    m_requestType = RequestType::FetchList;
    emit fetchingChanged();

    QString url = "https://visualizer.coffee/api/shots/shared?code=";
    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Fetching user's shared shots...";

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Authorization", auth.toUtf8());

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onFetchFinished(reply);
    });
}

void VisualizerImporter::importSelectedShots(const QStringList& shotIds, bool overwriteExisting) {
    if (shotIds.isEmpty()) {
        emit batchImportComplete(0, 0, 0);
        return;
    }

    if (m_importing) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "importSelectedShots: called while already importing, ignoring";
        return;
    }

    m_importing = true;
    m_requestType = RequestType::BatchImport;
    m_batchShotIds = shotIds;
    m_batchOverwrite = overwriteExisting;
    m_batchImported = 0;
    m_batchSkipped = 0;
    m_batchFailed = 0;
    emit importingChanged();

    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Starting batch import of" << shotIds.size() << "profiles";

    QString shotId = m_batchShotIds.takeFirst();
    QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onProfileFetchFinished(reply);
    });
}

void VisualizerImporter::onFetchFinished(QNetworkReply* reply) {
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool shareCode = m_requestType == RequestType::ShareCode;
        m_importing = false;
        m_fetching = false;
        m_requestType = RequestType::None;
        emit importingChanged();
        emit fetchingChanged();

        if (statusCode == 401) {
            m_lastError = tr_("visualizer.error.credentialsInvalid", "Invalid Visualizer credentials");
        } else if (statusCode == 404 && shareCode) {
            m_lastError = tr_("visualizer.error.shareCodeNotFound", "No shared shot has that code");
        } else {
            m_lastError = tr_("visualizer.error.network", "Network error: %1").arg(reply->errorString());
        }
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << QStringLiteral("Request failed: httpStatus=%1 networkError=%2 url=%3")
            .arg(statusCode).arg(int(reply->error())).arg(DecenzaLog::safeUrl(reply->url().toString()));
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    QByteArray data = reply->readAll();

    // Some Visualizer profiles come back as TCL instead of JSON.
    QString dataStr = QString::fromUtf8(data).trimmed();
    bool isTclFormat = dataStr.startsWith("profile_") || dataStr.startsWith("advanced_shot");

    if (isTclFormat) {
        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Detected TCL format profile from Visualizer";

        Profile profile = Profile::loadFromTclString(dataStr);

        if (!profile.isValid() || profile.steps().isEmpty()) {
            DIAG_WARN(VISUALIZER, "VisualizerImporter") << "TCL profile has no steps - shot was uploaded without complete profile data";
            m_importing = false;
            m_requestType = RequestType::None;
            emit importingChanged();
            QString title = profile.title();
            if (title.isEmpty()) title = tr_("visualizer.error.thisProfile", "This profile");
            m_lastError = tr_("visualizer.error.profileUnavailable",
                              "%1 is not available - the shot was uploaded without complete profile data. Try the built-in profiles or import from a different source.").arg(title);
            emit lastErrorChanged();
            emit importFailed(m_lastError);
            return;
        }

        m_importing = false;
        m_requestType = RequestType::None;
        emit importingChanged();

        QString filename = m_saveHelper->titleToFilename(profile.title());
        ProfileSaveHelper::SaveResult result = m_saveHelper->saveProfile(profile, filename);
        if (result == ProfileSaveHelper::SaveResult::Saved) {
            DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Successfully imported TCL profile:" << profile.title();
            emit importSuccess(profile.title());
        } else if (result == ProfileSaveHelper::SaveResult::Failed) {
            m_lastError = tr_("visualizer.error.saveFailed", "Failed to save profile");
            emit lastErrorChanged();
            emit importFailed(m_lastError);
        }
        // PendingResolution means duplicate dialog shown, waiting for user
        return;
    }

    data = sanitizeVisualizerJson(data);

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        m_importing = false;
        m_fetching = false;
        m_requestType = RequestType::None;
        emit importingChanged();
        emit fetchingChanged();
        m_lastError = tr_("visualizer.error.jsonParse", "JSON parse error: %1 (at position %2)")
            .arg(parseError.errorString())
            .arg(parseError.offset);
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << QStringLiteral("JSON parse failed: parseError=%1 offset=%2 url=%3")
            .arg(int(parseError.error)).arg(parseError.offset).arg(DecenzaLog::safeUrl(reply->url().toString()));
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (m_requestType == RequestType::FetchList) {
        if (!doc.isArray()) {
            m_fetching = false;
            emit fetchingChanged();
            m_lastError = tr_("visualizer.error.expectedArray", "Expected array of shared shots");
            emit lastErrorChanged();
            emit importFailed(m_lastError);
            return;
        }

        QJsonArray array = doc.array();
        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Received" << array.size() << "shared shots, fetching profile details...";

        m_pendingShots.clear();

        for (const auto& shotVal : array) {
            QJsonObject shot = shotVal.toObject();
            QVariantMap shotData;

            shotData["id"] = shot["id"].toString();
            shotData["profile_title"] = shot["profile_title"].toString();
            shotData["profile_url"] = shot["profile_url"].toString();
            shotData["duration"] = shot["duration"].toDouble();
            shotData["bean_brand"] = shot["bean_brand"].toString();
            shotData["bean_type"] = shot["bean_type"].toString();
            shotData["user_name"] = shot["user_name"].toString();
            shotData["start_time"] = shot["start_time"].toString();
            shotData["bean_weight"] = shot["bean_weight"].toString();
            shotData["drink_weight"] = shot["drink_weight"].toString();
            shotData["grinder_model"] = shot["grinder_model"].toString();
            shotData["grinder_setting"] = shot["grinder_setting"].toString();

            QVariantMap status = m_saveHelper->checkProfileStatus(shot["profile_title"].toString());
            shotData["exists"] = status["exists"];
            shotData["identical"] = false;  // set once the profile is fetched
            shotData["source"] = status["source"];
            shotData["filename"] = status["filename"];
            shotData["selected"] = false;

            m_pendingShots.append(shotData);
        }

        if (!m_pendingShots.isEmpty()) {
            fetchProfileDetailsForShots();
        } else {
            m_fetching = false;
            emit fetchingChanged();
            m_sharedShots = m_pendingShots;
            emit sharedShotsChanged();
        }
        return;
    }

    QJsonObject json;

    if (doc.isArray()) {
        QJsonArray array = doc.array();
        if (array.isEmpty()) {
            m_importing = false;
            m_requestType = RequestType::None;
            emit importingChanged();
            m_lastError = tr_("visualizer.error.noSharedShots", "No shared shots found");
            emit lastErrorChanged();
            emit importFailed(m_lastError);
            return;
        }
        json = array.first().toObject();
    } else {
        json = doc.object();
    }

    if (json.contains("error")) {
        m_importing = false;
        m_requestType = RequestType::None;
        emit importingChanged();
        m_lastError = json["error"].toString(tr_("visualizer.error.unknownServer", "Unknown error"));
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Request failed: reason=serverError url=" << DecenzaLog::safeUrl(reply->url().toString());
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (m_requestType == RequestType::ShareCode) {
        QString shotId = json["id"].toString();
        if (shotId.isEmpty()) {
            m_importing = false;
            m_requestType = RequestType::None;
            emit importingChanged();
            m_lastError = tr_("visualizer.error.shareMissingId", "Share code response missing shot ID");
            emit lastErrorChanged();
            emit importFailed(m_lastError);
            return;
        }

        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Got shot ID from share code:" << shotId << "- fetching profile...";
        m_requestType = RequestType::FetchProfile;

        QString url = json["profile_url"].toString();
        if (url.isEmpty()) {
            url = QString("https://visualizer.coffee/api/shots/%1/profile").arg(shotId);
        }
        // Without format=json the profile can come back as TCL.
        if (!url.contains("?")) {
            url += "?format=json";
        } else {
            url += "&format=json";
        }
        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Fetching profile:" << DecenzaLog::safeUrl(url);
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

        QNetworkReply* profileReply = m_networkManager->get(request);
        connect(profileReply, &QNetworkReply::finished, this, [this, profileReply]() {
            onFetchFinished(profileReply);
        });
        return;
    }

    bool isRenamedImport = (m_requestType == RequestType::RenamedImport);
    QString customName = m_customImportName;

    m_importing = false;
    m_requestType = RequestType::None;
    m_customImportName.clear();
    emit importingChanged();

    Profile profile = parseVisualizerProfile(json);

    if (!profile.isValid()) {
        m_lastError = tr_("visualizer.error.invalidProfile", "Invalid profile: %1")
                          .arg(profile.validationErrors().join(", "));
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Visualizer import failed:" << m_lastError;
        emit lastErrorChanged();
        emit importFailed(m_lastError);
        return;
    }

    if (isRenamedImport && !customName.isEmpty()) {
        profile.setTitle(customName);

        QString filename = m_saveHelper->titleToFilename(customName);
        ProfileSaveHelper::SaveResult result = m_saveHelper->saveProfile(profile, filename);
        if (result == ProfileSaveHelper::SaveResult::Saved) {
            DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Successfully imported renamed profile:" << customName;
            emit importSuccess(customName);
            fetchSharedShots();
        } else if (result == ProfileSaveHelper::SaveResult::Failed) {
            m_lastError = tr_("visualizer.error.saveFailed", "Failed to save profile");
            emit lastErrorChanged();
            emit importFailed(m_lastError);
        }
        // PendingResolution: duplicate dialog shown via helper signal, waiting for user
        return;
    }

    QString filename = m_saveHelper->titleToFilename(profile.title());
    ProfileSaveHelper::SaveResult result = m_saveHelper->saveProfile(profile, filename);
    if (result == ProfileSaveHelper::SaveResult::Saved) {
        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Successfully imported profile:" << profile.title();
        emit importSuccess(profile.title());
        fetchSharedShots();
    } else if (result == ProfileSaveHelper::SaveResult::Failed) {
        m_lastError = tr_("visualizer.error.saveFailed", "Failed to save profile");
        emit lastErrorChanged();
        emit importFailed(m_lastError);
    }
}

void VisualizerImporter::onProfileFetchFinished(QNetworkReply* reply) {
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << QStringLiteral("Profile fetch failed: httpStatus=%1 networkError=%2 url=%3")
            .arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt())
            .arg(int(reply->error())).arg(DecenzaLog::safeUrl(reply->url().toString()));
        m_batchSkipped++;

        if (!m_batchShotIds.isEmpty()) {
            QString shotId = m_batchShotIds.takeFirst();
            QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);
            QNetworkRequest request(url);
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            QNetworkReply* nextReply = m_networkManager->get(request);
            connect(nextReply, &QNetworkReply::finished, this, [this, nextReply]() {
                onProfileFetchFinished(nextReply);
            });
        } else {
            m_importing = false;
            m_requestType = RequestType::None;
            emit importingChanged();
            emit batchImportComplete(m_batchImported, m_batchSkipped, m_batchFailed);
            if (m_controller) {
                m_controller->profileManager()->refreshProfiles();
            }
        }
        return;
    }

    QByteArray rawData = reply->readAll();
    QString dataStr = QString::fromUtf8(rawData).trimmed();
    bool isTclFormat = dataStr.startsWith("profile_") || dataStr.startsWith("advanced_shot");

    Profile profile;
    if (isTclFormat) {
        profile = Profile::loadFromTclString(dataStr);
    } else {
        QByteArray data = sanitizeVisualizerJson(rawData);
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            DIAG_WARN(VISUALIZER, "VisualizerImporter") << "JSON parse error in batch import:"
                       << parseError.errorString();
        } else if (!doc.isObject()) {
            DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Expected JSON object in batch import, got"
                       << (doc.isArray() ? "array" : "null");
        } else {
            profile = parseVisualizerProfile(doc.object());
        }
    }

    if (!profile.isValid() || profile.steps().isEmpty()) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "skipping" << profile.title()
                   << "-" << (profile.steps().isEmpty()
                                  ? QStringLiteral("no frames")
                                  : profile.validationErrors().join(QStringLiteral(", ")));
        m_batchSkipped++;
    } else {
        QString filename = m_saveHelper->titleToFilename(profile.title());
        ProfileStorage* storage = m_controller ? m_controller->profileStorage() : nullptr;

        bool exists = false;
        if (storage && storage->isConfigured()) {
            exists = storage->profileExists(filename);
        }
        if (!exists) {
            QString localPath = ProfileSaveHelper::downloadedProfilesPath() + "/" + filename + ".json";
            exists = QFile::exists(localPath);
        }

        if (exists && !m_batchOverwrite) {
            DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Skipping existing profile:" << profile.title();
            m_batchSkipped++;
        } else {
            bool saved = false;
            if (storage && storage->isConfigured()) {
                saved = storage->writeProfile(filename, profile.toJsonString());
            }
            if (!saved) {
                QString localPath = ProfileSaveHelper::downloadedProfilesPath();
                if (!localPath.isEmpty()) {
                    saved = profile.saveToFile(localPath + "/" + filename + ".json");
                }
            }

            if (saved) {
                DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Imported profile:" << profile.title();
                m_batchImported++;
            } else {
                DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Failed to save profile:" << profile.title();
                m_batchFailed++;
            }
        }
    }

    if (!m_batchShotIds.isEmpty()) {
        QString shotId = m_batchShotIds.takeFirst();
        QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply* nextReply = m_networkManager->get(request);
        connect(nextReply, &QNetworkReply::finished, this, [this, nextReply]() {
            onProfileFetchFinished(nextReply);
        });
    } else {
        m_importing = false;
        m_requestType = RequestType::None;
        emit importingChanged();
        emit batchImportComplete(m_batchImported, m_batchSkipped, m_batchFailed);
        if (m_controller) {
            m_controller->profileManager()->refreshProfiles();
        }
    }
}

Profile VisualizerImporter::parseVisualizerProfile(const QJsonObject& json) {
    Profile profile = Profile::fromJson(QJsonDocument(json));

    // fromJson defaults the title to "Default".
    if (profile.title() == "Default" || profile.title().isEmpty()) {
        profile.setTitle(json["title"].toString("Imported Profile"));
    }

    // fromJson() already defaulted a missing beverage_type to "espresso"
    // (profile.cpp), so check the raw payload, never profile.beverageType(). An
    // explicit tag, even "espresso", is never revisited.
    if (json.value(QStringLiteral("beverage_type")).toString().trimmed().isEmpty()) {
        const QString inferred = Profile::inferBeverageType(profile.title(), profile.steps());
        profile.setBeverageType(inferred);
        DIAG_INFO(VISUALIZER, "VisualizerImporter") << "Inferred beverage_type" << inferred
                   << "for imported profile" << profile.title() << "(source carried none)";
    }

    // Deliberately NO frame generation for a payload with no steps: fabricating a
    // profile from unestablished parameters is finding REC-1 (it produced a default
    // 88 °C / 20 s / 4 g profile from a broken download). Both callers reject it
    // via their isValid()/steps().isEmpty() checks.

    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Parsed Visualizer profile:" << profile.title()
             << "with" << profile.steps().size() << "steps";

    return profile;
}

void VisualizerImporter::fetchProfileDetailsForShots() {
    m_pendingProfileFetches = static_cast<int>(m_pendingShots.size());

    for (int i = 0; i < m_pendingShots.size(); i++) {
        QVariantMap shot = m_pendingShots[i].toMap();
        QString shotId = shot["id"].toString();
        QString url = QString(VISUALIZER_PROFILE_API).arg(shotId);

        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

        QNetworkReply* reply = m_networkManager->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply, i]() {
            onProfileDetailsFetched(reply, i);
        });
    }
}

void VisualizerImporter::onProfileDetailsFetched(QNetworkReply* reply, int shotIndex) {
    reply->deleteLater();
    m_pendingProfileFetches--;

    if (shotIndex >= 0 && shotIndex < m_pendingShots.size()) {
        QVariantMap shot = m_pendingShots[shotIndex].toMap();

        if (reply->error() == QNetworkReply::NoError) {
            QByteArray rawData = reply->readAll();
            QString dataStr = QString::fromUtf8(rawData).trimmed();
            bool isTclFormat = dataStr.startsWith("profile_") || dataStr.startsWith("advanced_shot");

            Profile profile;
            if (isTclFormat) {
                profile = Profile::loadFromTclString(dataStr);
            } else {
                QByteArray data = sanitizeVisualizerJson(rawData);
                QJsonParseError parseError;
                QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
                if (parseError.error != QJsonParseError::NoError) {
                    DIAG_WARN(VISUALIZER, "VisualizerImporter") << "JSON parse error fetching profile details for shot"
                               << shotIndex << ":" << parseError.errorString();
                } else if (!doc.isObject()) {
                    DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Expected JSON object for profile details at shot"
                               << shotIndex << ", got" << (doc.isArray() ? "array" : "null");
                } else {
                    profile = parseVisualizerProfile(doc.object());
                }
            }

            if (profile.isValid()) {
                if (profile.steps().isEmpty()) {
                    shot["invalid"] = true;
                    shot["invalidReason"] = "Profile has no frames";
                    m_pendingShots[shotIndex] = shot;
                    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Profile" << shot["profile_title"].toString() << "has no frames - marked invalid";
                } else if (profile.isValid() && shot["exists"].toBool()) {
                    QVariantMap status = m_saveHelper->checkProfileStatus(shot["profile_title"].toString(), &profile);
                    shot["identical"] = status["identical"];
                    m_pendingShots[shotIndex] = shot;

                    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Profile" << shot["profile_title"].toString()
                             << "- exists:" << shot["exists"].toBool()
                             << "identical:" << shot["identical"].toBool();
                } else if (!profile.isValid()) {
                    shot["invalid"] = true;
                    shot["invalidReason"] = profile.validationErrors().join(", ");
                    m_pendingShots[shotIndex] = shot;
                    DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "Profile" << shot["profile_title"].toString() << "invalid:" << shot["invalidReason"].toString();
                }
            }
        } else {
            DIAG_WARN(VISUALIZER, "VisualizerImporter") << "Failed to fetch profile details for shot index"
                       << shotIndex << "- Error:" << reply->errorString()
                       << "(shot will be marked invalid in shared list)";
            shot["invalid"] = true;
            shot["invalidReason"] = "Failed to fetch profile";
            m_pendingShots[shotIndex] = shot;
        }
    }

    if (m_pendingProfileFetches <= 0) {
        m_fetching = false;
        emit fetchingChanged();
        m_sharedShots = m_pendingShots;
        emit sharedShotsChanged();
        DIAG_DEBUG(VISUALIZER, "VisualizerImporter") << "All profile details fetched, ready for selection";
    }
}

void VisualizerImporter::saveOverwrite() {
    m_saveHelper->saveOverwrite();
}

void VisualizerImporter::saveAsNew() {
    m_saveHelper->saveAsNew();
}

void VisualizerImporter::saveWithNewName(const QString& newTitle) {
    m_saveHelper->saveWithNewName(newTitle);
}

void VisualizerImporter::cancelPending() {
    m_saveHelper->cancelPending();
}

// ---------------------------------------------------------------------------
// Recover shots from Visualizer (date-range history import)
// ---------------------------------------------------------------------------

void VisualizerImporter::recoverShots(qint64 fromEpoch, qint64 toEpoch)
{
    if (m_recovering) {
        DIAG_WARN(VISUALIZER, "VisualizerImporter") << "recovery already in progress";
        return;
    }
    if (authHeader().isEmpty()) {
        emit recoveryFailed(tr_("visualizer.error.connectFirst",
            "Connect your Visualizer account first (username and password)."));
        return;
    }
    if (!m_controller || !m_controller->shotHistory()) {
        emit recoveryFailed(tr_("visualizer.error.historyUnavailable", "Shot history is not available."));
        return;
    }

    // Tolerate a swapped from/to.
    m_recoverFromEpoch = qMin(fromEpoch, toEpoch);
    m_recoverToEpoch   = qMax(fromEpoch, toEpoch);
    m_recoverQueue.clear();
    m_recoverTotal = 0;
    m_recoverImported = 0;
    m_recoverSkipped = 0;
    m_recoverFailed = 0;

    m_recovering = true;
    emit recoveringChanged();

    recoverFetchListPage(1);
}

void VisualizerImporter::recoverFetchListPage(int page)
{
    // Authenticated, so the list is the user's own shots. No page ceiling: the
    // window's early stop bounds the walk.
    constexpr int kItemsPerPage = 100;

    QUrl url(QString::fromLatin1(VISUALIZER_SHOTS_LIST_API));
    url.setQuery(QString("page=%1&items=%2").arg(page).arg(kItemsPerPage));

    QNetworkRequest request(url);
    request.setRawHeader("Authorization", authHeader().toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, page]() {
        reply->deleteLater();

        auto fail = [this](const QString& msg) {
            m_recovering = false;
            emit recoveringChanged();
            emit recoveryFailed(msg);
        };

        if (reply->error() != QNetworkReply::NoError) {
            const int sc = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            fail(tr_("visualizer.error.listFailed", "Could not list your shots (HTTP %1): %2")
                 .arg(sc).arg(reply->errorString()));
            return;
        }

        using namespace VisualizerShotList;
        const PageResult pr = processPage(reply->readAll(), page, std::numeric_limits<int>::max(),
                                          m_recoverFromEpoch, m_recoverToEpoch);
        switch (pr.reason) {
        case FailReason::ParseError:
            fail(tr_("visualizer.error.listParse", "Shot list response parse error: %1").arg(pr.parseError));
            return;
        case FailReason::MissingPaging:
            fail(tr_("visualizer.error.listEnvelope",
                "Unexpected response from Visualizer (check your credentials)."));
            return;
        case FailReason::PageCeiling:
        case FailReason::None:
            break;
        }

        for (const Entry& e : pr.inWindow)
            m_recoverQueue.append({e.visualizerId, e.clockEpoch});

        if (pr.verdict == Verdict::Done) {
            m_recoverTotal = static_cast<int>(m_recoverQueue.size());
            emit recoveryProgress(m_recoverTotal, 0, 0, 0);
            if (m_recoverQueue.isEmpty())
                finishRecovery();
            else
                recoverNextShot();
            return;
        }
        recoverFetchListPage(page + 1);
    });
}

void VisualizerImporter::recoverNextShot()
{
    if (m_recoverQueue.isEmpty()) {
        finishRecovery();
        return;
    }

    m_recoverCurrent = m_recoverQueue.takeFirst();
    m_recoverAttempts = 0;
    recoverDownloadCurrent();
}

void VisualizerImporter::recoverDownloadCurrent()
{
    // A transient failure retries the same shot; a 4xx (e.g. a deleted shot) does not.
    QUrl url(QString(VISUALIZER_SHOT_DOWNLOAD_API).arg(m_recoverCurrent.visualizerId));
    QNetworkRequest request(url);
    request.setRawHeader("Authorization", authHeader().toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = m_networkManager->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            constexpr int kMaxAttempts = 3;   // 1 initial + up to 2 retries
            const int sc = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool transient = (sc == 0 || sc >= 500);
            m_recoverAttempts++;
            if (transient && m_recoverAttempts < kMaxAttempts) {
                DIAG_WARN(VISUALIZER, "VisualizerImporter") << "shot download transient failure for"
                           << m_recoverCurrent.visualizerId << reply->errorString()
                           << "- retrying" << m_recoverAttempts << "of" << (kMaxAttempts - 1);
                recoverDownloadCurrent();
                return;
            }
            DIAG_WARN(VISUALIZER, "VisualizerImporter") << "shot download failed for"
                       << m_recoverCurrent.visualizerId << reply->errorString();
            m_recoverFailed++;
            emit recoveryProgress(m_recoverTotal, m_recoverImported,
                                  m_recoverSkipped, m_recoverFailed);
            recoverNextShot();
            return;
        }
        const QByteArray shotBody = reply->readAll();

        // The download carries only a profile_url. Best-effort: a shot with no
        // profile still imports.
        QUrl purl(QString::fromLatin1(VISUALIZER_PROFILE_API)
                      .arg(m_recoverCurrent.visualizerId));
        QNetworkRequest preq(purl);
        preq.setRawHeader("Authorization", authHeader().toUtf8());
        preq.setRawHeader("Accept", "application/json");
        preq.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                          QNetworkRequest::NoLessSafeRedirectPolicy);

        QNetworkReply* preply = m_networkManager->get(preq);
        connect(preply, &QNetworkReply::finished, this, [this, preply, shotBody]() {
            preply->deleteLater();
            QString profileJson;
            if (preply->error() == QNetworkReply::NoError)
                profileJson = QString::fromUtf8(preply->readAll());
            else
                DIAG_WARN(VISUALIZER, "VisualizerImporter") << "profile fetch failed for"
                           << m_recoverCurrent.visualizerId << preply->errorString()
                           << "- importing shot without a profile";

            // Shared by every outcome, so the loop advances exactly once per shot.
            auto advance = [this]() {
                emit recoveryProgress(m_recoverTotal, m_recoverImported,
                                      m_recoverSkipped, m_recoverFailed);
                recoverNextShot();
            };

            QJsonParseError perr{};
            const QJsonDocument doc = QJsonDocument::fromJson(sanitizeVisualizerJson(shotBody), &perr);
            if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
                DIAG_WARN(VISUALIZER, "VisualizerImporter") << "shot parse error for"
                           << m_recoverCurrent.visualizerId << perr.errorString();
                m_recoverFailed++;
                advance();
                return;
            }

            ShotFileParser::ParseResult res = ShotFileParser::parseVisualizerShot(
                doc.object(), profileJson, m_recoverCurrent.visualizerId,
                m_recoverCurrent.clockEpoch);
            if (!res.success) {
                DIAG_WARN(VISUALIZER, "VisualizerImporter") << "could not build shot record for"
                           << m_recoverCurrent.visualizerId << res.errorMessage;
                m_recoverFailed++;
                advance();
                return;
            }

            // overwriteExisting = false skips existing shots.
            m_controller->shotHistory()->importShotRecordAsync(
                res.record, false, [this, advance](qint64 shotId) {
                    if (shotId > 0)       m_recoverImported++;
                    else if (shotId == 0) m_recoverSkipped++;   // duplicate
                    else                  m_recoverFailed++;     // DB error
                    advance();
                });
        });
    });
}

void VisualizerImporter::finishRecovery()
{
    if (m_controller && m_controller->shotHistory())
        m_controller->shotHistory()->refreshTotalShots();

    m_recovering = false;
    emit recoveringChanged();
    emit recoveryComplete(m_recoverTotal, m_recoverImported,
                          m_recoverSkipped, m_recoverFailed);
}
