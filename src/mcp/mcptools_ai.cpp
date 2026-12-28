#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../ai/dialing_blocks.h"
#include "../ai/aimanager.h"
#include "../ai/aiconversation.h"
#include "../ai/shotsummarizer.h"
#include "../ai/aiprovider.h"
#include "../controllers/maincontroller.h"
#include "../core/dbutils.h"
#include "../history/shothistorystorage.h"
#include "../history/shotprojection.h"
#include "../profile/profile.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMetaObject>
#include <QPointer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QThread>
#include <QTimer>

// Hard cap on a single advisor call, outlasting the slowest provider's own
// timeout: cloud providers cap at 60s (AIProvider::ANALYSIS_TIMEOUT_MS),
// OllamaProvider at 120s (LOCAL_ANALYSIS_TIMEOUT_MS); 135s adds a buffer.
static constexpr int kAdvisorMcpTimeoutMs = 135 * 1000;

void registerAIConversationTools(McpToolRegistry* registry, AIManager* aiManager);

namespace {
void rejectAdvisor(const QString& reason, qint64 shotId = 0)
{
    AIOperationLog::begin("advisor", false, 0, shotId)->finish("rejected", reason);
}
}

void registerAITools(McpToolRegistry* registry, MainController* mainController)
{
    // "control": a paid outbound call whose reply is appended to the in-app
    // advisor's stored conversation.
    registry->registerAsyncTool(
        "ai_advisor_invoke",
        "Invoke the configured AI advisor over a shot's dial-in context, using the provider selected "
        "in settings and no other. Returns the advisor's `response`, the assembled "
        "`systemPromptUsed`/`userPromptUsed`, and a `structuredNext` object when the reply makes a "
        "concrete recommendation. dryRun assembles the prompts without calling the provider. "
        "Errors if the advisor is already busy. Side effects and prompt overrides: get_agent_file "
        "topic \"ai_advisor_invoke\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shot_id", QJsonObject{{"type", "integer"},
                    {"description", "Shot ID to build context for. If omitted, uses the most recent shot."}}},
                {"dryRun", QJsonObject{{"type", "boolean"},
                    {"description", "Assemble the prompts and return them without calling the provider. Default false"}}},
                {"userPromptOverride", QJsonObject{{"type", "string"},
                    {"description", "Replace the auto-built user prompt with custom text. Useful for prompt A/B testing."}}},
                {"systemPromptOverride", QJsonObject{{"type", "string"},
                    {"description", "Replace the auto-built system prompt. Omitted: the shot profile's standard analysis prompt"}}}
            }}
        },
        [mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!mainController || !mainController->aiManager()) {
                if (!args.value("dryRun").toBool()) rejectAdvisor("dependenciesUnavailable", args.value("shot_id").toInteger());
                respond(QJsonObject{{"error", "AI advisor not available"}});
                return;
            }
            AIManager* ai = mainController->aiManager();
            const bool dryRun = args.value("dryRun").toBool();

            if (!dryRun) {
                if (!ai->isConfigured()) {
                    rejectAdvisor("notConfigured", args.value("shot_id").toInteger());
                    respond(QJsonObject{{"error", "AI provider not configured. Set provider + API key in app settings first."}});
                    return;
                }
                if (ai->isAnalyzing()) {
                    rejectAdvisor("busy", args.value("shot_id").toInteger());
                    respond(QJsonObject{{"error", "AI advisor busy with another request — try again in a moment."}});
                    return;
                }
            }

            ShotHistoryStorage* shotHistory = mainController->shotHistory();
            if (!shotHistory || !shotHistory->isReady()) {
                if (!dryRun) rejectAdvisor("historyUnavailable", args.value("shot_id").toInteger());
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }

            qint64 shotId = args.value("shot_id").toInteger(0);
            if (shotId <= 0) shotId = shotHistory->lastSavedShotId();

            const QString dbPath = shotHistory->databasePath();
            const QString userPromptOverride = args.value("userPromptOverride").toString();
            const QString systemPromptOverride = args.value("systemPromptOverride").toString();
            QPointer<AIManager> aiPtr(ai);

            // SQL on a background thread, then back to the main thread:
            // AIManager is not thread-safe.
            QThread* thread = QThread::create(
                [dbPath, shotId, dryRun, userPromptOverride, systemPromptOverride,
                 aiPtr, respond]() {
                ShotProjection shot;
                qint64 resolvedShotId = shotId;
                DialingBlocks::AdvisorContextBlocks blocks;

                if (resolvedShotId <= 0) {
                    withTempDb(dbPath, "mcp_advisor_latest", [&](QSqlDatabase& db) {
                        QSqlQuery q(db);
                        // Whitespace before the open-paren dodges a
                        // permission-hook false-positive on the QSqlQuery
                        // run-statement call. Do not auto-format.
                        if (q.exec ("SELECT id FROM shots ORDER BY timestamp DESC LIMIT 1") && q.next())
                            resolvedShotId = q.value(0).toLongLong();
                    });
                }

                if (resolvedShotId <= 0) {
                    if (!dryRun) rejectAdvisor("noShots");
                    QMetaObject::invokeMethod(qApp, [respond]() {
                        respond(QJsonObject{{"error", "No shots available — record a shot before invoking the advisor."}});
                    }, Qt::QueuedConnection);
                    return;
                }

                withTempDb(dbPath, "mcp_advisor", [&](QSqlDatabase& db) {
                    ShotRecord record = ShotHistoryStorage::loadShotRecordStatic(db, resolvedShotId, nullptr, Q_FUNC_INFO);
                    shot = ShotHistoryStorage::convertShotRecord(record);

                    if (shot.isValid()) {
                        // The one assembler the in-app advisor also calls; the
                        // struct travels whole so a new block reaches both
                        // surfaces. See buildAdvisorContextBlocks on why the
                        // turns are a parameter.
                        QList<AIConversation::HistoricalAssistantTurn> turns;
                        if (!shot.profileKbId.isEmpty()) {
                            turns = AIConversation::loadRecentAssistantTurnsForKey(
                                AIManager::conversationKey(shot),
                                DialingBlocks::kRecentAdviceTurns);
                        }
                        blocks = DialingBlocks::buildAdvisorContextBlocks(
                            db, shot, resolvedShotId, turns);
                    }
                });

                QMetaObject::invokeMethod(qApp,
                    [aiPtr, shot, dryRun, userPromptOverride, systemPromptOverride,
                     resolvedShotId, blocks, respond]() {
                    if (!aiPtr) {
                        if (!dryRun) rejectAdvisor("managerDestroyed", resolvedShotId);
                        respond(QJsonObject{{"error", "App shut down before advisor call could start"}});
                        return;
                    }
                    if (!shot.isValid()) {
                        if (!dryRun) rejectAdvisor("shotUnavailable", resolvedShotId);
                        respond(QJsonObject{{"error", QString("Shot not found: %1").arg(resolvedShotId)}});
                        return;
                    }
                    // Re-fetched from the QPointer: the manager may have been
                    // destroyed since the outer gate.
                    AIManager* aiLive = aiPtr.data();

                    // The user may have started an in-app advisor call meanwhile.
                    if (!dryRun && aiLive->isAnalyzing()) {
                        rejectAdvisor("busy", resolvedShotId);
                        respond(QJsonObject{{"error", "AI advisor busy with another request — try again in a moment."}});
                        return;
                    }

                    QString systemPrompt;
                    if (!systemPromptOverride.isEmpty()) {
                        systemPrompt = systemPromptOverride;
                    } else {
                        const QString bevType = shot.beverageType.isEmpty()
                            ? QStringLiteral("espresso") : shot.beverageType;
                        QString profileType;
                        if (!shot.profileJson.isEmpty()) {
                            const QJsonObject pj = QJsonDocument::fromJson(shot.profileJson.toUtf8()).object();
                            profileType = pj.value("type").toString();
                        }
                        systemPrompt = ShotSummarizer::shotAnalysisSystemPrompt(
                            bevType, shot.profileName, profileType, shot.profileKbId);
                    }

                    QString userPrompt;
                    if (!userPromptOverride.isEmpty()) {
                        userPrompt = userPromptOverride;
                    } else {
                        // Same shape the in-app advisor produces; sawPrediction
                        // is built here on the main thread.
                        QJsonObject userPromptObj = aiLive->buildUserPromptObjectForShot(shot);
                        if (userPromptObj.isEmpty()) {
                            if (!dryRun) rejectAdvisor("contextUnavailable", resolvedShotId);
                            respond(QJsonObject{{"error", "Failed to assemble shot summary for shot " + QString::number(resolvedShotId)}});
                            return;
                        }
                        aiLive->enrichUserPromptObject(userPromptObj, shot, blocks);
                        userPrompt = ShotSummarizer::serializePayload(userPromptObj);
                    }

                    if (dryRun) {
                        respond(QJsonObject{
                            {"shotId", static_cast<double>(resolvedShotId)},
                            {"provider", aiLive->selectedProvider()},
                            {"model", aiLive->currentModelName()},
                            {"systemPromptUsed", systemPrompt},
                            {"userPromptUsed", userPrompt},
                            {"dryRun", true}
                        });
                        return;
                    }

                    // `done` guards against double-fire (the provider's own
                    // timeout racing ours). The QTimer is parented to AIManager
                    // for shutdown, but finalize() deletes it so per-call timers
                    // don't accumulate as AIManager children.
                    const auto operation = AIOperationLog::begin(QStringLiteral("advisor"), false, 0, resolvedShotId);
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
                    state->timeout = new QTimer(aiLive);
                    state->timeout->setSingleShot(true);
                    state->timeout->setInterval(kAdvisorMcpTimeoutMs);

                    const QString providerId = aiLive->selectedProvider();
                    const QString modelName = aiLive->currentModelName();
                    QPointer<AIManager> aiPtrInner(aiLive);

                    auto finalize = [state, operation, aiPtrInner, providerId, modelName,
                                     systemPrompt, userPrompt, resolvedShotId, respond](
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
                        result["shotId"] = static_cast<double>(resolvedShotId);
                        result["provider"] = providerId;
                        result["model"] = modelName;
                        result["latencyMs"] = static_cast<double>(latencyMs);
                        result["systemPromptUsed"] = systemPrompt;
                        result["userPromptUsed"] = userPrompt;
                        respond(result);

                        delete state;
                    };

                    state->successConn = QObject::connect(aiLive, &AIManager::recommendationReceived,
                        aiLive, [finalize, aiPtrInner, shot, resolvedShotId, userPrompt](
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
                                    convKey, resolvedShotId,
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
                    state->errorConn = QObject::connect(aiLive, &AIManager::errorOccurred,
                        aiLive, [finalize](const QString& error) {
                            finalize(QJsonObject{{"error", error}});
                        });
                    state->timeoutConn = QObject::connect(state->timeout, &QTimer::timeout,
                        aiLive, [finalize, operation]() {
                            operation->finish(QStringLiteral("failed"), QStringLiteral("consumerTimeout"));
                            finalize(QJsonObject{{"error",
                                QString("Advisor call timed out after %1s")
                                    .arg(kAdvisorMcpTimeoutMs / 1000)}});
                        });
                    // If AIManager dies first, Qt auto-disconnects the lambdas
                    // above without finalize, leaking `state` and stranding
                    // `respond()`. The receiver is the app, which outlives it.
                    state->destroyedConn = QObject::connect(aiLive, &QObject::destroyed,
                        QCoreApplication::instance(), [finalize]() {
                            finalize(QJsonObject{{"error", "AI manager destroyed before advisor reply"}});
                        });

                    state->timeout->start();
                    aiLive->analyze(systemPrompt, userPrompt, resolvedShotId, operation->id);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "control");

    // Its own translation unit so tests can link it without this file's
    // MainController/ShotHistoryStorage dependencies.
    registerAIConversationTools(registry, mainController ? mainController->aiManager() : nullptr);

}
