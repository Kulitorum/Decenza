#include "core/diagnosticlogging.h"
#include "aiconversation.h"
#include "core/appsettings.h"
#include "aimanager.h"
#include "conversationkey.h"
#include "shotsummarizer.h"
#include "../core/translationmanager.h"
// Full type needed: loadFromStorage calls existingShotIds() to forget turn
// shot references that no longer resolve.
#include "../history/shothistorystorage.h"
#include "../history/shotcomparison.h"
#include "../history/shotprojection.h"

#include <QDateTime>
#include <QDebug>
#include <QSettings>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>

QString AIConversation::tr_(const char* key, const char* fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}

AIConversation::AIConversation(AIManager* aiManager, QObject* parent)
    : QObject(parent)
    , m_aiManager(aiManager)
{
    // Conversation completions are routed by AIManager to this exact instance.
    // Multiple host-owned sessions may coexist, so manager-wide response signals
    // must never be consumed by every AIConversation at once.
    if (m_aiManager) {
        connect(m_aiManager, &AIManager::providerChanged,
                this, &AIConversation::providerChanged);
    }
}

QString AIConversation::providerName() const
{
    if (!m_aiManager) return "AI";

    QString provider = m_aiManager->selectedProvider();
    if (provider == "openai") return "GPT";
    if (provider == "anthropic") return "Claude";
    if (provider == "gemini") return "Gemini";
    if (provider == "ollama") return "Ollama";
    return "AI";
}

void AIConversation::ask(const QString& systemPrompt, const QString& userMessage)
{
    if (!m_aiManager) {
        AIOperationLog::begin("conversation", false, 0, m_pendingShotId)->finish("rejected", "managerUnavailable");
        m_errorMessage = tr_("ai.error.notAvailable", "AI not available");
        emit errorOccurred(m_errorMessage);
        return;
    }
    if (m_busy) {
        AIOperationLog::begin("conversation", false, 0, m_pendingShotId)->finish("rejected", "busy");
        return;
    }

    m_messages = QJsonArray();
    m_unsyncedMessages = QJsonArray();
    m_systemPrompt = systemPrompt;
    m_lastResponse.clear();
    m_errorMessage.clear();

    addUserMessage(userMessage);
    sendRequest();

    emit historyChanged();
}

bool AIConversation::followUp(const QString& userMessage)
{
    if (!m_aiManager) {
        AIOperationLog::begin("conversation", false, 0, m_pendingShotId)->finish("rejected", "managerUnavailable");
        m_errorMessage = tr_("ai.error.notAvailable", "AI not available");
        emit errorOccurred(m_errorMessage);
        return false;
    }
    if (m_busy) {
        AIOperationLog::begin("conversation", false, 0, m_pendingShotId)->finish("rejected", "busy");
        return false;
    }
    if (m_systemPrompt.isEmpty()) {
        AIOperationLog::begin("conversation", false, 0, m_pendingShotId)->finish("rejected", "noPriorConversation");
        m_errorMessage = tr_("ai.error.startNewFirst", "Please start a new conversation first");
        emit errorOccurred(m_errorMessage);
        return false;
    }

    m_errorMessage.clear();

    dropUnansweredQuestion(m_messages);
    dropUnansweredQuestion(m_unsyncedMessages);

    // Closed-loop rating capture (#1055 Layer 1): when the prior assistant
    // turn asked about taste AND the reply carries a score, persist it so
    // bestRecentShot starves less. Before addUserMessage, to find the PRIOR
    // assistant turn, and before sendRequest, so it does not depend on the
    // network round trip.
    QString priorAssistant;
    qint64 turnShotId = 0;
    for (qsizetype i = m_messages.size() - 1; i >= 0; --i) {
        const QJsonObject msg = m_messages.at(i).toObject();
        if (msg.value("role").toString() == QStringLiteral("assistant")) {
            priorAssistant = msg.value("content").toString();
            turnShotId = static_cast<qint64>(msg.value("shotId").toDouble());
            break;
        }
    }
    if (!priorAssistant.isEmpty() && turnShotId > 0) {
        m_aiManager->maybePersistRatingFromReply(userMessage, priorAssistant, turnShotId);
        // Both can fire on one reply ("82, dark roast" → enjoyment=82 AND
        // roastLevel="Dark").
        m_aiManager->maybePersistBeanCorrectionFromReply(userMessage, priorAssistant, turnShotId);
    }

    addUserMessage(userMessage);
    sendRequest();

    emit historyChanged();
    return true;
}

void AIConversation::clearHistory()
{
    if (!m_storageKey.isEmpty()) {
        AppSettings settings;
        QString prefix = "ai/conversations/" + m_storageKey + "/";
        settings.remove(prefix + "systemPrompt");
        settings.remove(prefix + "messages");
        settings.remove(prefix + "timestamp");
    }

    m_messages = QJsonArray();
    m_unsyncedMessages = QJsonArray();
    m_systemPrompt.clear();
    m_lastResponse.clear();
    m_errorMessage.clear();

    emit historyChanged();
    emit canRetryChanged();
    emit savedConversationChanged();
    DIAG_DEBUG(AI, "AIConversation") << "History cleared for key:" << m_storageKey;
}

void AIConversation::resetInMemory()
{
    m_messages = QJsonArray();
    m_unsyncedMessages = QJsonArray();
    m_systemPrompt.clear();
    m_lastResponse.clear();
    m_errorMessage.clear();
    emit historyChanged();
    emit canRetryChanged();
}

void AIConversation::setStorageKey(const QString& key)
{
    m_storageKey = key;
}

void AIConversation::setContextLabel(const QString& label)
{
    m_contextLabel = label;
    emit contextLabelChanged();
}

void AIConversation::addUserMessage(const QString& message)
{
    QJsonObject msg;
    msg["role"] = "user";
    msg["content"] = message;
    // Apply the latched shotId (#1053) but do NOT consume it: the assistant
    // message that follows shares it, and addAssistantMessage clears it.
    if (m_pendingShotId != 0) {
        msg["shotId"] = static_cast<double>(m_pendingShotId);
    }
    m_messages.append(msg);
    m_unsyncedMessages.append(msg);
}

void AIConversation::addAssistantMessage(const QString& message,
                                          const std::optional<QJsonObject>& structuredNext)
{
    QJsonObject msg;
    msg["role"] = "assistant";
    msg["content"] = message;
    if (structuredNext.has_value()) {
        msg["structuredNext"] = *structuredNext;
    }
    if (m_pendingShotId != 0) {
        msg["shotId"] = static_cast<double>(m_pendingShotId);
        m_pendingShotId = 0;
    }
    m_messages.append(msg);
    m_unsyncedMessages.append(msg);
}

