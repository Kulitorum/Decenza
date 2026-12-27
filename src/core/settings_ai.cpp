#include "settings_ai.h"
#include "settings.h"
#include "core/applogging.h"

#include <QJsonDocument>
#include <QUrl>

namespace {
constexpr const char* kEndpointKeys[] = {
    "ai/ollamaEndpoint", "ai/openaiEndpoint", "ai/anthropicEndpoint"};
}

SettingsAI::SettingsAI(QObject* parent)
    : QObject(parent)
{
    // A bad endpoint fails every request with Qt's "protocol unknown" (#2322),
    // and it can arrive from a restore or an older build. Clear it, so the
    // provider's default address applies. The value is never logged: a pasted
    // API key is the likeliest thing in it.
    for (const char* key : kEndpointKeys) {
        if (!isValidEndpoint(m_settings.value(key).toString())) {
            m_settings.remove(key);
            APP_WARN_STDERR("Settings", QStringLiteral("Cleared an invalid custom AI endpoint: %1")
                                            .arg(QLatin1StringView(key)));
        }
    }
}

bool SettingsAI::isValidEndpoint(const QString& endpoint)
{
    if (endpoint.isEmpty())
        return true;
    const QUrl url(endpoint, QUrl::StrictMode);  // a stray space is invalid, not encoded
    return url.isValid() && !url.host().isEmpty()
        && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
}

QString SettingsAI::aiProvider() const {
    return m_settings.value("ai/provider", "openai").toString();
}

void SettingsAI::setAiProvider(const QString& provider) {
    if (aiProvider() != provider) {
        m_settings.setValue("ai/provider", provider);
        emit aiProviderChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::openaiApiKey() const {
    return m_settings.value("ai/openaiKey", "").toString();
}

void SettingsAI::setOpenaiApiKey(const QString& key) {
    if (openaiApiKey() != key) {
        m_settings.setValue("ai/openaiKey", key);
        emit openaiApiKeyChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::anthropicApiKey() const {
    return m_settings.value("ai/anthropicKey", "").toString();
}

void SettingsAI::setAnthropicApiKey(const QString& key) {
    if (anthropicApiKey() != key) {
        m_settings.setValue("ai/anthropicKey", key);
        emit anthropicApiKeyChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::geminiApiKey() const {
    return m_settings.value("ai/geminiKey", "").toString();
}

void SettingsAI::setGeminiApiKey(const QString& key) {
    if (geminiApiKey() != key) {
        m_settings.setValue("ai/geminiKey", key);
        emit geminiApiKeyChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::ollamaEndpoint() const {
    return m_settings.value("ai/ollamaEndpoint", "").toString();
}

void SettingsAI::setOllamaEndpoint(const QString& requested) {
    const QString endpoint = isValidEndpoint(requested) ? requested : QString();
    if (ollamaEndpoint() != endpoint) {
        m_settings.setValue("ai/ollamaEndpoint", endpoint);
        emit ollamaEndpointChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::ollamaModel() const {
    return m_settings.value("ai/ollamaModel", "").toString();
}

void SettingsAI::setOllamaModel(const QString& model) {
    if (ollamaModel() != model) {
        m_settings.setValue("ai/ollamaModel", model);
        emit ollamaModelChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::openrouterApiKey() const {
    return m_settings.value("ai/openrouterKey", "").toString();
}

void SettingsAI::setOpenrouterApiKey(const QString& key) {
    if (openrouterApiKey() != key) {
        m_settings.setValue("ai/openrouterKey", key);
        emit openrouterApiKeyChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::openaiEndpoint() const {
    return m_settings.value("ai/openaiEndpoint", "").toString();
}

void SettingsAI::setOpenaiEndpoint(const QString& requested) {
    const QString endpoint = isValidEndpoint(requested) ? requested : QString();
    if (openaiEndpoint() != endpoint) {
        m_settings.setValue("ai/openaiEndpoint", endpoint);
        emit openaiEndpointChanged();
        emit configurationChanged();
    }
}

QString SettingsAI::anthropicEndpoint() const {
    return m_settings.value("ai/anthropicEndpoint", "").toString();
}

void SettingsAI::setAnthropicEndpoint(const QString& requested) {
    const QString endpoint = isValidEndpoint(requested) ? requested : QString();
    if (anthropicEndpoint() != endpoint) {
        m_settings.setValue("ai/anthropicEndpoint", endpoint);
        emit anthropicEndpointChanged();
        emit configurationChanged();
    }
}

bool SettingsAI::tasteIntakeOnAsk() const {
    return m_settings.value("ai/tasteIntakeOnAsk", true).toBool();
}

void SettingsAI::setTasteIntakeOnAsk(bool enabled) {
    if (tasteIntakeOnAsk() != enabled) {
        m_settings.setValue("ai/tasteIntakeOnAsk", enabled);
        emit tasteIntakeOnAskChanged();
    }
}

bool SettingsAI::remindNextShotChanges() const {
    return m_settings.value("ai/remindNextShotChanges", true).toBool();
}

void SettingsAI::setRemindNextShotChanges(bool enabled) {
    if (remindNextShotChanges() != enabled) {
        m_settings.setValue("ai/remindNextShotChanges", enabled);
        if (!enabled)
            setNextShotReminder({});
        emit remindNextShotChangesChanged();
    }
}

QJsonObject SettingsAI::nextShotReminder() const {
    return QJsonDocument::fromJson(m_settings.value("ai/nextShotReminder").toByteArray()).object();
}

void SettingsAI::setNextShotReminder(const QJsonObject& reminder) {
    if (nextShotReminder() != reminder) {
        m_settings.setValue("ai/nextShotReminder", QJsonDocument(reminder).toJson(QJsonDocument::Compact));
        emit nextShotReminderChanged();
    }
}

QString SettingsAI::providerModel(const QString& providerId) const {
    if (providerId.isEmpty()) return QString();
    return m_settings.value("ai/model/" + providerId, "").toString();
}

void SettingsAI::setProviderModel(const QString& providerId, const QString& modelId) {
    if (providerId.isEmpty()) return;
    if (providerModel(providerId) != modelId) {
        m_settings.setValue("ai/model/" + providerId, modelId);
        emit configurationChanged();
    }
}

QJsonObject SettingsAI::providerModels() const {
    QJsonObject out;
    m_settings.beginGroup(QStringLiteral("ai/model"));
    for (const QString& providerId : m_settings.childKeys())
        out[providerId] = m_settings.value(providerId).toString();
    m_settings.endGroup();
    return out;
}

void SettingsAI::setProviderModels(const QJsonObject& models) {
    for (auto it = models.constBegin(); it != models.constEnd(); ++it)
        setProviderModel(it.key(), it.value().toString());
}
