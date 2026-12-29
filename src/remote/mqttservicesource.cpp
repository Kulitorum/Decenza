#include "mqttservicesource.h"

#include "mqttservicepolicy.h"
#include "core/settings.h"
#include "core/settings_mqtt.h"
#include "network/mqttclient.h"
#include "network/shotserver.h"

#include <QMetaObject>
#include <QCryptographicHash>
#include <QStringList>

namespace {
QString requestStartReason(ServiceRequestIds::Start start)
{
    switch (start) {
    case ServiceRequestIds::Start::InvalidId: return QStringLiteral("invalidRequest");
    case ServiceRequestIds::Start::LimitReached: return QStringLiteral("busy");
    case ServiceRequestIds::Start::DuplicateId: return QStringLiteral("duplicateRequest");
    case ServiceRequestIds::Start::Accepted: break;
    }
    return {};
}

QVariantMap failure(const QString& reason)
{
    return {{QStringLiteral("reason"), reason}};
}


}

NativeMqttServiceSource::NativeMqttServiceSource(Settings& settings, MqttClient& client,
                                                 ShotServer& shotServer, QObject* parent)
    : MqttStateSimpleSource(parent), m_settings(settings), m_client(client), m_shotServer(shotServer)
{
    auto* mqtt = m_settings.mqtt();
    const auto changed = [this] { publish(); };
    connect(mqtt, &SettingsMqtt::mqttEnabledChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttBrokerHostChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttBrokerPortChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttUsernameChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttPasswordChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttBaseTopicChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttPublishIntervalChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttCategoriesChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttQuietIdleChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttAllowTareChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttAllowFeedbackChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttRetainMessagesChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttHomeAssistantDiscoveryChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttClientIdChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttUseTlsChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttCaCertificateChanged, this, changed);
    connect(mqtt, &SettingsMqtt::mqttDeviceIdChanged, this, changed);
    connect(&m_client, &MqttClient::connectedChanged, this, changed);
    connect(&m_client, &MqttClient::statusChanged, this, changed);
    connect(&m_shotServer, &ShotServer::runningChanged, this, changed);
    connect(&m_shotServer, &ShotServer::urlChanged, this, changed);
    publish();
}

void NativeMqttServiceSource::refresh()
{
    publish();
}

QVariantMap NativeMqttServiceSource::capture() const
{
    QVariantMap result{
        {QStringLiteral("connected"), m_client.isConnected()},
        {QStringLiteral("status"), m_client.status()},
        {QStringLiteral("shotServerRunning"), m_shotServer.isRunning()},
        {QStringLiteral("shotServerUrl"), m_shotServer.url()}
    };
    const auto* mqtt = m_settings.mqtt();
    const QString ca = mqtt->mqttCaCertificate();
    result.insert(QStringLiteral("mqttEnabled"), mqtt->mqttEnabled());
    result.insert(QStringLiteral("mqttBrokerHost"), mqtt->mqttBrokerHost());
    result.insert(QStringLiteral("mqttBrokerPort"), mqtt->mqttBrokerPort());
    result.insert(QStringLiteral("mqttUsername"), mqtt->mqttUsername());
    result.insert(QStringLiteral("mqttPasswordConfigured"), !mqtt->mqttPassword().isEmpty());
    result.insert(QStringLiteral("mqttBaseTopic"), mqtt->mqttBaseTopic());
    QVariantList intervals;
    for (int ms : MqttServicePolicy::publishIntervals())
        intervals.append(ms);
    result.insert(QStringLiteral("mqttPublishIntervals"), intervals);
    result.insert(QStringLiteral("mqttPublishInterval"), mqtt->mqttPublishInterval());
    result.insert(QStringLiteral("mqttCategories"), mqtt->mqttCategories());
    result.insert(QStringLiteral("mqttCategoryKeys"), MqttPublishing::keys());
    result.insert(QStringLiteral("mqttCategoryDefaults"), MqttPublishing::keys(true));
    result.insert(QStringLiteral("mqttQuietIdle"), mqtt->mqttQuietIdle());
    result.insert(QStringLiteral("mqttAllowTare"), mqtt->mqttAllowTare());
    result.insert(QStringLiteral("mqttAllowFeedback"), mqtt->mqttAllowFeedback());
    result.insert(QStringLiteral("mqttRetainMessages"), mqtt->mqttRetainMessages());
    result.insert(QStringLiteral("mqttHomeAssistantDiscovery"), mqtt->mqttHomeAssistantDiscovery());
    result.insert(QStringLiteral("mqttClientId"), mqtt->mqttClientId());
    result.insert(QStringLiteral("mqttDeviceId"), mqtt->mqttDeviceId());
    result.insert(QStringLiteral("mqttUseTls"), mqtt->mqttUseTls());
    result.insert(QStringLiteral("mqttCaCertificateConfigured"), !ca.trimmed().isEmpty());
    result.insert(QStringLiteral("mqttCaCertificateSummary"), SettingsMqtt::describeCaCertificate(ca));
    return result;
}