std::optional<QJsonObject> AIConversation::structuredNextForTurn(qsizetype index) const
{
    if (index < 0 || index >= m_messages.size()) return std::nullopt;
    const QJsonObject msg = m_messages.at(index).toObject();
    if (msg.value("role").toString() != QStringLiteral("assistant")) return std::nullopt;
    if (!msg.contains(QStringLiteral("structuredNext"))) return std::nullopt;
    const QJsonValue v = msg.value(QStringLiteral("structuredNext"));
    if (!v.isObject()) return std::nullopt;
    return v.toObject();
}

void AIConversation::setShotIdForCurrentTurn(qint64 shotId)
{
    m_pendingShotId = shotId;
    if (shotId == 0 || m_messages.isEmpty()) return;
    // Never a turn that has its answer: that would make old advice about this shot.
    QJsonObject turn = m_messages.last().toObject();
    if (turn.value("role").toString() != QStringLiteral("user")) return;
    turn["shotId"] = static_cast<double>(shotId);
    m_messages.replace(m_messages.size() - 1, turn);
}

QList<AIConversation::HistoricalAssistantTurn>
AIConversation::recentAssistantTurns(qsizetype max) const
{
    QList<HistoricalAssistantTurn> out;
    if (max <= 0) return out;
    for (qsizetype i = m_messages.size() - 1; i >= 0 && out.size() < max; --i) {
        const QJsonObject msg = m_messages.at(i).toObject();
        if (msg.value("role").toString() != QStringLiteral("assistant")) continue;
        const qint64 sid = static_cast<qint64>(msg.value("shotId").toDouble());
        if (sid == 0) continue;  // legacy or free-form turn
        if (!msg.contains(QStringLiteral("structuredNext"))) continue;
        const QJsonValue snVal = msg.value(QStringLiteral("structuredNext"));
        if (!snVal.isObject()) continue;
        out.append(HistoricalAssistantTurn{
            sid, msg.value("content").toString(), snVal.toObject()
        });
    }
    return out;
}

AIConversation::HistoricalAssistantTurn AIConversation::latestReply() const
{
    HistoricalAssistantTurn reply;
    bool found = false;
    for (qsizetype i = m_messages.size() - 1; i >= 0 && reply.shotId == 0; --i) {
        const QJsonObject msg = m_messages.at(i).toObject();
        if (!found) {
            if (msg.value("role").toString() != QStringLiteral("assistant"))
                continue;
            reply.content = msg.value("content").toString();
            reply.structuredNext = msg.value("structuredNext").toObject();
            found = true;
        }
        reply.shotId = msg.value("shotId").toInteger();
    }
    return reply;
}

QList<AIConversation::HistoricalAssistantTurn>
AIConversation::loadRecentAssistantTurnsForKey(const QString& storageKey, qsizetype max)
{
    QList<HistoricalAssistantTurn> out;
    if (storageKey.isEmpty() || max <= 0) return out;
    AppSettings settings;
    const QString prefix = QStringLiteral("ai/conversations/") + storageKey + QStringLiteral("/");
    const QByteArray raw = settings.value(prefix + "messages").toByteArray();
    if (raw.isEmpty()) return out;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return out;
    const QJsonArray arr = doc.array();
    for (qsizetype i = arr.size() - 1; i >= 0 && out.size() < max; --i) {
        const QJsonObject msg = arr.at(i).toObject();
        if (msg.value("role").toString() != QStringLiteral("assistant")) continue;
        const qint64 sid = static_cast<qint64>(msg.value("shotId").toDouble());
        if (sid == 0) continue;
        if (!msg.contains(QStringLiteral("structuredNext"))) continue;
        const QJsonValue snVal = msg.value(QStringLiteral("structuredNext"));
        if (!snVal.isObject()) continue;
        out.append(HistoricalAssistantTurn{
            sid, msg.value("content").toString(), snVal.toObject()
        });
    }
    return out;
}

void AIConversation::appendAssistantTurnForKey(
    const QString& storageKey,
    qint64 shotId,
    const QString& userPrompt,
    const QString& assistantResponse,
    const std::optional<QJsonObject>& structuredNext)
{
    if (storageKey.isEmpty()) return;
    AppSettings settings;
    const QString prefix = QStringLiteral("ai/conversations/") + storageKey + QStringLiteral("/");

    QJsonArray messages;
    const QByteArray raw = settings.value(prefix + "messages").toByteArray();
    if (!raw.isEmpty()) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error == QJsonParseError::NoError && doc.isArray()) {
            messages = doc.array();
        } else {
            DIAG_WARN(AI, "AIConversation") << "appendAssistantTurnForKey: existing messages "
                          "for key" << storageKey << "did not parse as JSON array — "
                          "appending to empty;" << err.errorString();
        }
    }

    QJsonObject userMsg;
    userMsg["role"] = QStringLiteral("user");
    userMsg["content"] = userPrompt;
    if (shotId != 0) userMsg["shotId"] = static_cast<double>(shotId);
    messages.append(userMsg);

    QJsonObject assistantMsg;
    assistantMsg["role"] = QStringLiteral("assistant");
    assistantMsg["content"] = assistantResponse;
    if (shotId != 0) assistantMsg["shotId"] = static_cast<double>(shotId);
    if (structuredNext.has_value()) assistantMsg["structuredNext"] = *structuredNext;
    messages.append(assistantMsg);

    settings.setValue(prefix + "messages",
        QJsonDocument(messages).toJson(QJsonDocument::Compact));
    settings.setValue(prefix + "timestamp",
        QDateTime::currentDateTime().toString(Qt::ISODate));
    // systemPrompt is not written: recentAdvice reads only `messages`.
}

// A null map clears every turn shotId.
static QJsonArray remapTurnShotIds(const QJsonArray& messages,
                                   const QHash<qint64, qint64>* shotIdMap,
                                   int& remapped, int& cleared)
{
    QJsonArray out;
    for (const QJsonValue& v : messages) {
        QJsonObject msg = v.toObject();
        if (!msg.contains(QStringLiteral("shotId"))) {
            // Free-form or pre-shotId turn; adding a key would invent linkage.
            out.append(msg);
            continue;
        }

        const qint64 srcId = static_cast<qint64>(msg.value(QStringLiteral("shotId")).toDouble());
        const qint64 destId = shotIdMap ? shotIdMap->value(srcId, 0) : 0;
        if (destId > 0) {
            msg[QStringLiteral("shotId")] = static_cast<double>(destId);
            remapped++;
        } else {
            // REMOVE rather than zero: omission is the documented null state.
            // Keeping srcId must not happen: ids only climb, so it would
            // eventually name an unrelated shot.
            msg.remove(QStringLiteral("shotId"));
            cleared++;
        }
        out.append(msg);
    }
    return out;
}

