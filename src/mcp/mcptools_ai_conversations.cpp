// The ai_advisor tool's saved conversations. Its own translation unit so tests can link it without
// the shot history.
#include "mcptoolregistry.h"
#include "core/appsettings.h"
#include "../ai/aimanager.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QString>

QVector<McpToolAction> aiConversationActions(AIManager* aiManager)
{
    const QVector<McpToolAction> advisorActions{
        McpRegistryHelpers::syncAction("list_conversations", "read",
        [aiManager](const QJsonObject&) -> QJsonObject {
            AppSettings settings;
            QJsonArray conversations;
            for (const auto& entry : aiManager->conversationIndex()) {
                const QString prefix = "ai/conversations/" + entry.key + "/";
                const QByteArray messagesJson = settings.value(prefix + "messages").toByteArray();
                int msgCount = 0;
                bool corrupted = false;
                if (!messagesJson.isEmpty()) {
                    QJsonParseError parseError;
                    const QJsonDocument doc = QJsonDocument::fromJson(messagesJson, &parseError);
                    if (parseError.error != QJsonParseError::NoError || !doc.isArray())
                        corrupted = true;
                    else
                        msgCount = static_cast<int>(doc.array().size());
                }

                const QString label = entry.label().isEmpty()
                    ? QStringLiteral("Unknown beans") : entry.label();

                const QString lastUpdated = entry.timestamp > 0
                    ? mcpLocalTime(QDateTime::fromSecsSinceEpoch(entry.timestamp)) : QString();

                QJsonObject convObj{
                    {"key", entry.key},
                    {"label", label},
                    {"beanBrand", entry.beanBrand},
                    {"beanType", entry.beanType},
                    {"profileName", entry.profileName},
                    {"equipment", entry.equipmentLabel},
                    {"messageCount", msgCount},
                    {"lastUpdated", lastUpdated}
                };
                if (corrupted) convObj["corrupted"] = true;
                conversations.append(convObj);
            }
            return QJsonObject{{"conversations", conversations}};
        }),
        McpRegistryHelpers::syncAction("get_conversation", "read",
        [aiManager](const QJsonObject& args) -> QJsonObject {
            const QString key = args.value("key").toString().trimmed();

            AppSettings settings;
            const QString prefix = "ai/conversations/" + key + "/";
            const QByteArray messagesJson = settings.value(prefix + "messages").toByteArray();
            if (messagesJson.isEmpty())
                return QJsonObject{{"error", "Conversation not found: " + key}};

            QJsonParseError parseError;
            const QJsonDocument msgDoc = QJsonDocument::fromJson(messagesJson, &parseError);
            if (parseError.error != QJsonParseError::NoError || !msgDoc.isArray())
                return QJsonObject{{"error", "Corrupted conversation data for key " + key}};

            // Identity only lives in the index; a key with no entry (evicted, or
            // predating the index) leaves these blank, not an error.
            const auto entry = aiManager->conversationEntry(key);

            // The stored timestamp is written alongside `messages`, so it
            // survives a missing index entry.
            QString lastUpdated;
            const QDateTime storedDt = QDateTime::fromString(
                settings.value(prefix + "timestamp").toString(), Qt::ISODate);
            if (storedDt.isValid())
                lastUpdated = mcpLocalTime(storedDt);
            else if (entry.timestamp > 0)
                lastUpdated = mcpLocalTime(QDateTime::fromSecsSinceEpoch(entry.timestamp));

            return QJsonObject{
                {"key", key},
                {"metadata", QJsonObject{
                    {"beanBrand", entry.beanBrand},
                    {"beanType", entry.beanType},
                    {"profileName", entry.profileName},
                    {"equipment", entry.equipmentLabel},
                    {"lastUpdated", lastUpdated}
                }},
                {"systemPrompt", settings.value(prefix + "systemPrompt").toString()},
                {"messages", msgDoc.array()}
            };
        }).needs({"key"}),
    };
    return advisorActions;
}
