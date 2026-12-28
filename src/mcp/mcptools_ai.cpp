// MCP tool for the AI advisor: asks the selected provider about a shot, and reads the saved
// conversations.

#include "mcpshotloader.h"
#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../ai/aiconversation.h"
#include "../ai/aimanager.h"
#include "../ai/aiprovider.h"
#include "../ai/dialing_blocks.h"
#include "../ai/shotsummarizer.h"

#include <QPointer>
#include <QTimer>

QVector<McpToolAction> aiConversationActions(AIManager* aiManager);

namespace {

// Hard cap on a single advisor call, outlasting the slowest provider's own
// timeout: cloud providers cap at 60s (AIProvider::ANALYSIS_TIMEOUT_MS),
// OllamaProvider at 120s (LOCAL_ANALYSIS_TIMEOUT_MS); 135s adds a buffer.
constexpr int kAdvisorMcpTimeoutMs = 135 * 1000;

// Why the advisor cannot be asked now; empty when it can.
QString notReady(const AIManager* ai)
{
    if (!ai->isConfigured())
        return QStringLiteral("AI provider not configured. Set provider + API key in app settings first.");
    if (ai->isAnalyzing())
        return QStringLiteral("AI advisor busy with another request — try again in a moment.");
    return {};
}

void askProvider(AIManager* ai, const ShotProjection& shot, const QString& systemPrompt, const QString& userPrompt,
                 const McpRespond& respond)
{
    // `done` guards against double-fire (the provider's own
    // timeout racing ours). The QTimer is parented to AIManager
    // for shutdown, but finalize() deletes it so per-call timers
    // don't accumulate as AIManager children.
    const auto operation = AIOperationLog::begin(QStringLiteral("advisor"), false, 0, shot.id);
    struct CallState {
        bool done = false;
        QMetaObject::Connection successConn;
        QMetaObject::Connection errorConn;
        QMetaObject::Connection timeoutConn;
        QMetaObject::Connection destroyedConn;
        QTimer* timeout = nullptr;
        qint64 startMs = 0;
    };
    auto* state = new CallState();
    state->startMs = QDateTime::currentMSecsSinceEpoch();
    state->timeout = new QTimer(ai);
    state->timeout->setSingleShot(true);
    state->timeout->setInterval(kAdvisorMcpTimeoutMs);

    const QString providerId = ai->selectedProvider();
    const QString modelName = ai->currentModelName();
    QPointer<AIManager> aiPtrInner(ai);

    auto finalize = [state, operation, aiPtrInner, providerId, modelName,
                     systemPrompt, userPrompt, shotId = shot.id, respond](
                        const QJsonObject& body) {
        if (state->done) return;
        state->done = true;
        operation->finish(QStringLiteral("superseded"), QStringLiteral("consumerStoppedWaiting"));
        if (aiPtrInner) {
            QObject::disconnect(state->successConn);
            QObject::disconnect(state->errorConn);
            QObject::disconnect(state->timeoutConn);
            QObject::disconnect(state->destroyedConn);
        }
        if (state->timeout) {
            state->timeout->stop();
            state->timeout->deleteLater();
        }
        const qint64 latencyMs = QDateTime::currentMSecsSinceEpoch() - state->startMs;

        QJsonObject result = body;
        result["shotId"] = shotId;
        result["provider"] = providerId;
        result["model"] = modelName;
        result["latencyMs"] = static_cast<double>(latencyMs);
        result["systemPromptUsed"] = systemPrompt;
        result["userPromptUsed"] = userPrompt;
        respond(result);

        delete state;
    };

    state->successConn = QObject::connect(ai, &AIManager::recommendationReceived,
        ai, [finalize, aiPtrInner, shot, userPrompt](
                const QString& response) {
            // The trailing structured `nextShot` block (#1054),
            // absent (no null placeholder) when the reply makes
            // no recommendation.
            QJsonObject body{{"response", response}};
            const auto structured = AIManager::parseStructuredNext(response);
            if (structured.has_value()) {
                body.insert(QStringLiteral("structuredNext"), *structured);
            }

            // Persist the turn so later calls on the same
            // bean+profile see it in recentAdvice. Skipped when
            // identity is incomplete: the key would still hash,
            // but is unsafe as an attribution anchor.
            if (!shot.beanBrand.isEmpty()
                && !shot.profileName.isEmpty()) {
                const QString convKey = AIManager::conversationKey(shot);
                AIConversation::appendAssistantTurnForKey(
                    convKey, shot.id,
                    userPrompt, response, structured);
                // Otherwise the live conversation's next
                // saveToStorage overwrites the new turn.
                if (aiPtrInner && aiPtrInner->conversation()
                    && aiPtrInner->conversation()->storageKey() == convKey) {
                    aiPtrInner->conversation()->loadFromStorage();
                }
            }
            finalize(body);
        });
    state->errorConn = QObject::connect(ai, &AIManager::errorOccurred,
        ai, [finalize](const QString& error) {
            finalize(QJsonObject{{"error", error}});
        });
    state->timeoutConn = QObject::connect(state->timeout, &QTimer::timeout,
        ai, [finalize, operation]() {
            operation->finish(QStringLiteral("failed"), QStringLiteral("consumerTimeout"));
            finalize(QJsonObject{{"error",
                QString("Advisor call timed out after %1s")
                    .arg(kAdvisorMcpTimeoutMs / 1000)}});
        });
    // If AIManager dies first, Qt auto-disconnects the lambdas
    // above without finalize, leaking `state` and stranding
    // `respond()`. The receiver is the app, which outlives it.
    state->destroyedConn = QObject::connect(ai, &QObject::destroyed,
        QCoreApplication::instance(), [finalize]() {
            finalize(QJsonObject{{"error", "AI manager destroyed before advisor reply"}});
        });

    state->timeout->start();
    ai->analyze(systemPrompt, userPrompt, shot.id, operation->id);
}

void invokeAdvisor(const McpServices& services, const QJsonObject& args, const McpRespond& answer)
{
    AIManager* ai = services.aiManager;
    const bool dryRun = args["dryRun"].toBool();
    const McpRespond respond = [=](const QJsonObject& reply) {
        if (!dryRun)
            AIOperationLog::begin("advisor", false, 0, args["shotId"].toInteger())
                ->finish("rejected", reply["error"].toString());
        answer(reply);
    };
    if (const QString error = dryRun ? QString() : notReady(ai); !error.isEmpty()) {
        respond({{"error", error}});
        return;
    }
    mcpWithStoredShot(services.shotHistory, args["shotId"].toInteger(), respond,
        [](QSqlDatabase& db, const ShotProjection& shot) {
            const auto turns = shot.profileKbId.isEmpty() ? QList<AIConversation::HistoricalAssistantTurn>()
                : AIConversation::loadRecentAssistantTurnsForKey(AIManager::conversationKey(shot),
                                                                 DialingBlocks::kRecentAdviceTurns);
            return DialingBlocks::buildAdvisorContextBlocks(db, shot, shot.id, turns);
        },
        [=](const ShotProjection& shot, const DialingBlocks::AdvisorContextBlocks& blocks) {
            // Again: the user may have asked something in the app meanwhile.
            if (const QString error = dryRun ? QString() : notReady(ai); !error.isEmpty()) {
                respond({{"error", error}});
                return;
            }
            QString systemPrompt = args["systemPromptOverride"].toString();
            if (systemPrompt.isEmpty())
                systemPrompt = ShotSummarizer::shotAnalysisSystemPrompt(shot);
            QString userPrompt = args["userPromptOverride"].toString();
            if (userPrompt.isEmpty()) {
                QJsonObject payload = ai->buildUserPromptObjectForShot(shot);
                if (payload.isEmpty()) {
                    respond({{"error", "That shot could not be summarized"}});
                    return;
                }
                ai->enrichUserPromptObject(payload, shot, blocks);
                userPrompt = ShotSummarizer::serializePayload(payload);
            }
            if (dryRun)
                answer({{"shotId", shot.id}, {"provider", ai->selectedProvider()}, {"model", ai->currentModelName()},
                        {"systemPromptUsed", systemPrompt}, {"userPromptUsed", userPrompt}, {"dryRun", true}});
            else
                askProvider(ai, shot, systemPrompt, userPrompt, answer);
        });
}

}  // namespace