QJsonArray AIConversation::exportConversationsStatic(AppSettings& settings, const QString& onlyKey)
{
    QJsonArray result;
    const QByteArray rawIndex = settings.value(QStringLiteral("ai/conversations/index")).toByteArray();
    if (rawIndex.isEmpty()) return result;

    const QJsonDocument indexDoc = QJsonDocument::fromJson(rawIndex);
    if (!indexDoc.isArray()) return result;

    for (const QJsonValue& v : indexDoc.array()) {
        const QJsonObject entry = v.toObject();
        const QString key = entry.value(QStringLiteral("key")).toString();
        if (key.isEmpty() || (!onlyKey.isEmpty() && key != onlyKey)) continue;

        const QString prefix = QStringLiteral("ai/conversations/") + key + QStringLiteral("/");
        QJsonObject conv;
        conv[QStringLiteral("key")] = key;
        conv[QStringLiteral("beanBrand")] = entry.value(QStringLiteral("beanBrand")).toString();
        conv[QStringLiteral("beanType")] = entry.value(QStringLiteral("beanType")).toString();
        conv[QStringLiteral("profileName")] = entry.value(QStringLiteral("profileName")).toString();
        // `equipmentId` is what the importer re-keys through; `equipmentLabel`
        // keeps a restored thread nameable where package rows number differently.
        conv[QStringLiteral("equipmentId")] =
            entry.value(QStringLiteral("equipmentId")).toVariant().toLongLong();
        conv[QStringLiteral("equipmentLabel")] = entry.value(QStringLiteral("equipmentLabel")).toString();
        conv[QStringLiteral("indexTimestamp")] =
            entry.value(QStringLiteral("timestamp")).toVariant().toLongLong();
        conv[QStringLiteral("timestamp")] = settings.value(prefix + "timestamp").toString();
        conv[QStringLiteral("systemPrompt")] = settings.value(prefix + "systemPrompt").toString();
        conv[QStringLiteral("contextLabel")] = settings.value(prefix + "contextLabel").toString();

        const QByteArray messagesJson = settings.value(prefix + "messages").toByteArray();
        const QJsonDocument msgDoc = QJsonDocument::fromJson(messagesJson);
        if (!onlyKey.isEmpty() && !msgDoc.isArray()) return {};
        conv[QStringLiteral("messages")] = msgDoc.isArray() ? msgDoc.array() : QJsonArray();

        result.append(conv);
    }
    return result;
}

QString AIConversation::archivedConversationText(const QJsonObject& conversation, bool includeSystemPrompt)
{
    QString text = AIManager::ConversationEntry::fromJson(conversation).label()
        + QLatin1Char('\n') + conversation.value(QStringLiteral("timestamp")).toString()
        + QStringLiteral("\n\n");
    if (includeSystemPrompt && !conversation.value(QStringLiteral("systemPrompt")).toString().isEmpty())
        text += QStringLiteral("[System prompt]\n")
            + conversation.value(QStringLiteral("systemPrompt")).toString() + QStringLiteral("\n\n");
    for (const auto& value : conversation.value(QStringLiteral("messages")).toArray()) {
        const auto message = value.toObject();
        text += QLatin1Char('[') + message.value(QStringLiteral("role")).toString()
            + QStringLiteral("]\n") + message.value(QStringLiteral("content")).toString()
            + QStringLiteral("\n\n");
    }
    return text;
}

AIConversation::ImportTally AIConversation::importConversationsStatic(
    AppSettings& settings,
    const QJsonArray& conversations,
    const QHash<qint64, qint64>* shotIdMap,
    const QHash<qint64, qint64>* equipmentIdMap)
{
    ImportTally tally;
    if (conversations.isEmpty()) return tally;

    QJsonArray index;
    const QByteArray rawIndex = settings.value(QStringLiteral("ai/conversations/index")).toByteArray();
    if (!rawIndex.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(rawIndex);
        if (doc.isArray()) index = doc.array();
    }
    QSet<QString> existingKeys;
    for (const QJsonValue& v : index)
        existingKeys.insert(v.toObject().value(QStringLiteral("key")).toString());

    int skippedExisting = 0;
    int malformed = 0;
    for (const QJsonValue& val : conversations) {
        const QJsonObject conv = val.toObject();
        const QString srcKey = conv.value(QStringLiteral("key")).toString();
        // No key, or `messages` not an array: a damaged archive entry, which
        // would otherwise import as an EMPTY conversation.
        if (srcKey.isEmpty() || !conv.value(QStringLiteral("messages")).isArray()) {
            malformed++;
            continue;
        }

        const QString beanBrand = conv.value(QStringLiteral("beanBrand")).toString();
        const QString beanType = conv.value(QStringLiteral("beanType")).toString();
        const QString profileName = conv.value(QStringLiteral("profileName")).toString();
        const qint64 srcEquipmentId =
            conv.value(QStringLiteral("equipmentId")).toVariant().toLongLong();

        // A mismatch means the archive predates the package being part of the
        // key, so nothing on this device would ever open the thread.
        if (ConversationKey::derive(beanBrand, beanType, profileName, srcEquipmentId) != srcKey) {
            tally.refusedLegacyKey++;
            continue;
        }

        // 0 (the unpackaged pool) passes through; anything else must be in the
        // map. A miss is NOT demoted to 0, which would file a thread about one
        // basket under "no basket".
        qint64 destEquipmentId = 0;
        if (srcEquipmentId > 0) {
            destEquipmentId = equipmentIdMap ? equipmentIdMap->value(srcEquipmentId, 0) : 0;
            if (destEquipmentId <= 0) {
                tally.refusedNeedShots++;
                continue;
            }
        }

        const QString key =
            ConversationKey::derive(beanBrand, beanType, profileName, destEquipmentId);

        // Skipped WHOLE, never merged: this device's copy is the live one.
        if (existingKeys.contains(key)) {
            skippedExisting++;
            continue;
        }

        const QJsonArray messages = remapTurnShotIds(
            conv.value(QStringLiteral("messages")).toArray(), shotIdMap,
            tally.turnsRemapped, tally.turnsCleared);

        const QString prefix = QStringLiteral("ai/conversations/") + key + QStringLiteral("/");
        settings.setValue(prefix + "systemPrompt", conv.value(QStringLiteral("systemPrompt")).toString());
        settings.setValue(prefix + "messages", QJsonDocument(messages).toJson(QJsonDocument::Compact));
        settings.setValue(prefix + "timestamp", conv.value(QStringLiteral("timestamp")).toString());
        settings.setValue(prefix + "contextLabel", conv.value(QStringLiteral("contextLabel")).toString());

        QJsonObject entry;
        entry[QStringLiteral("key")] = key;
        entry[QStringLiteral("beanBrand")] = beanBrand;
        entry[QStringLiteral("beanType")] = beanType;
        entry[QStringLiteral("profileName")] = profileName;
        // The DESTINATION package id, so the entry agrees with its key.
        entry[QStringLiteral("equipmentId")] = destEquipmentId;
        entry[QStringLiteral("equipmentLabel")] = conv.value(QStringLiteral("equipmentLabel")).toString();
        entry[QStringLiteral("timestamp")] = conv.value(QStringLiteral("indexTimestamp")).toVariant().toLongLong();
        index.append(entry);
        existingKeys.insert(key);
        tally.conversationsImported++;
    }

    if (tally.conversationsImported > 0) {
        settings.setValue(QStringLiteral("ai/conversations/index"),
                          QJsonDocument(index).toJson(QJsonDocument::Compact));
    }

    DIAG_DEBUG(AI, "AIConversation") << "importConversationsStatic:" << tally.conversationsImported
             << "conversation(s) imported," << skippedExisting
             << "already present," << malformed << "malformed," << tally.refusedLegacyKey
             << "keyed before equipment," << tally.refusedNeedShots
             << "naming a package that did not come across;"
             << tally.turnsRemapped << "shot reference(s) remapped," << tally.turnsCleared
             << "cleared"
             << (shotIdMap ? "" : "(no shot import accompanied them — all ids cleared)");
    return tally;
}

