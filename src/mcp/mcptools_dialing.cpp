#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../ai/dialing_helpers.h"
#include "../ai/dialing_blocks.h"
#include "../history/shothistorystorage.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../ai/aimanager.h"
#include "../ai/shotsummarizer.h"
#include "../core/settings.h"
#include "../core/settings_dye.h"
#include "../profile/profile.h"

#include <QDateTime>
#include <QVariant>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QThread>
#include <QMetaObject>
#include <QCoreApplication>

#include "../core/dbutils.h"

// Data collected on the background thread (pure SQL results, no QObject access)
struct DialingDbResult {
    ShotProjection shotData;
    QString profileKbId;
    QJsonArray dialInSessions;
    QJsonObject noDialInHistory;     // Emitted INSTEAD of dialInSessions when nothing matched
    QJsonObject grinderContext;
    QJsonObject bestRecentShot;      // Empty when no rated shot exists on this profile
};

void registerDialingTools(McpToolRegistry* registry, MainController* mainController,
                          ProfileManager* profileManager,
                          ShotHistoryStorage* shotHistory, Settings* settings)
{
    registry->registerAsyncTool(
        "dialing_get_context",
        "Primary read for a dial-in conversation: one call returns the dial-in session history with "
        "per-shot diffs, the profile's knowledge entry, bean and grinder metadata, the grind range "
        "seen in this user's own history, whether the shot has tasting feedback, a best-recent-shot "
        "anchor, and the stop-at-weight drip prediction. Every block: get_agent_file topic "
        "\"dialing_get_context\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shot_id", QJsonObject{{"type", "integer"}, {"description", "Specific shot ID to analyze. If omitted, uses most recent shot."}}},
                {"history_limit", QJsonObject{{"type", "integer"}, {"description", "Number of prior shots with same profile to include (default 5, max 20)"}}},
                {"includeFullKnowledge", QJsonObject{{"type", "boolean"}, {"description", "Add the dial-in prompt, reference tables and profile catalog (~18 KB). Default false"}}}
            }}
        },
        [mainController, profileManager, shotHistory, settings](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }

            int historyLimit = qBound(1, args["history_limit"].toInt(5), 20);
            const bool includeFullKnowledge = args.value("includeFullKnowledge").toBool();

            qint64 shotId = args["shot_id"].toInteger(0);
            if (shotId <= 0)
                shotId = shotHistory->lastSavedShotId();

            const QString dbPath = shotHistory->databasePath();

            QThread* thread = QThread::create(
                [dbPath, shotId, historyLimit, includeFullKnowledge, mainController, profileManager, settings, respond]() {
                // --- All SQL runs on this background thread ---
                DialingDbResult dbResult;

                qint64 resolvedShotId = shotId;

                // No shot saved this session.
                if (resolvedShotId <= 0) {
                    withTempDb(dbPath, "mcp_dialing_latest", [&](QSqlDatabase& db) {
                        QSqlQuery q(db);
                        // Whitespace before the open-paren dodges a
                        // permission-hook false-positive on the QSqlQuery
                        // run-statement call. Do not auto-format.
                        if (q.exec ("SELECT id FROM shots ORDER BY timestamp DESC LIMIT 1") && q.next())
                            resolvedShotId = q.value(0).toLongLong();
                    });
                }

                if (resolvedShotId <= 0) {
                    QMetaObject::invokeMethod(qApp, [respond]() {
                        respond(QJsonObject{{"error", "No shots available"}});
                    }, Qt::QueuedConnection);
                    return;
                }

                withTempDb(dbPath, "mcp_dialing", [&](QSqlDatabase& db) {
                    ShotRecord record = ShotHistoryStorage::loadShotRecordStatic(db, resolvedShotId, nullptr, Q_FUNC_INFO);
                    dbResult.shotData = ShotHistoryStorage::convertShotRecord(record);
                    dbResult.profileKbId = record.profileKbId;

                    // The shared assembler the in-app advisor also calls (openspec
                    // add-dialing-blocks-to-advisor); it derives the advice scope
                    // from the analysed shot, not the gear mounted now.
                    //
                    // Grinder calibration is deliberately omitted (#1164): the
                    // one-shot advisors include it because they have no follow-up
                    // tool-call channel. recentAdvice is empty because an MCP
                    // client already holds its own conversation.
                    const DialingBlocks::AdvisorContextBlocks blocks =
                        DialingBlocks::buildAdvisorContextBlocks(
                            db, dbResult.shotData, resolvedShotId, {}, historyLimit,
                            DialingBlocks::GrinderCalibration::Omit);
                    dbResult.dialInSessions = blocks.dialInSessions;
                    dbResult.noDialInHistory = blocks.noDialInHistory;
                    dbResult.bestRecentShot = blocks.bestRecentShot;
                    dbResult.grinderContext = blocks.grinderContext;
                });

                // --- Deliver results to main thread for final assembly ---
                QMetaObject::invokeMethod(qApp,
                    [respond, dbResult, resolvedShotId, includeFullKnowledge, mainController, profileManager, settings]() {

                    if (!dbResult.shotData.isValid()) {
                        respond(QJsonObject{{"error", "Shot not found: " + QString::number(resolvedShotId)}});
                        return;
                    }

                    QJsonObject result;
                    auto now = QDateTime::currentDateTime();
                    result["currentDateTime"] = now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODate);
                    result["shotId"] = resolvedShotId;

                    if (!dbResult.dialInSessions.isEmpty())
                        result["dialInSessions"] = dbResult.dialInSessions;
                    if (!dbResult.noDialInHistory.isEmpty())
                        result["noDialInHistory"] = dbResult.noDialInHistory;
                    if (!dbResult.bestRecentShot.isEmpty())
                        result["bestRecentShot"] = dbResult.bestRecentShot;
                    if (!dbResult.grinderContext.isEmpty())
                        result["grinderContext"] = dbResult.grinderContext;

                    // No result["shot"]: shotAnalysis prose is the one surface for
                    // resolved-shot summary metadata (openspec
                    // optimize-dialing-context-payload, task 2).
                    const auto& sd = dbResult.shotData;

                    // --- Tasting feedback completeness ---
                    // Booleans only; the "ask first when all are false" gate is
                    // taught in the system prompt (openspec
                    // optimize-dialing-context-payload, task 4).
                    QJsonObject tastingFeedback;
                    tastingFeedback["hasEnjoymentScore"] = sd.enjoyment0to100 > 0;
                    tastingFeedback["hasNotes"] = !sd.espressoNotes.trimmed().isEmpty();
                    tastingFeedback["hasRefractometer"] = sd.drinkTdsPct > 0;
                    result["tastingFeedback"] = tastingFeedback;

                    // --- AI-generated shot analysis ---
                    // Prose-only: the structured blocks are top-level (openspec
                    // drop-nested-envelope-in-dialing-shot-analysis).
                    if (mainController && mainController->aiManager()) {
                        AIManager* ai = mainController->aiManager();
                        // Takes QVariant (#1298); a wrapped ShotProjection is
                        // returned directly by coerceShot().
                        QString analysis = ai->buildShotAnalysisProseForShot(QVariant::fromValue(dbResult.shotData));
                        if (!analysis.isEmpty())
                            result["shotAnalysis"] = analysis;
                    }

                    // --- Profile knowledge ---
                    // Default: only the current profile's KB section (~1 KB). The
                    // full system prompt + reference tables + cross-profile catalog
                    // (~18 KB) is opt-in via includeFullKnowledge (#987): it is
                    // stable, so the client fetches it once and keeps it in
                    // context. The lite branch must not leak that bulk (#1164
                    // finding #1, ~17 KB per call).
                    QString profileTitle = sd.profileName;
                    QString bevType = sd.beverageType.isEmpty() ? QStringLiteral("espresso") : sd.beverageType;
                    // The editor type lets the fuzzy-match fallback find a section
                    // for custom-titled D-Flow / A-Flow profiles whose stored
                    // profileKbId is stale or absent.
                    QString profileType;
                    if (!sd.profileJson.isEmpty()) {
                        const QJsonObject pj = QJsonDocument::fromJson(sd.profileJson.toUtf8()).object();
                        profileType = pj.value("type").toString();
                    }
                    QString profileKnowledge;
                    if (includeFullKnowledge) {
                        profileKnowledge = ShotSummarizer::shotAnalysisSystemPrompt(
                            bevType, profileTitle, profileType, dbResult.profileKbId);
                    } else {
                        // Resolve the KB id once so the content and its name label
                        // stay attached to the same entry — see shotAnalysisSystemPrompt's
                        // "## Current Profile Knowledge" block for why the label is
                        // required (issue #1459).
                        QString resolvedKbId = dbResult.profileKbId;
                        profileKnowledge = ShotSummarizer::profileKnowledgeForKbId(resolvedKbId);
                        if (profileKnowledge.isEmpty()) {
                            resolvedKbId = ShotSummarizer::computeProfileKbId(profileTitle, profileType);
                            profileKnowledge = ShotSummarizer::profileKnowledgeForKbId(resolvedKbId);
                        }
                        if (!profileKnowledge.isEmpty()) {
                            const QString kbName = ShotSummarizer::canonicalNameForKbId(resolvedKbId);
                            if (!kbName.isEmpty()) {
                                profileKnowledge = QStringLiteral("## Current Profile Knowledge: ") + kbName
                                    + QStringLiteral("\n\n"
                                        "This heading is the matched KB entry's canonical name, not "
                                        "necessarily this shot's own profile name — see `result.profile.title` "
                                        "for the shot's actual title and refer to the shot by that title when "
                                        "talking to the user, never by this KB entry's name.\n\n")
                                    + profileKnowledge;
                            }
                        }

                        // Compact guardrail, espresso-only (the full catalog is
                        // espresso-centric): steers the AI away from inventing
                        // other-profile setpoints and says how to fetch them.
                        if (bevType.toLower() != "filter" && bevType.toLower() != "pourover") {
                            if (!profileKnowledge.isEmpty())
                                profileKnowledge += QStringLiteral("\n\n");
                            profileKnowledge += QStringLiteral(
                                "## Cross-profile reference omitted\n\n"
                                "Only THIS profile's KB entry is included here, to keep the\n"
                                "per-call payload small. For cross-profile grind ordering (UGS\n"
                                "tables), profile-family guidance, and the full dial-in system\n"
                                "prompt, call dialing_get_context ONCE with\n"
                                "`includeFullKnowledge: true` at the start of the conversation.\n"
                                "That content is stable, so one fetch is enough — it stays in\n"
                                "context for the rest of the conversation and does not need\n"
                                "re-requesting on later turns.\n\n"
                                "Until you have pulled it: you have full step data ONLY for\n"
                                "the current shot's profile (`result.profile.steps`). DO NOT\n"
                                "quote specific numeric setpoints (temperatures, pressures,\n"
                                "durations) for any OTHER profile from memory — that is\n"
                                "hallucination. Describe cross-profile differences\n"
                                "qualitatively and let the user pull a reference shot on the\n"
                                "other profile to see its actual numbers.\n");
                        }
                    }
                    if (!profileKnowledge.isEmpty())
                        result["profileKnowledge"] = profileKnowledge;

                    // --- Bean/grinder metadata (resolved shot's setup) ---
                    // The setup that produced the resolved shot, not live DYE,
                    // through the same mapper as the in-app advisor.
                    result["currentBean"] = DialingBlocks::buildCurrentBeanBlock(
                        DialingBlocks::beanInputsFromProjection(sd));

                    // --- Profile (single canonical block) ---
                    // The only surface for profile metadata (openspec
                    // optimize-dialing-context-payload, task 8). Identity, intent
                    // and steps describe the resolved SHOT's profile; the loaded*
                    // targets describe the profile CURRENTLY on the machine, what
                    // the user can act on now. `title` must stay the shot's: the
                    // knowledge block tells the model to name the shot by it.
                    if (profileManager) {
                        QJsonObject profileInfo;
                        profileInfo["title"] = profileTitle;
                        profileInfo["loadedProfileFilename"] = profileManager->currentProfileName();
                        if (!sd.profileNotes.isEmpty())
                            profileInfo["intent"] = sd.profileNotes;
                        if (!sd.profileJson.isEmpty()) {
                            // #1158: gated on the SHOT's stored target weight,
                            // the same source as the step text and the in-app
                            // advisor's, not the loaded profile's.
                            const QString steps = DialingBlocks::withStopAtWeightNote(
                                Profile::describeFramesFromJson(sd.profileJson),
                                sd.targetWeightG);
                            if (!steps.isEmpty())
                                profileInfo["steps"] = steps;
                        }
                        // The loaded profile's, not the shot's — see above.
                        profileInfo["loadedTargetWeightG"] = profileManager->profileTargetWeight();
                        profileInfo["loadedTargetTemperatureC"] = profileManager->profileTargetTemperature();
                        if (profileManager->profileHasRecommendedDose())
                            profileInfo["loadedRecommendedDoseG"] = profileManager->profileRecommendedDose();
                        result["profile"] = profileInfo;
                    }

                    // --- SAW (Stop-at-Weight) prediction (#1021) ---
                    // Main thread: the SAW learner lives on Settings::calibration()
                    // and reads ProfileManager::baseProfileName().
                    const QJsonObject sawPrediction = DialingBlocks::buildSawPredictionBlock(
                        settings, profileManager, dbResult.shotData);
                    if (!sawPrediction.isEmpty())
                        result["sawPrediction"] = sawPrediction;

                    respond(result);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "read", McpTierCore);

    // Split out of dialing_get_context (#1164): fetched on demand, only when a
    // profile switch is being weighed. The one-shot advisors build the same
    // block inline. Anchored on the CURRENT roast batch (PR Kulitorum/Decenza#1236), so
    // re-fetch when the coffee changes.
    registry->registerAsyncTool(
        "dialing_get_grinder_calibration",
        "Cross-profile grind guidance for this equipment package, anchored on the current roast batch "
        "(re-fetch when the coffee changes). Espresso only. Call it ONLY when the user asks about "
        "switching profiles or wants a setting for a profile other than the current shot's. Each "
        "profile comes back as a number or as finer/coarser only — never quote a number for a "
        "`directional` entry. Sources, confidence and the usage constraint: get_agent_file topic "
        "\"dialing_get_grinder_calibration\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shot_id", QJsonObject{{"type", "integer"}, {"description", "Shot whose equipment package to calibrate. If omitted, uses the most recent shot."}}}
            }}
        },
        [shotHistory](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }

            qint64 shotId = args["shot_id"].toInteger(0);
            if (shotId <= 0)
                shotId = shotHistory->lastSavedShotId();

            const QString dbPath = shotHistory->databasePath();

            QThread* thread = QThread::create([dbPath, shotId, respond]() {
                qint64 resolvedShotId = shotId;

                if (resolvedShotId <= 0) {
                    withTempDb(dbPath, "mcp_grindcal_latest", [&](QSqlDatabase& db) {
                        QSqlQuery q(db);
                        // Whitespace before the open-paren dodges a
                        // permission-hook false-positive on the QSqlQuery
                        // run-statement call. Do not auto-format.
                        if (q.exec ("SELECT id FROM shots ORDER BY timestamp DESC LIMIT 1") && q.next())
                            resolvedShotId = q.value(0).toLongLong();
                    });
                }

                if (resolvedShotId <= 0) {
                    QMetaObject::invokeMethod(qApp, [respond]() {
                        respond(QJsonObject{{"error", "No shots available"}});
                    }, Qt::QueuedConnection);
                    return;
                }

                QJsonObject calibration;
                bool shotValid = false;
                withTempDb(dbPath, "mcp_grindcal", [&](QSqlDatabase& db) {
                    ShotRecord record = ShotHistoryStorage::loadShotRecordStatic(db, resolvedShotId, nullptr, Q_FUNC_INFO);
                    ShotProjection shot = ShotHistoryStorage::convertShotRecord(record);
                    shotValid = shot.isValid();
                    if (!shotValid) return;
                    calibration = DialingBlocks::buildGrinderCalibrationBlock(
                        db, shot.grinderModel, AdviceScope(shot.equipmentId),
                        shot.beverageType, resolvedShotId);
                });

                QMetaObject::invokeMethod(qApp,
                    [respond, resolvedShotId, shotValid, calibration]() {
                    if (!shotValid) {
                        respond(QJsonObject{{"error", "Shot not found: " + QString::number(resolvedShotId)}});
                        return;
                    }
                    QJsonObject result;
                    result["shotId"] = resolvedShotId;
                    if (calibration.isEmpty()) {
                        // {} comes from the hard guards (empty grinder model,
                        // filter/pourover, no dialed-in shots on this package)
                        // AND from a failed query, so the reason names the
                        // OUTCOME, never a cause the database did not report.
                        result["available"] = false;
                        result["reason"] =
                            "No cross-profile grinder calibration could be produced for this "
                            "shot. Advise qualitatively (finer / coarser) rather than quoting a "
                            "specific number. If the user has not yet pulled dialed-in shots on "
                            "this equipment package, a reference shot on the target profile is "
                            "what would produce one — but do not assert that as the reason, "
                            "because this answer does not distinguish it from a lookup that "
                            "could not complete.";
                    } else {
                        // `confidence`: "approximate" carries numbers within a
                        // stated range; "directional" carries finer/coarser only.
                        // Directional gets a `reason` but NOT `available: false`:
                        // that flag beside a populated block makes some models
                        // discard the guidance entirely (PR Kulitorum/Decenza#1236).
                        result["grinderCalibration"] = calibration;
                        if (calibration[QStringLiteral("confidence")].toString()
                                == QStringLiteral("directional")) {
                            result["reason"] =
                                "No numeric cross-profile calibration for the current "
                                "coffee — not enough same-roast-batch dial-in data. Use "
                                "the per-profile finer/coarser `direction` only, and tell "
                                "the user to pull a reference shot on the target profile. "
                                "Do not quote or compute a grinder number.";
                        }
                    }
                    respond(result);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "read", McpTierCore);
}