void registerAITools(McpToolRegistry* registry, const McpServices& services)
{
    // "control": a paid call whose reply joins the in-app advisor's stored conversation.
    QVector<McpToolAction> advisorActions{
        McpRegistryHelpers::asyncAction("invoke", "control", [=](const QJsonObject& args, McpRespond respond) {
            invokeAdvisor(services, args, respond);
        }),
    };
    advisorActions += aiConversationActions(services.aiManager);

    registry->registerActionTool(
        "ai_advisor",
        "The app's own AI advisor. invoke asks the provider selected in the app, and no other, about a shot: a paid "
        "call, whose reply also joins the app's saved conversation; dryRun only shows the prompts. list_conversations "
        "gives the saved conversations, most recent first, and get_conversation one in full. What invoke returns: "
        "get_agent_file topic \"ai_advisor\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"shotId", QJsonObject{{"type", "integer"}, {"description", "invoke: the newest shot when left out"}}},
            {"dryRun", QJsonObject{{"type", "boolean"},
                {"description", "invoke: return the prompts without calling the provider"}}},
            {"userPromptOverride", QJsonObject{{"type", "string"},
                {"description", "invoke: send this in place of the app's own user prompt"}}},
            {"systemPromptOverride", QJsonObject{{"type", "string"},
                {"description", "invoke: send this in place of the app's own system prompt"}}},
            {"key", QJsonObject{{"type", "string"},
                {"description", "get_conversation: a key from list_conversations"}}}}}},
        advisorActions);
}