// A count argument rather than a Qt plural form: "%n" needs a QTranslator and
// this app installs none, so it would render literally.
static QString noteLine(TranslationManager* tm, const char* key, const char* fallback, qsizetype n)
{
    const QString text = tm ? tm->translateString(QString::fromUtf8(key),
                                                  QString::fromUtf8(fallback))
                            : QString::fromUtf8(fallback);
    return text.arg(n);
}

QString AIConversation::importHeldBackNote(qsizetype count, TranslationManager* tm)
{
    if (count <= 0) return QString();
    return noteLine(tm, "import.conversations.heldBack",
                    "%1 conversations were not imported, because the shot history they refer "
                    "to could not be. Run the import again — importing them now would leave "
                    "them with no shots to point at.",
                    count);
}

QString AIConversation::importRefusalNote(const ImportTally& tally, TranslationManager* tm)
{
    QStringList parts;
    if (tally.refusedNeedShots > 0) {
        parts << noteLine(tm, "import.conversations.refusedNeedShots",
                     "%1 conversations could not be matched to this device's equipment. "
                     "Import the shots as well — that is what carries the grinder and "
                     "basket across.",
                     tally.refusedNeedShots);
    }
    if (tally.refusedLegacyKey > 0) {
        parts << noteLine(tm, "import.conversations.refusedLegacyKey",
                     "%1 conversations were saved before threads were kept per equipment "
                     "set and can no longer be reopened.",
                     tally.refusedLegacyKey);
    }
    return parts.join(QStringLiteral(" "));
}

int AIConversation::dropUnresolvableShotIds(QJsonArray& messages,
                                            const QSet<qint64>& existingShotIds)
{
    int dropped = 0;
    for (qsizetype i = 0; i < messages.size(); ++i) {
        QJsonObject msg = messages.at(i).toObject();
        if (!msg.contains(QStringLiteral("shotId"))) continue;
        const qint64 id = static_cast<qint64>(msg.value(QStringLiteral("shotId")).toDouble());
        if (id > 0 && existingShotIds.contains(id)) continue;
        msg.remove(QStringLiteral("shotId"));
        messages.replace(i, msg);
        dropped++;
    }
    return dropped;
}

bool AIConversation::dropUnansweredQuestion(QJsonArray& messages)
{
    if (messages.isEmpty()
        || messages.last().toObject().value("role").toString() != QStringLiteral("user"))
        return false;
    messages.removeLast();
    return true;
}

void AIConversation::sendRequest()
{
    if (!m_aiManager || !m_aiManager->isConfigured()) {
        AIOperationLog::begin(QStringLiteral("advisorConversation"), false, 0, m_pendingShotId)
            ->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        m_errorMessage = tr_("ai.error.notConfigured", "AI not configured");
        emit errorOccurred(m_errorMessage);
        return;
    }

    m_busy = true;
    emit busyChanged();
    emit canRetryChanged();

    trimHistory();

    DIAG_DEBUG(AI, "AIConversation") << "Sending request with" << m_messages.size() << "messages";
    m_aiManager->analyzeConversation(this, m_systemPrompt, m_messages, m_pendingShotId);
}

void AIConversation::onAnalysisComplete(const QString& response)
{
    if (!m_busy) return;  // Not our request

    m_busy = false;
    m_lastResponse = response;

    // The trailing fenced ```json `nextShot` block (#1054), persisted so
    // recentAdvice (#1053) need not re-parse prose.
    addAssistantMessage(response, AIManager::parseStructuredNext(response));

    saveToStorage();

    emit busyChanged();
    emit historyChanged();
    emit canRetryChanged();
    emit responseReceived(response);

    DIAG_DEBUG(AI, "AIConversation") << "Response received, history now has" << m_messages.size() << "messages";
}

void AIConversation::onAnalysisFailed(const QString& error)
{
    if (!m_busy) return;  // Not our request

    m_busy = false;
    m_errorMessage = error;

    // The failed user turn stays in history for retry (add-ai-advisor-retry);
    // saveToStorage leaves it out.
    emit busyChanged();
    emit historyChanged();
    emit canRetryChanged();
    emit errorOccurred(error);

    // AIManager owns the safe terminal diagnostic; never repeat remote error prose here.
}

bool AIConversation::canRetry() const
{
    if (m_busy || m_messages.isEmpty())
        return false;
    return m_messages.last().toObject().value("role").toString() == QStringLiteral("user");
}

void AIConversation::retry()
{
    if (!canRetry()) {
        DIAG_DEBUG(AI, "AIConversation") << "retry ignored — no pending failed turn (busy:" << m_busy
                 << "messages:" << m_messages.size() << ")";
        return;
    }

    // The capture hooks already fired when the turn was first submitted.
    m_errorMessage.clear();
    emit errorOccurred(m_errorMessage);
    sendRequest();
}