void NativeMqttServiceSource::publish()
{
    const QVariantMap current = capture();
    const QByteArray passwordToken = QCryptographicHash::hash(
        m_settings.mqtt()->mqttPassword().toUtf8(), QCryptographicHash::Sha256);
    QVariantMap preferences;
    for (auto it = current.cbegin(); it != current.cend(); ++it) {
        if (it.key().startsWith(QLatin1String("mqtt")))
            preferences.insert(it.key(), it.value());
    }
    if (preferences != m_preferenceSnapshot || passwordToken != m_passwordRevisionToken) {
        m_preferenceSnapshot = preferences;
        m_passwordRevisionToken = passwordToken;
        ++m_revision;
    }
    m_snapshot = current;
    setSnapshot(m_snapshot);
    setRevision(m_revision);
    setReady(true);
}

void NativeMqttServiceSource::execute(QString requestId, QString operation,
                                     QVariantMap arguments, qint64 expectedRevision)
{
    const auto start = m_requests.begin(requestId);
    if (start == ServiceRequestIds::Start::DuplicateId)
        return;
    if (start != ServiceRequestIds::Start::Accepted) {
        const QString reason = requestStartReason(start);
        QMetaObject::invokeMethod(this, [this, requestId, operation, reason] {
            finish(requestId, operation, false, failure(reason), reason);
        }, Qt::QueuedConnection);
        return;
    }
    if (!MqttServicePolicy::supportedOperation(operation)) {
        finish(requestId, operation, false, failure(QStringLiteral("invalidOperation")), QStringLiteral("invalidOperation"));
        return;
    }
    if (expectedRevision != m_revision) {
        finish(requestId, operation, false, failure(QStringLiteral("staleSnapshot")), QStringLiteral("staleSnapshot"));
        return;
    }
    if (operation != QLatin1String("setPreference") && !arguments.isEmpty()) {
        const QString reason = QStringLiteral("invalidArguments");
        finish(requestId, operation, false, failure(reason), reason);
        return;
    }

    QString reason;
    if (operation == QLatin1String("setPreference")) {
        const auto previousPasswordToken = m_passwordRevisionToken;
        if (!MqttServicePolicy::applyPreference(*m_settings.mqtt(), arguments, &reason)) {
            finish(requestId, operation, false, failure(reason), reason);
            return;
        }
        publish();
        // Changing a password while enabled already starts a new connection.
        const bool reconnecting = m_settings.mqtt()->mqttEnabled() && previousPasswordToken != m_passwordRevisionToken;
        finish(requestId, operation, true, {{QStringLiteral("reconnecting"), reconnecting}}, {});
    } else if (operation == QLatin1String("connectToBroker")) {
        if (m_settings.mqtt()->mqttBrokerHost().trimmed().isEmpty()) {
            reason = QStringLiteral("brokerHostRequired");
            finish(requestId, operation, false, failure(reason), reason);
            return;
        }
        if (!m_client.connectToBroker()) {
            reason = QStringLiteral("invalidBaseTopic");
            finish(requestId, operation, false, failure(reason), reason);
            return;
        }
        finish(requestId, operation, true, {}, {});
    } else if (operation == QLatin1String("disconnectFromBroker")) {
        m_client.disconnectFromBroker();
        finish(requestId, operation, true, {}, {});
    } else if (operation == QLatin1String("publishDiscovery")) {
        if (!m_client.isConnected()) {
            reason = QStringLiteral("notConnected");
            finish(requestId, operation, false, failure(reason), reason);
            return;
        }
        m_client.publishDiscovery();
        finish(requestId, operation, true, {}, {});
    } else if (operation == QLatin1String("newDeviceId")) {
        m_client.newDeviceId();
        publish();
        finish(requestId, operation, true, {}, {});
    }
}

void NativeMqttServiceSource::finish(const QString& requestId, const QString& operation,
                                    bool success, const QVariantMap& result,
                                    const QString& reason)
{
    m_requests.finish(requestId);
    emit operationCompleted(requestId, operation, success, result, reason, m_revision);
}