QString AIConversation::getConversationText() const
{
    QString text;

    for (int i = 0; i < m_messages.size(); i++) {
        QJsonObject msg = m_messages[i].toObject();
        QString role = msg["role"].toString();
        QString content = msg["content"].toString();

        if (i > 0) text += "\n\n---\n\n";

        if (role == "user") {
            QJsonParseError perr{};
            const QJsonDocument pdoc = QJsonDocument::fromJson(content.toUtf8(), &perr);
            if (perr.error == QJsonParseError::NoError && pdoc.isObject()) {
                const QJsonObject turn = pdoc.object();
                const QString label = turn.value(QStringLiteral("shotLabel")).toString();
                const QString question = turn.value(QStringLiteral("question")).toString();
                const QString bev = turn.value(QStringLiteral("shot")).toObject()
                                        .value(QStringLiteral("beverageType")).toString();
                const bool isFilter =
                    bev.compare(QLatin1String("filter"), Qt::CaseInsensitive) == 0
                    || bev.compare(QLatin1String("pourover"), Qt::CaseInsensitive) == 0;
                if (!label.isEmpty())
                    text += isFilter ? "**[Coffee " + label + "]**" : "**[Shot " + label + "]**";
                else
                    text += isFilter ? "**[Coffee Data]**" : "**[Shot Data]**";
                if (!question.isEmpty()) text += "\n**You:** " + question;
            } else {
                // A free-form follow-up with no shot attached is sent as plain text.
                text += "**You:** " + content;
            }
        } else if (role == "assistant") {
            text += "**" + providerName() + ":** " + stripStructuredNextBlock(content);
        }
    }

    return text;
}

namespace {

// The fields of a stored advisor turn that ShotComparison diffs. Turns keep the
// shot payload, not the shot row, so this reads the same keys extractShotFields
// does: per-shot values on `shot`, the setup on `currentBean`.
ShotProjection projectionFromPayload(const QString& content)
{
    ShotProjection p;
    const QJsonObject obj = QJsonDocument::fromJson(content.toUtf8()).object();
    const QJsonObject shot = obj.value(QStringLiteral("shot")).toObject();
    const QJsonObject bean = obj.value(QStringLiteral("currentBean")).toObject();
    const QJsonObject profile = obj.value(QStringLiteral("profile")).toObject();
    auto pick = [&](const char* shotKey, const char* beanKey) {
        const QString k = QLatin1String(shotKey);
        return shot.contains(k) ? shot.value(k) : bean.value(QLatin1String(beanKey));
    };
    p.doseWeightG = pick("doseG", "doseWeightG").toDouble();
    p.finalWeightG = shot.value(QStringLiteral("yieldG")).toDouble();
    p.durationSec = shot.value(QStringLiteral("durationSec")).toDouble();
    p.enjoyment0to100 = shot.value(QStringLiteral("enjoyment0to100")).toInt();
    p.grinderSetting = pick("grinderSetting", "grinderSetting").toString();
    p.rpm = pick("rpm", "rpm").toInt();
    // buildCurrentProfileBlock: the target, and the brew temperature (the override
    // when one was set, else the profile's).
    p.targetWeightG = profile.value(QStringLiteral("targetWeightG")).toDouble();
    p.temperatureOverrideC = profile.value(QStringLiteral("targetTemperatureC")).toDouble();
    p.grinderBrand = bean.value(QStringLiteral("grinderBrand")).toString();
    p.grinderModel = bean.value(QStringLiteral("grinderModel")).toString();
    p.grinderBurrs = bean.value(QStringLiteral("grinderBurrs")).toString();
    return p;
}

} // namespace

QJsonObject AIConversation::changesFromPreviousShot(const QString& shotLabel,
                                                    const QString& shotPayload) const
{
    const PreviousShotInfo prev = findPreviousShot(shotLabel);
    if (prev.content.isEmpty() || prev.shotLabel.isEmpty()) return QJsonObject();

    // Stored turns in the old prose shape were cleared in 2.0.4.
    //
    // Equipment never shows as a change: the conversation key holds the package
    // id, so both turns share it. The grinder identity is read only so the grind
    // Δ knows both settings are on one dial.
    const ShotProjection curr = projectionFromPayload(shotPayload);
    const ShotProjection prevShot = projectionFromPayload(prev.content);
    const QJsonObject changes = ShotComparison::pairChanges(prevShot, curr);

    // About INPUTS only; the outcomes moving is the shot's answer.
    QJsonObject out;
    out["comparedToShot"] = prev.shotLabel;
    out["changes"] = changes;
    out["anyChange"] = changes.contains(QStringLiteral("inputs"));
    return out;
}

QString AIConversation::multiShotSystemPrompt(const QString& beverageType, const QString& profileTitle,
                                               const QString& profileType, const QString& profileKbId)
{
    QString base = ShotSummarizer::shotAnalysisSystemPrompt(beverageType, profileTitle, profileType, profileKbId);
    base += QStringLiteral(
        "\n\n## Multi-Shot Context\n\n"
        "You are helping the user dial in across multiple shots in a single session. "
        "Track progress across shots and reference previous attempts to identify trends. "
        "Keep advice to ONE specific change per shot — don't overload with multiple adjustments.");
    return base;
}

QString AIConversation::stripStructuredNextBlock(const QString& content)
{
    // The trailing ```json block is stored as structuredNext; it must not
    // appear in the displayed conversation text.
    QList<qsizetype> fences;
    qsizetype pos = 0;
    while (true) {
        pos = content.indexOf(QStringLiteral("```"), pos);
        if (pos < 0) break;
        fences.append(pos);
        pos += 3;
    }
    if (fences.size() < 2) return content;

    const qsizetype openerStart = fences.at(fences.size() - 2);
    const qsizetype closerStart = fences.at(fences.size() - 1);

    for (qsizetype i = closerStart + 3; i < content.size(); ++i) {
        if (!content[i].isSpace()) return content;
    }

    const qsizetype tagStart = openerStart + 3;
    const qsizetype nl = content.indexOf(QLatin1Char('\n'), tagStart);
    if (nl < 0 || nl >= closerStart) return content;
    if (content.mid(tagStart, nl - tagStart).trimmed().compare(QStringLiteral("json"), Qt::CaseInsensitive) != 0)
        return content;

    return content.left(openerStart).trimmed();
}

AIConversation::ShotFields AIConversation::extractShotFields(const QString& content)
{
    // Every stored user turn is one JSON object; prose-wrapped turns were
    // cleared in 2.0.4.
    ShotFields fields;

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(content.toUtf8(), &err);
    if (err.error == QJsonParseError::NoError && doc.isObject()) {
        {
            const QJsonObject obj = doc.object();
            fields.shotLabel = obj.value(QStringLiteral("shotLabel")).toString();
            const QJsonObject shot = obj.value(QStringLiteral("shot")).toObject();
            const QJsonObject currentBean = obj.value(QStringLiteral("currentBean")).toObject();
            const QJsonObject profile = obj.value(QStringLiteral("profile")).toObject();

            // Fixed precision ("18.0" / "36.0" / "30.0") so summaries read
            // "18.0g→36.0g".
            auto fmtNum = [](double v, int prec) {
                return QString::number(v, 'f', prec);
            };
            if (shot.contains(QStringLiteral("doseG")))
                fields.doseG = fmtNum(shot.value(QStringLiteral("doseG")).toDouble(), 1);
            else if (currentBean.contains(QStringLiteral("doseWeightG")))
                fields.doseG = fmtNum(currentBean.value(QStringLiteral("doseWeightG")).toDouble(), 1);

            if (shot.contains(QStringLiteral("yieldG")))
                fields.yieldG = fmtNum(shot.value(QStringLiteral("yieldG")).toDouble(), 1);
            if (shot.contains(QStringLiteral("durationSec")))
                fields.durationSec = fmtNum(shot.value(QStringLiteral("durationSec")).toDouble(), 0);
            if (shot.contains(QStringLiteral("enjoyment0to100")))
                fields.score = QString::number(shot.value(QStringLiteral("enjoyment0to100")).toInt());
            if (shot.contains(QStringLiteral("notes")))
                fields.notes = shot.value(QStringLiteral("notes")).toString();

            const QString gb = currentBean.value(QStringLiteral("grinderBrand")).toString();
            const QString gm = currentBean.value(QStringLiteral("grinderModel")).toString();
            const QString gbur = currentBean.value(QStringLiteral("grinderBurrs")).toString();
            const QString gs = shot.contains(QStringLiteral("grinderSetting"))
                ? shot.value(QStringLiteral("grinderSetting")).toString()
                : currentBean.value(QStringLiteral("grinderSetting")).toString();
            // RPM is folded in so an RPM-only move registers as a grinder change.
            const int rpm = shot.contains(QStringLiteral("rpm"))
                ? shot.value(QStringLiteral("rpm")).toInt()
                : currentBean.value(QStringLiteral("rpm")).toInt();
            QString grinder;
            if (!gb.isEmpty() && !gm.isEmpty())
                grinder = gb + QLatin1Char(' ') + gm;
            else if (!gb.isEmpty())
                grinder = gb;
            else
                grinder = gm;
            if (!gbur.isEmpty()) grinder += QStringLiteral(" with ") + gbur;
            if (!gs.isEmpty()) grinder += QStringLiteral(" @ ") + gs;
            if (rpm > 0) grinder += QStringLiteral(" ") + QString::number(rpm) + QStringLiteral(" RPM");
            fields.grinder = grinder;

            fields.profileTitle = profile.value(QStringLiteral("title")).toString();

            // Detector flags: read by stable `kind` from
            // `shot.detectorObservations[]` (#1037), the enum
            // ShotAnalysis::analyzeShot sets, so rewording `text` is safe.
            // Fallbacks: entries without `kind` (pre-#1037) substring-match
            // their `text`; envelopes without the array match the
            // `shotAnalysis` prose. Needles are case-insensitive.
            auto kindIsChanneling = [](const QString& kind) {
                return kind == QStringLiteral("channeling_sustained")
                    || kind == QStringLiteral("channeling_transient");
            };
            auto containsChannelingText = [](const QString& s) {
                return s.contains(QStringLiteral("channeling detected"),
                                  Qt::CaseInsensitive);
            };
            const QJsonArray observations = shot.value(
                QStringLiteral("detectorObservations")).toArray();
            if (!observations.isEmpty()) {
                for (const QJsonValue& v : observations) {
                    const QJsonObject obs = v.toObject();
                    const QString kind = obs.value(QStringLiteral("kind")).toString();
                    const QString text = obs.value(QStringLiteral("text")).toString();
                    if (!kind.isEmpty()) {
                        if (kindIsChanneling(kind))
                            fields.channelingDetected = true;
                    } else {
                        if (containsChannelingText(text))
                            fields.channelingDetected = true;
                    }
                }
            } else {
                const QString prose = obj.value(QStringLiteral("shotAnalysis")).toString();
                fields.channelingDetected = containsChannelingText(prose);
            }

            return fields;
        }
    }
    return fields;
}

AIConversation::PreviousShotInfo AIConversation::findPreviousShot(const QString& excludeLabel) const
{
    // The excluded label keeps a shot from diffing against itself.
    for (qsizetype i = m_messages.size() - 1; i >= 0; i--) {
        const QJsonObject msg = m_messages[i].toObject();
        if (msg["role"].toString() != "user") continue;
        const QString content = msg["content"].toString();
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(content.toUtf8(), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) continue;
        const QString label = doc.object().value(QStringLiteral("shotLabel")).toString();
        if (label.isEmpty()) continue;
        if (!excludeLabel.isEmpty() && label == excludeLabel) continue;
        return { content, label };
    }
    return {};
}

void AIConversation::saveToStorage()
{
    if (m_storageKey.isEmpty()) {
        if (!m_messages.isEmpty())
            DIAG_WARN(AI, "AIConversation") << "saveToStorage: storage key is empty but conversation has" << m_messages.size() << "messages — data not saved";
        return;
    }

    // Closing the window saves too, and a failed question may still be replaced by another one.
    const QJsonValue lastMessage = m_messages.last();
    const bool unanswered = dropUnansweredQuestion(m_messages);
    dropUnansweredQuestion(m_unsyncedMessages);

    AppSettings settings;
    QString prefix = "ai/conversations/" + m_storageKey + "/";

    // appendAssistantTurnForKey (MCP ai_advisor_invoke) may have appended to
    // this key since we last synced. Disk should hold m_messages minus our
    // unsynced additions; if it holds MORE, splice our pending messages onto
    // the disk copy instead of erasing the other writer's turns
    // (fix-multishot-advice-tracking).
    QJsonArray toWrite = m_messages;
    const qsizetype expectedPriorSize = m_messages.size() - m_unsyncedMessages.size();
    const QByteArray onDiskRaw = settings.value(prefix + "messages").toByteArray();
    if (!onDiskRaw.isEmpty()) {
        QJsonParseError err{};
        const QJsonDocument onDiskDoc = QJsonDocument::fromJson(onDiskRaw, &err);
        if (err.error == QJsonParseError::NoError && onDiskDoc.isArray()) {
            QJsonArray onDisk = onDiskDoc.array();
            dropUnansweredQuestion(onDisk);  // saved by versions up to 2.2.3
            if (onDisk.size() > expectedPriorSize) {
                QJsonArray merged = onDisk;
                for (const QJsonValue& v : std::as_const(m_unsyncedMessages))
                    merged.append(v);
                toWrite = merged;
                // The disk copy predates this session's stale-id repair, so
                // re-apply the drop or the forgotten ids come straight back.
                if (!m_forgottenShotIds.isEmpty()) {
                    for (qsizetype i = 0; i < toWrite.size(); ++i) {
                        QJsonObject msg = toWrite.at(i).toObject();
                        if (!msg.contains(QStringLiteral("shotId"))) continue;
                        const qint64 id = static_cast<qint64>(
                            msg.value(QStringLiteral("shotId")).toDouble());
                        if (!m_forgottenShotIds.contains(id)) continue;
                        msg.remove(QStringLiteral("shotId"));
                        toWrite[i] = msg;
                    }
                }
                DIAG_DEBUG(AI, "AIConversation") << "saveToStorage: reconciled" << (onDisk.size() - expectedPriorSize)
                          << "message(s) appended by another writer for key:" << m_storageKey;
            }
        }
    }

    settings.setValue(prefix + "systemPrompt", m_systemPrompt);

    settings.setValue(prefix + "messages", QJsonDocument(toWrite).toJson(QJsonDocument::Compact));

    settings.setValue(prefix + "timestamp", QDateTime::currentDateTime().toString(Qt::ISODate));
    m_unsyncedMessages = QJsonArray();
    // Adopt the reconciled array only when it differs, so trimHistory()'s
    // compaction survives the common path.
    if (toWrite.size() != m_messages.size())
        m_messages = toWrite;
    if (unanswered) {
        m_messages.append(lastMessage);
        m_unsyncedMessages.append(lastMessage);
    }

    emit savedConversationChanged();
    DIAG_DEBUG(AI, "AIConversation") << "Saved conversation with" << m_messages.size() << "messages to key:" << m_storageKey;
}

void AIConversation::repairStaleTurnShotIds()
{
    // Stale source-database ids would otherwise let the write-back path act on
    // an unrelated shot; this also catches a shot the user deleted. NOT
    // undoable: the next save (a follow-up, or AIManager::switchConversationFor)
    // persists the drop, which is why the nullopt case below leaves data alone.
    if (m_messages.isEmpty() || !m_aiManager || !m_aiManager->shotHistoryStorage()) {
        // setShotHistoryStorage calls back here when it can. Logged because
        // this is the branch that fires in production.
        if (!m_messages.isEmpty()) {
            DIAG_DEBUG(AI, "AIConversation") << "repairStaleTurnShotIds: no shot storage yet for key"
                     << m_storageKey << "- deferring until it is wired";
        }
        return;
    }

    QSet<qint64> referenced;
    for (const QJsonValue& v : std::as_const(m_messages)) {
        const QJsonObject msg = v.toObject();
        if (!msg.contains(QStringLiteral("shotId"))) continue;
        const qint64 id = static_cast<qint64>(msg.value(QStringLiteral("shotId")).toDouble());
        if (id > 0) referenced.insert(id);
    }
    if (referenced.isEmpty()) return;

    const std::optional<QSet<qint64>> live =
        m_aiManager->shotHistoryStorage()->existingShotIds(referenced);
    if (!live) {
        // Could not answer (not-ready database or failed query). Deleting here
        // would let one transient SQLITE_BUSY strip every advisor-to-shot link
        // permanently at the next save.
        DIAG_WARN(AI, "AIConversation") << "repairStaleTurnShotIds: could not check turn shot"
                   << "references for key" << m_storageKey << "- leaving them as they are";
        return;
    }

    // Before `referenced` is reduced to the unresolvable ones below.
    const qsizetype checked = referenced.size();

    // Remembered so saveToStorage can re-apply the drop to another writer's
    // on-disk copy.
    for (qint64 id : std::as_const(*live)) referenced.remove(id);
    m_forgottenShotIds.unite(referenced);

    const int dropped = dropUnresolvableShotIds(m_messages, *live);
    if (dropped > 0) {
        DIAG_DEBUG(AI, "AIConversation") << "repairStaleTurnShotIds: dropped" << dropped
                 << "turn shot reference(s) that name no existing shot, for key"
                 << m_storageKey;
    } else {
        // Without this line a clean outcome is indistinguishable in a log from
        // the check never having run.
        DIAG_DEBUG(AI, "AIConversation") << "repairStaleTurnShotIds: all" << checked
                 << "distinct turn shot reference(s) resolve, for key" << m_storageKey;
    }
}

void AIConversation::loadFromStorage()
{
    if (m_storageKey.isEmpty()) return;

    AppSettings settings;
    QString prefix = "ai/conversations/" + m_storageKey + "/";

    m_systemPrompt = settings.value(prefix + "systemPrompt").toString();

    QByteArray messagesJson = settings.value(prefix + "messages").toByteArray();
    m_messages = QJsonArray();
    if (!messagesJson.isEmpty()) {
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(messagesJson, &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            DIAG_WARN(AI, "AIConversation") << "loadFromStorage: JSON parse error for key" << m_storageKey
                        << ":" << parseError.errorString();
            m_errorMessage = tr_("ai.error.loadHistoryFailed", "Could not load conversation history");
            emit errorOccurred(m_errorMessage);
        } else if (doc.isArray()) {
            m_messages = doc.array();
        } else {
            DIAG_WARN(AI, "AIConversation") << "loadFromStorage: Expected JSON array but got"
                        << (doc.isObject() ? "object" : "other") << "for key" << m_storageKey;
        }
    }

    repairStaleTurnShotIds();

    m_lastResponse.clear();
    for (qsizetype i = m_messages.size() - 1; i >= 0; i--) {
        QJsonObject msg = m_messages[i].toObject();
        if (msg["role"].toString() == "assistant") {
            m_lastResponse = msg["content"].toString();
            break;
        }
    }
    m_unsyncedMessages = QJsonArray();

    emit historyChanged();
    emit canRetryChanged();
    emit savedConversationChanged();
    DIAG_DEBUG(AI, "AIConversation") << "Loaded conversation with" << m_messages.size() << "messages from key:" << m_storageKey;
}

bool AIConversation::hasSavedConversation() const
{
    if (m_storageKey.isEmpty()) return false;

    AppSettings settings;
    QString prefix = "ai/conversations/" + m_storageKey + "/";
    QByteArray messagesJson = settings.value(prefix + "messages").toByteArray();
    if (messagesJson.isEmpty()) return false;

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(messagesJson, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        DIAG_WARN(AI, "AIConversation") << "hasSavedConversation: corrupted data for key" << m_storageKey;
        return false;
    }
    return doc.isArray() && !doc.array().isEmpty();
}

void AIConversation::trimHistory()
{
    int maxVerbatim = MAX_VERBATIM_PAIRS * 2 + 1;
    if (m_messages.size() <= maxVerbatim) return;

    int oldCount = static_cast<int>(m_messages.size()) - maxVerbatim;
    // Ensure oldCount lands on a pair boundary (even index) so verbatim
    // messages start with a user message — required for Gemini role alternation
    if (oldCount % 2 != 0) {
        oldCount++;
    }
    if (oldCount >= static_cast<int>(m_messages.size())) return;

    // The summary turn built below, as a later trim finds it.
    static const QRegularExpression earlierSummaryRe(
        QStringLiteral("\\A(?:Previous shots summary:\\n(.*?))?\\n?"
                       "(?:\\((\\d+) earlier follow-up message\\(s\\) omitted for brevity\\))?\\z"),
        QRegularExpression::DotMatchesEverythingOption);
    QStringList summaries;
    int droppedFollowUps = 0;
    qint64 lastShotId = 0;

    for (int i = 0; i < oldCount; i++) {
        QJsonObject msg = m_messages[i].toObject();
        if (msg.contains(QStringLiteral("shotId")))
            lastShotId = msg.value(QStringLiteral("shotId")).toInteger();
        if (msg["role"].toString() == "user") {
            QString content = msg["content"].toString();
            const QRegularExpressionMatch earlier = earlierSummaryRe.match(content);
            if (earlier.hasMatch()) {
                if (!earlier.captured(1).isEmpty())
                    summaries.append(earlier.captured(1));
                droppedFollowUps += earlier.captured(2).toInt();
                continue;
            }
            QString summary = summarizeShotMessage(content);
            if (!summary.isEmpty()) {
                if (i + 1 < oldCount) {
                    QJsonObject nextMsg = m_messages[i + 1].toObject();
                    if (nextMsg["role"].toString() == "assistant") {
                        QString advice = summarizeAdvice(nextMsg["content"].toString());
                        if (!advice.isEmpty()) {
                            summary += " → Advice: " + advice;
                        }
                    }
                }
                summaries.append(summary);
            } else {
                // A turn that carried a shot but produced no summary means the
                // payload shape moved without this code following it.
                if (content.trimmed().startsWith(QLatin1Char('{'))
                    && content.contains(QStringLiteral("\"shotLabel\""))) {
                    DIAG_WARN(AI, "AIConversation") << "trimHistory: Shot message could not be summarized, payload may have changed shape";
                }
                droppedFollowUps++;
            }
        }
    }

    QJsonArray trimmed;

    if (!summaries.isEmpty() || droppedFollowUps > 0) {
        QString summaryContent;
        if (!summaries.isEmpty()) {
            summaryContent = "Previous shots summary:\n" + summaries.join("\n");
        }
        if (droppedFollowUps > 0) {
            if (!summaryContent.isEmpty()) summaryContent += "\n";
            summaryContent += QString("(%1 earlier follow-up message(s) omitted for brevity)").arg(droppedFollowUps);
        }

        QJsonObject summaryMsg;
        summaryMsg["role"] = QString("user");
        summaryMsg["content"] = summaryContent;
        // Continue Chat's follow-ups are about the last shot named before them; see latestReply().
        if (lastShotId != 0)
            summaryMsg["shotId"] = static_cast<double>(lastShotId);
        trimmed.append(summaryMsg);

        QJsonObject ackMsg;
        ackMsg["role"] = QString("assistant");
        ackMsg["content"] = QString("Got it, I have context from your previous shots and messages. Let's continue.");
        trimmed.append(ackMsg);
    }

    for (int i = oldCount; i < m_messages.size(); i++) {
        trimmed.append(m_messages[i]);
    }

    int removed = static_cast<int>(m_messages.size()) - static_cast<int>(trimmed.size());
    m_messages = trimmed;

    if (removed > 0) {
        DIAG_DEBUG(AI, "AIConversation") << "Trimmed history, removed" << removed << "messages,"
                 << summaries.size() << "shots summarized," << m_messages.size() << "messages remaining";
    }
}

QString AIConversation::summarizeShotMessage(const QString& content)
{
    // An empty label means a free-form follow-up.
    const ShotFields fields = extractShotFields(content);
    if (fields.shotLabel.isEmpty()) return QString();

    QString summary = "- Shot";
    if (!fields.shotLabel.isEmpty()) summary += " (" + fields.shotLabel + ")";
    summary += ":";
    if (!fields.profileTitle.isEmpty()) summary += " \"" + fields.profileTitle + "\"";
    if (!fields.doseG.isEmpty() && !fields.yieldG.isEmpty())
        summary += " " + fields.doseG + "g\u2192" + fields.yieldG + "g";
    if (!fields.durationSec.isEmpty()) summary += ", " + fields.durationSec + "s";
    if (!fields.grinder.isEmpty()) {
        QString truncGrinder = fields.grinder.length() > 30
            ? fields.grinder.left(27) + "..." : fields.grinder;
        summary += ", " + truncGrinder;
    }
    if (!fields.score.isEmpty()) summary += ", " + fields.score + "/100";
    if (!fields.notes.isEmpty()) {
        QString truncated = fields.notes.length() > 40
            ? fields.notes.left(37) + "..." : fields.notes;
        summary += ", \"" + truncated + "\"";
    }
    if (fields.channelingDetected) summary += " [channeling]";

    return summary;
}

QString AIConversation::summarizeAdvice(const QString& response)
{
    static const QRegularExpression recRe("(?:^|\\n)\\s*(?:[-•*]\\s*)?(?:Try|Adjust|Grind|Increase|Decrease|Lower|Raise|Change|Move|Use|Reduce|Extend|Shorten)\\s[^\\n]{5,}",
                                          QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = recRe.match(response);
    if (m.hasMatch()) {
        QString advice = m.captured(0).trimmed();
        if (advice.startsWith('-') || advice.startsWith(QChar(0x2022)) || advice.startsWith('*')) {
            advice = advice.mid(1).trimmed();
        }
        if (advice.length() > 80) advice = advice.left(77) + "...";
        return advice;
    }

    return QString();
}
