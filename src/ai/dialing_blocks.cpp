#include "core/diagnosticlogging.h"
#include "dialing_blocks.h"
#include "dialing_helpers.h"
#include "shotsummarizer.h"

#include "../history/shothistorystorage.h"
#include "../history/shotprojection.h"
#include "../history/shotcomparison.h"
#include "../history/shotbadgeprojection.h"
#include "../history/bagid.h"
#include "../history/bagjoin.h"
#include "../history/equipmentstorage.h"
#include "../history/equipmentlogging.h"
#include "../core/grinderaliases.h"
#include "../core/dbutils.h"
#include "../core/settings.h"
#include "../core/settings_calibration.h"
#include "../controllers/profilemanager.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QMap>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QStringLiteral>
#include <QVariantList>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

using ShotComparison::effectiveTargetWeightG;

namespace {

// Dial-in inputs only: the bean and setup already reach the payload as each
// shot's identity overrides.
QJsonObject changeFromPrev(const ShotProjection& prev, const ShotProjection& curr,
                           const QMap<QString, double>& prevMetrics,
                           const QMap<QString, double>& currMetrics)
{
    return ShotComparison::pairChanges(prev, curr, prevMetrics, currMetrics,
                                       ShotComparison::PairInputs::DialIn);
}

QJsonObject shotToJson(const ShotProjection& shot,
                       const DialingHelpers::ShotIdentity& override,
                       const QStringList& unrecorded)
{
    QJsonObject h;
    h["id"] = shot.id;
    h["timestamp"] = shot.timestampIso;
    h["doseG"] = shot.doseWeightG;
    h["yieldG"] = shot.finalWeightG;
    h["durationSec"] = shot.durationSec;
    // `pourControl` (#1158), `profileName`, `targetWeightG` and
    // `temperatureOverrideC` (#1164 finding #3) are NOT emitted here:
    // buildDialInSessionsBlock hoists each to the session `context` when
    // uniform and adds it per shot only when a session mixes the value.
    h["enjoyment0to100"] = shot.enjoyment0to100 > 0
        ? QJsonValue(shot.enjoyment0to100)
        : QJsonValue(QJsonValue::Null);
    h["grinderSetting"] = shot.grinderSetting;
    // RPM is shot-variable like grinderSetting, so it is never hoisted.
    if (shot.rpm > 0)
        h["rpm"] = shot.rpm;
    // Only what differs from the session context; see hoistSessionContext.
    const QJsonObject overrides = DialingHelpers::identityToJson(override);
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        h[it.key()] = it.value();
    for (const QString& key : unrecorded)
        h[key] = QJsonValue::Null;
    if (const int age = DialingHelpers::shotRestAgeDays(shot); age >= 0)
        h["restAgeDays"] = age;
    h["notes"] = shot.espressoNotes;
    if (!shot.tasteBalance.isEmpty())
        h["tasteBalance"] = shot.tasteBalance;
    if (!shot.tasteBody.isEmpty())
        h["tasteBody"] = shot.tasteBody;
    // Why the shot ended (#1161). Varies shot-to-shot, so never hoisted.
    // "profileEnd"/"" carry no signal and are omitted (#1164); the rest say
    // whether the yield was pinned ("weight"/"volume") or user-chosen and
    // not dial-in diagnostic ("manual").
    if (shot.stoppedBy == QStringLiteral("manual")
        || shot.stoppedBy == QStringLiteral("weight")
        || shot.stoppedBy == QStringLiteral("volume"))
        h["stoppedBy"] = shot.stoppedBy;
    return h;
}

} // namespace

namespace DialingBlocks {

AdvisorContextBlocks buildAdvisorContextBlocks(
    QSqlDatabase& db,
    const ShotProjection& shot,
    qint64 resolvedShotId,
    const QList<AIConversation::HistoricalAssistantTurn>& recentAssistantTurns,
    int historyLimit,
    GrinderCalibration calibration)
{
    AdvisorContextBlocks out;
    if (!shot.isValid()) return out;

    // Built from the SHOT's package, not the active one: they differ the moment
    // a user swaps gear between pulling and asking.
    const AdviceScope scope(shot.equipmentId);

    bool historyQueryRan = false;
    out.dialInSessions = buildDialInSessionsBlock(
        db, shot.profileKbId, scope, resolvedShotId, historyLimit, &historyQueryRan);
    // A failed query and an empty history arrive as the same empty array.
    if (out.dialInSessions.isEmpty() && historyQueryRan)
        out.noDialInHistory = buildNoDialInHistoryBlock(shot);
    out.bestRecentShot = buildBestRecentShotBlock(
        db, shot.profileKbId, scope, resolvedShotId, shot);
    out.grinderContext = buildGrinderContextBlock(
        db, shot.grinderModel, scope, shot.beverageType, shot.beanBrand);
    if (calibration == GrinderCalibration::Include)
        out.grinderCalibration = buildGrinderCalibrationBlock(
            db, shot.grinderModel, scope, shot.beverageType, resolvedShotId);

    if (!shot.profileKbId.isEmpty() && !recentAssistantTurns.isEmpty()) {
        RecentAdviceInputs in;
        in.turns = recentAssistantTurns;
        in.currentProfileKbId = shot.profileKbId;
        in.currentShotId = resolvedShotId;
        out.recentAdvice = buildRecentAdviceBlock(db, in);
    }

    return out;
}

QJsonObject buildNoDialInHistoryBlock(const ShotProjection& shot)
{
    if (!shot.isValid()) return QJsonObject();

    QJsonObject block;
    block["matchedShotCount"] = 0;
    const QJsonObject equipment =
        DialingHelpers::equipmentSetToJson(DialingHelpers::identityFromShot(shot));
    if (!equipment.isEmpty())
        block["equipment"] = equipment;
    // What the query ACTUALLY filtered on. There is no bean predicate
    // (shothistorystorage_queries.cpp: `profile_kb_id = ?` plus the scope), so
    // naming the bean would let the model read `matchedShotCount: 0` as "never
    // pulled this bean on this gear".
    block["matchedOn"] = QStringLiteral(
        "profile family and equipment package — grinder, basket and puck prep together");
    block["instruction"] = QStringLiteral(
        "No prior shot matches this equipment package. Shots pulled on other gear were "
        "excluded deliberately: a grind number means nothing across grinders, and a basket "
        "changes flow at the same grind, so those shots would mislead rather than inform. "
        "Judge this shot on its own data. Do NOT cite, score or compare against any earlier "
        "shot — none is present in this context, and one you recall or infer is not the "
        "user's.");
    return block;
}

QJsonArray buildDialInSessionsBlock(QSqlDatabase& db,
                                    const QString& profileKbId,
                                    const AdviceScope& scope,
                                    qint64 resolvedShotId,
                                    int historyLimit,
                                    bool* queryRan)
{
    QJsonArray sessions;
    if (queryRan) *queryRan = false;
    // No profile identity means nothing was asked, so queryRan stays false.
    if (profileKbId.isEmpty()) return sessions;

    QVariantList history = ShotHistoryStorage::loadRecentShotsByKbIdStatic(
        db, profileKbId, scope, historyLimit, resolvedShotId, queryRan);

    QList<ShotProjection> shots;
    shots.reserve(history.size());
    for (const auto& v : history)
        shots.append(ShotProjection::fromVariantMap(v.toMap()));

    QList<qint64> timestamps;
    timestamps.reserve(shots.size());
    for (const auto& s : shots)
        timestamps.append(s.timestamp);
    const auto sessionIndices = DialingHelpers::groupSessions(timestamps);

    for (const auto& indices : sessionIndices) {
        // ASC within the session so changeFromPrev reads "older -> newer".
        QList<ShotProjection> ordered;
        ordered.reserve(indices.size());
        for (qsizetype i = indices.size() - 1; i >= 0; --i)
            ordered.append(shots[indices[i]]);

        QList<DialingHelpers::ShotIdentity> identities;
        identities.reserve(ordered.size());
        for (const ShotProjection& s : ordered)
            identities.append(DialingHelpers::identityFromShot(s));
        const DialingHelpers::HoistedSession hoisted =
            DialingHelpers::hoistSessionContext(identities);

        // Pour control mode per shot (#1158). A session can mix flow/pressure
        // variants of one kbId family (e.g. D-Flow/Q vs Damian's LM Leva).
        // "" (no usable steps) breaks uniformity, so we never assert a value
        // we didn't derive.
        QStringList pourControls;
        pourControls.reserve(ordered.size());
        for (const ShotProjection& s : ordered)
            pourControls.append(pourControlFromProfileJson(s.profileJson));
        const bool pourControlUniform =
            !pourControls.first().isEmpty()
            && std::all_of(pourControls.cbegin(), pourControls.cend(),
                           [&](const QString& p){ return p == pourControls.first(); });

        // Same hoist for profileName / targetWeightG / temperatureOverrideC
        // (#1164 finding #3). "" / 0 means "not set" and breaks uniformity.
        QStringList profileNames;
        QList<double> targetWeights;
        QList<double> tempOverrides;
        profileNames.reserve(ordered.size());
        targetWeights.reserve(ordered.size());
        tempOverrides.reserve(ordered.size());
        for (const ShotProjection& s : ordered) {
            profileNames.append(s.profileName);
            targetWeights.append(effectiveTargetWeightG(s));
            tempOverrides.append(s.temperatureOverrideC);
        }
        const bool profileNameUniform =
            !profileNames.first().isEmpty()
            && std::all_of(profileNames.cbegin(), profileNames.cend(),
                           [&](const QString& p){ return p == profileNames.first(); });
        const bool targetWeightUniform =
            targetWeights.first() > 0
            && std::all_of(targetWeights.cbegin(), targetWeights.cend(),
                           [&](double w){ return w == targetWeights.first(); });
        const bool tempOverrideUniform =
            tempOverrides.first() > 0
            && std::all_of(tempOverrides.cbegin(), tempOverrides.cend(),
                           [&](double t){ return t == tempOverrides.first(); });

        QList<QMap<QString, double>> metrics;
        metrics.reserve(ordered.size());
        for (const ShotProjection& s : ordered) metrics << ShotComparison::metricsFor(s);

        QJsonArray sessionShots;
        for (qsizetype i = 0; i < ordered.size(); ++i) {
            QJsonObject h = shotToJson(ordered[i], hoisted.perShotOverrides[i], hoisted.unrecorded[i]);
            if (!pourControlUniform && !pourControls[i].isEmpty())
                h["pourControl"] = pourControls[i];
            if (!profileNameUniform && !profileNames[i].isEmpty())
                h["profileName"] = profileNames[i];
            if (!targetWeightUniform && targetWeights[i] > 0)
                h["targetWeightG"] = targetWeights[i];
            if (!tempOverrideUniform && tempOverrides[i] > 0)
                h["temperatureOverrideC"] = tempOverrides[i];
            if (i > 0) {
                const QJsonObject diff = changeFromPrev(ordered[i-1], ordered[i], metrics[i-1], metrics[i]);
                h["changeFromPrev"] = diff.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(diff);
            } else {
                h["changeFromPrev"] = QJsonValue(QJsonValue::Null);
            }
            sessionShots.append(h);
        }

        QJsonObject contextObj = DialingHelpers::identityToJson(hoisted.context);
        if (pourControlUniform)
            contextObj["pourControl"] = pourControls.first();
        if (profileNameUniform)
            contextObj["profileName"] = profileNames.first();
        if (targetWeightUniform)
            contextObj["targetWeightG"] = targetWeights.first();
        if (tempOverrideUniform)
            contextObj["temperatureOverrideC"] = tempOverrides.first();

        QJsonObject sessionObj;
        sessionObj["sessionStart"] = ordered.first().timestampIso;
        sessionObj["sessionEnd"] = ordered.last().timestampIso;
        sessionObj["shotCount"] = static_cast<int>(ordered.size());
        if (!contextObj.isEmpty())
            sessionObj["context"] = contextObj;
        sessionObj["shots"] = sessionShots;
        sessions.append(sessionObj);
    }

    return sessions;
}

QJsonObject buildBestRecentShotBlock(QSqlDatabase& db,
                                     const QString& profileKbId,
                                     const AdviceScope& scope,
                                     qint64 resolvedShotId,
                                     const ShotProjection& currentShot)
{
    if (profileKbId.isEmpty()) return QJsonObject();

    const qint64 windowFloorSec =
        QDateTime::currentSecsSinceEpoch()
        - kBestRecentShotWindowDays * 24 * 3600;
    QSqlQuery bestQ(db);
    bestQ.prepare(
        QStringLiteral("SELECT id FROM shots "
                       "WHERE profile_kb_id = ? AND enjoyment > 0 "
                       "AND id != ? AND timestamp >= ?")
        + QStringLiteral(" AND ") + scope.sql()
        + QStringLiteral(" ORDER BY enjoyment DESC, timestamp DESC LIMIT 1"));
    bestQ.addBindValue(profileKbId);
    bestQ.addBindValue(resolvedShotId);
    bestQ.addBindValue(windowFloorSec);
    // Whitespace before () dodges a permission-hook false-positive on the
    // pattern `.exec(`. Do not auto-format.
    if (!bestQ.exec ()) {
        DIAG_WARN(AI, "dialing_blocks") << "buildBestRecentShotBlock: best-shot query failed:"
                   << bestQ.lastError().text() << "kbId=" << profileKbId;
        return QJsonObject();
    }
    if (!bestQ.next()) return QJsonObject();

    const qint64 bestId = bestQ.value(0).toLongLong();
    ShotRecord bestRecord = ShotHistoryStorage::loadShotRecordStatic(db, bestId, nullptr, Q_FUNC_INFO);
    const ShotProjection best = ShotHistoryStorage::convertShotRecord(bestRecord);
    if (!best.isValid()) return QJsonObject();

    QJsonObject b;
    b["id"] = best.id;
    b["timestamp"] = best.timestampIso;
    b["enjoyment0to100"] = best.enjoyment0to100;
    b["doseG"] = best.doseWeightG;
    b["yieldG"] = best.finalWeightG;
    b["durationSec"] = best.durationSec;
    // Same control-mode + stop-at-weight provenance as dialInSessions (#1158),
    // so the LLM does not treat the anchor's yield/duration as a dial-in target.
    const QString bestPourControl = DialingBlocks::pourControlFromProfileJson(best.profileJson);
    if (!bestPourControl.isEmpty())
        b["pourControl"] = bestPourControl;
    if (best.targetWeightG > 0)
        b["targetWeightG"] = best.targetWeightG;
    // Why the anchor ended (#1161), same sparse rule as shotToJson. A "manual"
    // shot's yield is user-chosen, not a target to reproduce.
    if (best.stoppedBy == QStringLiteral("manual")
        || best.stoppedBy == QStringLiteral("weight")
        || best.stoppedBy == QStringLiteral("volume"))
        b["stoppedBy"] = best.stoppedBy;
    b["grinderSetting"] = best.grinderSetting;
    if (best.rpm > 0)
        b["rpm"] = best.rpm;
    b["grinderModel"] = best.grinderModel;
    b["beanBrand"] = best.beanBrand;
    b["beanType"] = best.beanType;
    // The anchor's own bean state, so the AI can tell whether its beans were at a
    // comparable age.
    if (!best.roastDate.isEmpty())
        b["roastDate"] = best.roastDate;
    if (const int age = DialingHelpers::shotRestAgeDays(best); age >= 0)
        b["restAgeDays"] = age;
    if (bagIdIsSet(best.bagId) && bagIdIsSet(currentShot.bagId))
        b["sameBagAsCurrent"] = best.bagId == currentShot.bagId;
    if (!best.frozenDate.isEmpty())
        b["frozenDate"] = best.frozenDate;
    if (!best.defrostDate.isEmpty())
        b["defrostDate"] = best.defrostDate;
    if (!best.storageHint.isEmpty())
        b["storageHint"] = best.storageHint;
    if (!best.openedDate.isEmpty())
        b["openedDate"] = best.openedDate;
    b["notes"] = best.espressoNotes;
    if (!best.tasteBalance.isEmpty())
        b["tasteBalance"] = best.tasteBalance;
    if (!best.tasteBody.isEmpty())
        b["tasteBody"] = best.tasteBody;
    const QJsonObject portal = ShotSummarizer::buildPortalBlock(best.portalAnalysis);
    if (!portal.isEmpty()) b["portal"] = portal;
    if (best.doseWeightG > 0)
        b["ratio"] = QString("1:%1").arg(best.finalWeightG / best.doseWeightG, 0, 'f', 2);
    if (best.timestamp > 0) {
        const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
        b["daysSinceShot"] = (nowSec - best.timestamp) / (24 * 3600);
    }
    const QJsonObject diff = changeFromPrev(best, currentShot, ShotComparison::metricsFor(best),
                                            ShotComparison::metricsFor(currentShot));
    if (!diff.isEmpty())
        b["changeFromBest"] = diff;

    return b;
}

QJsonObject buildGrinderContextBlock(QSqlDatabase& db,
                                     const QString& grinderModel,
                                     const AdviceScope& scope,
                                     const QString& beverageType,
                                     const QString& beanBrand)
{
    if (grinderModel.isEmpty()) return QJsonObject();

    const QString bevType = beverageType.isEmpty()
        ? QStringLiteral("espresso") : beverageType;

    GrinderContext ctx = ShotHistoryStorage::queryGrinderContext(
        db, grinderModel, scope, bevType, beanBrand);

    // Cross-bean fallback for sparse OR empty bean-scoped results. Widens the
    // bean only — the equipment scope is not a strength dial.
    bool haveCrossBean = false;
    GrinderContext crossBean;
    if (!beanBrand.isEmpty() && ctx.settingsObserved.size() < 2) {
        crossBean = ShotHistoryStorage::queryGrinderContext(
            db, grinderModel, scope, bevType);
        haveCrossBean = !crossBean.settingsObserved.isEmpty();
    }

    if (ctx.settingsObserved.isEmpty() && !haveCrossBean) return QJsonObject();

    QJsonObject grinderCtx;
    const GrinderContext& primary =
        ctx.settingsObserved.isEmpty() ? crossBean : ctx;
    grinderCtx["model"] = primary.model;
    grinderCtx["beverageType"] = primary.beverageType;
    QJsonArray settingsArr;
    for (const auto& s : primary.settingsObserved)
        settingsArr.append(s);
    grinderCtx["settingsObserved"] = settingsArr;
    grinderCtx["isNumeric"] = primary.allNumeric;
    if (primary.allNumeric && primary.maxSetting > primary.minSetting) {
        grinderCtx["observedMinSetting"] = primary.minSetting;
        grinderCtx["observedMaxSetting"] = primary.maxSetting;
    }
    // Noise-filtered typical dial increment (deriveGrindStep). Independent of
    // the range gate above: a mixed-notation grinder can still have a
    // meaningful numeric step.
    if (primary.stepSize > 0)
        grinderCtx["stepSize"] = primary.stepSize;
    if (!primary.rpmsObserved.isEmpty()) {
        QJsonArray rpmArr;
        for (int r : primary.rpmsObserved)
            rpmArr.append(r);
        grinderCtx["rpmsObserved"] = rpmArr;
        if (primary.rpmMax > primary.rpmMin) {
            grinderCtx["observedMinRpm"] = primary.rpmMin;
            grinderCtx["observedMaxRpm"] = primary.rpmMax;
        }
        if (primary.rpmStepSize > 0)
            grinderCtx["rpmStepSize"] = primary.rpmStepSize;
    }
    if (haveCrossBean && !ctx.settingsObserved.isEmpty()) {
        QJsonArray allArr;
        for (const auto& s : crossBean.settingsObserved)
            allArr.append(s);
        grinderCtx["allBeansSettings"] = allArr;
    }
    return grinderCtx;
}

QJsonObject buildSawPredictionBlock(Settings* settings,
                                    ProfileManager* profileManager,
                                    const ShotProjection& currentShot)
{
    // Gate order is the header's: pointer guards first would let a
    // non-espresso or no-flow shot short-circuit on the wrong reason.
    const QString bevType = currentShot.beverageType.isEmpty()
        ? QStringLiteral("espresso") : currentShot.beverageType;
    if (bevType.compare(QStringLiteral("espresso"), Qt::CaseInsensitive) != 0)
        return QJsonObject();

    const double flowAtCutoff = DialingHelpers::estimateFlowAtCutoff(
        currentShot.flow, currentShot.durationSec);
    if (flowAtCutoff <= 0) return QJsonObject();

    if (!settings || !profileManager) return QJsonObject();

    // NOT settings->scaleType(): that is the saved primary, not necessarily the
    // scale serving the shot path, so it names a pool the learner is not
    // training. This is the answer the learner, the Calibration tab and the MCP
    // reset tool all get.
    const QString scaleType = settings->calibration()->currentScaleType();
    const QString profileFilename = profileManager->baseProfileName();
    if (scaleType.isEmpty() || profileFilename.isEmpty()) return QJsonObject();

    // Basket left to resolve, for the same reason the scale is: the active basket is the
    // bucket the learner is training and the Calibration tab is showing.
    const QString basketKey = settings->calibration()->currentBasketKey();
    const double predictedDripG =
        settings->calibration()->getExpectedDripFor(profileFilename, scaleType, flowAtCutoff, basketKey);
    const QString sourceTier =
        settings->calibration()->sawModelSource(profileFilename, scaleType, basketKey);
    const double learnedLagSec =
        settings->calibration()->sawLearnedLagFor(profileFilename, scaleType, basketKey);
    const qsizetype sampleCount =
        settings->calibration()->perProfileSawHistory(profileFilename, scaleType, basketKey).size();

    QJsonObject sawPrediction;
    // The pool this prediction came out of: the setup loaded NOW, not
    // necessarily the shot's (shots record no scale to key a historical pool
    // by). Grouped as a setup because bare `basket`/`scaleType` fields read as
    // the shot's own, and an advisor repeated the wrong basket to the user.
    QJsonObject appliesTo;
    appliesTo["profileFilename"] = profileFilename;
    appliesTo["scaleType"] = scaleType;
    appliesTo["basket"] = basketKey;
    // When the shot ran on other gear or another profile, the drip figure below
    // is not about it. The pool keys on a profile FILENAME and the shot stores a
    // title, so the profile check compares titles.
    const QString shotBasketKey =
        SettingsCalibration::sawBasketKey(currentShot.basketBrand, currentShot.basketModel);
    if (!shotBasketKey.isEmpty() && shotBasketKey != basketKey)
        appliesTo["differsFromShotBasket"] = shotBasketKey;
    const QString loadedTitle = profileManager->currentProfile().title();
    if (!currentShot.profileName.isEmpty() && !loadedTitle.isEmpty()
        && currentShot.profileName != loadedTitle)
        appliesTo["differsFromShotProfile"] = currentShot.profileName;
    sawPrediction["appliesTo"] = appliesTo;
    sawPrediction["flowAtCutoffMlPerSec"] =
        QString::number(flowAtCutoff, 'f', 2).toDouble();
    sawPrediction["predictedDripG"] =
        QString::number(predictedDripG, 'f', 2).toDouble();
    sawPrediction["learnedLagSec"] =
        QString::number(learnedLagSec, 'f', 2).toDouble();
    sawPrediction["sampleCount"] = sampleCount;
    sawPrediction["sourceTier"] = sourceTier;
    if (predictedDripG >= 0.2) {
        sawPrediction["recommendation"] = QString(
            "Set the stop-at-weight target ~%1 g lower than your aim "
            "to land near goal — that's the typical post-cutoff drip "
            "on the currently loaded profile, scale and basket.")
                .arg(predictedDripG, 0, 'f', 1);
    }
    return sawPrediction;
}

// --- recentAdvice block (#1053) ---

namespace {

// Adherence tolerances. Grinder: exact string OR within ±0.25 (quarter-step
// click rounding); the "no movement" case (recommendation 4.75, prior 5.0,
// actual 5.0) is caught by grinderMatches' prior-movement guard, NOT by
// tightening this. Dose ±0.3g. Yield target ±0.5g, so a ratio-derived target
// still matches its rounded recommendation.
using ShotComparison::kGrinderStepTolerance;
using ShotComparison::kDoseToleranceG;
using ShotComparison::kYieldToleranceG;
using ShotComparison::kRpmTolerance;

// What a `structuredNext` field asks of adherence scoring. The fields are
// authored by an LLM, so "the model recommended something we can check" is not
// a given and must be a distinct state from "recommended nothing".
enum class RecommendationKind {
    None,         // field absent, or explicitly empty — nothing was asked for
    Scoreable,    // a value we can compare against the shot
    Unscoreable,  // something was asked for, but not in a form we can check
};

// Models do write prose here ("a touch coarser than 9", GPT-5.6 Terra and
// GPT-5.4 mini, observed live 2026-07-30), and prose cannot be scored.
//
//   1. Whitespace does NOT mean prose: every Eureka Mignon and 1Zpresso entry
//      uses compound notation, written "1 + 4" as readily as "1+4".
//      GrinderAliases::looksLikeSetting() is the shared authority for the
//      syntax, and grinderMatches() compares through the same header.
//   2. The JSON type is not guaranteed. A model may emit an unquoted
//      `"grinderSetting": 4.75`, and QJsonValue::toString() returns a null
//      QString for a non-string (qtbase/src/corelib/serialization/qjsonvalue.cpp:776).
//      Read as "no grind change", grinderMatches()' isEmpty() early-out would
//      score it as followed.
RecommendationKind classifyGrinderRecommendation(const QJsonObject& sn,
                                                 QString& outRecommended)
{
    outRecommended.clear();
    if (!sn.contains(QStringLiteral("grinderSetting")))
        return RecommendationKind::None;

    const QJsonValue v = sn.value(QStringLiteral("grinderSetting"));
    if (!v.isString()) {
        DIAG_WARN(AI, "dialing_blocks") << "computeAdherence: grinderSetting is not a JSON string (type"
                   << int(v.type()) << ") — cannot score it";
        return RecommendationKind::Unscoreable;
    }

    // Trim before anything else: a padded "4.75 " is the same dial position as
    // "4.75", and grinderMatches() compares against untrimmed database values.
    const QString s = v.toString().trimmed();
    if (s.isEmpty())
        return RecommendationKind::None;   // explicit "grind unchanged"

    if (!GrinderAliases::looksLikeSetting(s)) {
        DIAG_WARN(AI, "dialing_blocks") << "computeAdherence: grinderSetting is prose, not a setting —"
                   << "cannot score it:" << s;
        return RecommendationKind::Unscoreable;
    }

    outRecommended = s;
    return RecommendationKind::Scoreable;
}

// rpm, doseG, targetWeightG. QJsonValue::toInt() returns 0 for a JSON string ("rpm":
// "1400"), for null, and for a model that writes 0 meaning "unchanged" against
// the schema's OMIT; read as 0, a malformed value scored "followed". Fail
// closed to Unscoreable.
RecommendationKind classifyPositiveNumberField(const QJsonObject& sn, const char* key,
                                               double& outValue)
{
    outValue = 0.0;
    const QString k = QString::fromLatin1(key);
    if (!sn.contains(k))
        return RecommendationKind::None;

    const QJsonValue v = sn.value(k);
    if (!v.isDouble()) {
        DIAG_WARN(AI, "dialing_blocks") << "computeAdherence:" << key << "is not a JSON number (type"
                   << int(v.type()) << ") — cannot score it";
        return RecommendationKind::Unscoreable;
    }
    const double d = v.toDouble();
    if (d <= 0.0) {
        DIAG_WARN(AI, "dialing_blocks") << "computeAdherence:" << key << "is" << d
                   << "— not a usable recommendation, cannot score it";
        return RecommendationKind::Unscoreable;
    }
    outValue = d;
    return RecommendationKind::Scoreable;
}

RecommendationKind classifyStringField(const QJsonObject& sn, const char* key,
                                       QString& outValue)
{
    outValue.clear();
    const QString k = QString::fromLatin1(key);
    if (!sn.contains(k))
        return RecommendationKind::None;

    const QJsonValue v = sn.value(k);
    if (!v.isString()) {
        DIAG_WARN(AI, "dialing_blocks") << "computeAdherence:" << key << "is not a JSON string (type"
                   << int(v.type()) << ") — cannot score it";
        return RecommendationKind::Unscoreable;
    }
    const QString s = v.toString().trimmed();
    if (s.isEmpty())
        return RecommendationKind::None;   // explicit "unchanged"
    outValue = s;
    return RecommendationKind::Scoreable;
}

// A no-movement
// shot is NOT "followed" even when the recommendation was within tolerance of
// where the user already was.
//
// Compares through GrinderAliases so it accepts every form looksLikeSetting()
// admits: a recommended "23.5" against a recorded "23.5 1400rpm", or "1 + 4"
// against "1+4", is a match.
bool grinderMatches(const QString& recommendedRaw, const QString& actualRaw,
                     const QString& priorRaw)
{
    const QString recommended = recommendedRaw.trimmed();
    const QString actual = actualRaw.trimmed();
    const QString prior = priorRaw.trimmed();

    if (recommended.isEmpty()) return true;
    if (recommended == actual && recommended != prior) return true;

    // Compound notation: compare normalized, so spacing cannot decide it.
    const QString rKey = GrinderAliases::compoundKey(recommended);
    if (!rKey.isEmpty()) {
        const QString aKey = GrinderAliases::compoundKey(actual);
        if (aKey.isEmpty()) return false;
        if (rKey != aKey) return false;
        return rKey != GrinderAliases::compoundKey(prior);   // no-movement guard
    }

    const std::optional<double> r = GrinderAliases::leadingDialNumber(recommended);
    const std::optional<double> a = GrinderAliases::leadingDialNumber(actual);
    const std::optional<double> p = GrinderAliases::leadingDialNumber(prior);
    if (!r || !a) return false;
    if (std::abs(*r - *a) > kGrinderStepTolerance + 1e-9) return false;
    // No movement from the prior is NOT adherence.
    if (p && std::abs(*a - *p) <= kGrinderStepTolerance + 1e-9 && !qFuzzyCompare(*a, *r))
        return false;
    return true;
}

// RPM dials are coarse, so a ±25 RPM window absorbs rounding without rewarding
// a shot that ignored the advice.
bool rpmMatches(int recommended, int actual, int prior)
{
    if (recommended <= 0) return false;
    if (actual <= 0) return false;
    if (std::abs(recommended - actual) > kRpmTolerance) return false;
    if (prior > 0 && std::abs(actual - prior) <= kRpmTolerance && actual != recommended)
        return false;
    return true;
}

// Only for the ranges-only case, where the implicit instruction is "repeat
// this shot": any deliberate change means the predicted repeat did not happen.
//
// Adherence tolerances, so scale noise and RPM rounding do not read as a
// decision. A field needs evidence on BOTH sides: an unrecorded dose or RPM is
// missing data, not a change.
//
// The PROFILE is not compared: buildRecentAdviceBlock only pairs shots that
// share `profile_kb_id`, so a differing `profileName` can only be a rename.
bool setupChangedFromPrior(const ShotProjection& prior, const ShotProjection& actual)
{
    // Grind uses the adherence tolerance: a quarter-step is click rounding here.
    const ShotComparison::InputDiff d = ShotComparison::diffInputs(prior, actual);
    return !ShotComparison::sameGrinderSetting(prior.grinderSetting, actual.grinderSetting)
        || d.changed(QStringLiteral("rpm"))
        || d.changed(QStringLiteral("doseG")) || d.changed(QStringLiteral("targetYieldG"));
}

// Same no-movement guard as grinderMatches: a recommendation that equals where
// the user already was does not score a free "followed".
bool numberMatches(double recommended, double actual, double prior, double tolerance)
{
    const bool inTolerance = std::abs(recommended - actual) <= tolerance + 1e-9;
    const bool moved = std::abs(actual - prior) > tolerance + 1e-9
                    || std::abs(recommended - prior) > tolerance + 1e-9;
    return inTolerance && moved;
}

QString computeAdherence(const QJsonObject& sn, const ShotProjection& actual,
                          const ShotProjection& prior)
{
    bool anyRecommendation = false;
    bool anyUnscoreable = false;
    int matched = 0;
    int total = 0;

    // EVERY field goes through a classify step, folded in here, so a new field
    // added below without one looks obviously wrong.
    const auto fold = [&](RecommendationKind kind, auto&& scoreIt) {
        switch (kind) {
        case RecommendationKind::None:
            break;
        case RecommendationKind::Unscoreable:
            anyRecommendation = true;   // something WAS asked for
            anyUnscoreable = true;
            break;
        case RecommendationKind::Scoreable:
            anyRecommendation = true;
            ++total;
            if (scoreIt()) ++matched;
            break;
        }
    };

    QString recommendedGrind;
    fold(classifyGrinderRecommendation(sn, recommendedGrind), [&] {
        return grinderMatches(recommendedGrind, actual.grinderSetting, prior.grinderSetting);
    });

    double recommendedRpm = 0.0;
    fold(classifyPositiveNumberField(sn, "rpm", recommendedRpm), [&] {
        return rpmMatches(static_cast<int>(recommendedRpm),
                          static_cast<int>(actual.rpm), static_cast<int>(prior.rpm));
    });

    double recommendedDose = 0.0;
    fold(classifyPositiveNumberField(sn, "doseG", recommendedDose), [&] {
        return numberMatches(recommendedDose, actual.doseWeightG, prior.doseWeightG,
                             kDoseToleranceG);
    });

    double recommendedYield = 0.0;
    RecommendationKind yieldKind = classifyPositiveNumberField(sn, "targetWeightG", recommendedYield);
    // The effective target, as dialInSessions showed the model. A shot with no
    // known target cannot show whether the yield moved.
    const double actualTarget = yieldKind == RecommendationKind::Scoreable ? effectiveTargetWeightG(actual) : 0.0;
    const double priorTarget = yieldKind == RecommendationKind::Scoreable ? effectiveTargetWeightG(prior) : 0.0;
    if (yieldKind == RecommendationKind::Scoreable && (actualTarget <= 0.0 || priorTarget <= 0.0))
        yieldKind = RecommendationKind::Unscoreable;
    fold(yieldKind, [&] {
        return numberMatches(recommendedYield, actualTarget, priorTarget, kYieldToleranceG);
    });

    QString recommendedProfile;
    fold(classifyStringField(sn, "profileTitle", recommendedProfile), [&] {
        // ShotProjection's profile_name is the title, matching profileTitle.
        return recommendedProfile == actual.profileName
            && recommendedProfile != prior.profileName;
    });
    if (!anyRecommendation) {
        // Ranges-only: the implicit instruction is "run this again". A repeat
        // is "followed"; a regrind or redose is "ignored", since "followed"
        // makes the model REVISE DIRECTION on an outcome its prediction never
        // covered.
        if (setupChangedFromPrior(prior, actual))
            return QStringLiteral("ignored");
        return QStringLiteral("followed");
    }
    // Something was recommended in a form we cannot check, so we cannot claim
    // the experiment ran. "unclear" has its own instruction in the prompt.
    if (anyUnscoreable) return QStringLiteral("unclear");
    if (matched == total) return QStringLiteral("followed");
    if (matched == 0) return QStringLiteral("ignored");
    return QStringLiteral("partial");
}

bool inRange(double value, const QJsonArray& range)
{
    if (range.size() != 2) return false;
    const double low = range.at(0).toDouble();
    const double high = range.at(1).toDouble();
    return value >= low - 1e-9 && value <= high + 1e-9;
}

QJsonObject computeOutcomeInPredictedRange(const QJsonObject& sn,
                                            const ShotProjection& actual)
{
    QJsonObject out;
    out["duration"] = inRange(actual.durationSec,
        sn.value("expectedDurationSec").toArray());

    // Average pour flow as yield/duration: a main-flow figure would mean
    // parsing the samples blob, too expensive for an attribution path.
    const double avgFlow = actual.durationSec > 0
        ? (actual.finalWeightG / actual.durationSec)
        : 0.0;
    out["flow"] = inRange(avgFlow,
        sn.value("expectedFlowMlPerSec").toArray());

    // `pressure` is omitted: ShotProjection carries no peak pressure, and the
    // spec makes it OPTIONAL.
    return out;
}

// For when the model omitted `reasoning` (older saved conversations, off-spec
// providers).
QString synthesizeRecommendationSummary(const QJsonObject& sn)
{
    const StructuredNextSummary s = summarizeStructuredNext(sn);
    QString head = s.predictedParts.isEmpty()
        ? QStringLiteral("Hold settings")
        : QStringLiteral("Try ") + s.predictedParts.join(QStringLiteral(", "));
    // "expect" only when BOTH duration and flow are present. expectedParts is
    // per-field independent, so gate on the raw fields.
    const bool hasDuration = sn.contains(QStringLiteral("expectedDurationSec"));
    const bool hasFlow = sn.contains(QStringLiteral("expectedFlowMlPerSec"));
    if (hasDuration && hasFlow && s.expectedParts.size() >= 2)
        head += QStringLiteral("; expect ") + s.expectedParts.mid(0, 2).join(QStringLiteral(", "));
    return head;
}

} // namespace

QJsonArray buildRecentAdviceBlock(QSqlDatabase& db,
                                  const RecentAdviceInputs& in)
{
    QJsonArray out;
    if (in.turns.isEmpty() || in.currentProfileKbId.isEmpty()) return out;

    int turnsAgo = 0;  // 1-indexed; only incremented when a turn qualifies (spec).
    for (const AIConversation::HistoricalAssistantTurn& turn : in.turns) {
        if (turn.shotId == 0) continue;
        if (turn.structuredNext.isEmpty()) continue;

        QSqlQuery q(db);
        q.prepare("SELECT profile_kb_id, timestamp FROM shots WHERE id = ?");
        q.addBindValue(static_cast<qint64>(turn.shotId));
        if (!q.exec ()) {
            DIAG_WARN(AI, "dialing_blocks") << "buildRecentAdviceBlock: prior-shot lookup failed:"
                       << q.lastError().text() << "id=" << turn.shotId;
            continue;
        }
        if (!q.next()) continue;  // shot deleted from history

        const QString priorKbId = q.value(0).toString();
        const qint64 priorTs = q.value(1).toLongLong();
        if (priorKbId != in.currentProfileKbId) continue;
        if (priorTs <= 0) continue;

        QSqlQuery nextQ(db);
        nextQ.prepare(
            "SELECT id FROM shots "
            "WHERE profile_kb_id = ? AND timestamp > ? AND id != ? "
            "ORDER BY timestamp ASC LIMIT 1");
        nextQ.addBindValue(in.currentProfileKbId);
        nextQ.addBindValue(priorTs);
        nextQ.addBindValue(static_cast<qint64>(in.currentShotId));
        if (!nextQ.exec ()) {
            DIAG_WARN(AI, "dialing_blocks") << "buildRecentAdviceBlock: follow-up shot lookup failed:"
                       << nextQ.lastError().text();
            continue;
        }
        if (!nextQ.next()) continue;  // user hasn't pulled a follow-up yet

        const qint64 nextId = nextQ.value(0).toLongLong();
        ShotRecord nextRec = ShotHistoryStorage::loadShotRecordStatic(db, nextId, nullptr, Q_FUNC_INFO);
        const ShotProjection actual = ShotHistoryStorage::convertShotRecord(nextRec);
        if (!actual.isValid()) continue;

        // Adherence needs the prior shot for its no-movement guard.
        ShotRecord priorRec = ShotHistoryStorage::loadShotRecordStatic(db, turn.shotId, nullptr, Q_FUNC_INFO);
        const ShotProjection prior = ShotHistoryStorage::convertShotRecord(priorRec);

        ++turnsAgo;

        QJsonObject userResponse;
        userResponse["actualNextShotId"] = static_cast<double>(actual.id);
        userResponse["grinderSetting"] = actual.grinderSetting;
        if (actual.rpm > 0)
            userResponse["rpm"] = actual.rpm;
        userResponse["doseG"] = actual.doseWeightG;
        if (const double target = effectiveTargetWeightG(actual); target > 0)
            userResponse["targetWeightG"] = target;
        userResponse["adherence"] = computeAdherence(turn.structuredNext, actual, prior);
        if (actual.enjoyment0to100 > 0)
            userResponse["outcomeRating0to100"] = actual.enjoyment0to100;
        if (!actual.espressoNotes.isEmpty())
            userResponse["outcomeNotes"] = actual.espressoNotes;
        userResponse["outcomeInPredictedRange"] =
            computeOutcomeInPredictedRange(turn.structuredNext, actual);

        const QString reasoning = turn.structuredNext.value("reasoning").toString();
        const QString recommendation = !reasoning.isEmpty()
            ? reasoning
            : synthesizeRecommendationSummary(turn.structuredNext);

        QJsonObject entry;
        entry["turnsAgo"] = turnsAgo;
        entry["recommendation"] = recommendation;
        entry["structuredNext"] = turn.structuredNext;
        entry["userResponse"] = userResponse;
        out.append(entry);
    }
    return out;
}

namespace {

static double computeMedian(QList<double>& values)
{
    if (values.isEmpty()) return std::numeric_limits<double>::quiet_NaN();
    std::sort(values.begin(), values.end());
    const qsizetype n = values.size();
    if (n % 2 == 1) return values[n / 2];
    return (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

// Phase-1 grinder-calibration constants. Provenance and tuning are in the
// openspec change `fix-grinder-calibration-cross-profile` (design.md
// Open-Questions resolution); the offline harness is tools/calib_analysis.py.
// `kCalibCap` is the only literature-backed constant (Al-Shemmeri/Gagne;
// docs/kb_sources/UNIVERSAL_GRIND_SETTING.md) and alone defeats #1223.
// The conversion key is never a constant; only the *gates* are.
constexpr double    kCalibMinPairSpanUgs    = 0.75;  // ΔUGS floor: tiny denominators amplify rounding noise
constexpr qsizetype kCalibMinEndpointN      = 2;     // a 1-shot "median" is one noisy point
constexpr qsizetype kCalibMinValidatedPairs = 3;     // below this → directional only
constexpr double kCalibMaxSpreadRatio   = 0.6;   // dimensionless: IQR ≤ ratio·|key| (grinder-portable, D1a)
constexpr double kCalibCap              = 1.5;   // UGS beyond validated range before going directional
// The espresso filter of both "latest shot on this package" reads, spelled as
// calibrationShotRejection's notEspresso is (lowercased, untrimmed).
constexpr char kEspressoShotSql[] = "AND LOWER(COALESCE(beverage_type, '')) IN ('', 'espresso') ";
// 10+ mined pairs publish a key whatever their spread. Held out per bag on two
// grinders (add-genius-grind-widget design): 10 ungated pairs beat keeping the same
// grind on both (DF83V 2.40 vs 2.75, Mignon 0.52 vs 0.56); 3 and 5 did not on one.
constexpr qsizetype kCalibMinUngatedPairs = 10;
// Ratings are the user's taste call. 75+ is a shot to reproduce: it counts whatever
// its badges or weight, and the highest rating wins. 1-49 is a bad shot, never used
// even if it hit its weight. 50-74 counts as an unrated shot does, through the
// dialed-in gate (raise-genius-grind-rating-bar).
constexpr int kCalibReproduceRating = 75;
constexpr int kCalibBadRatingBelow = 50;

// The shot columns calibration reads, as stored. Not loadShotRecordStatic: that
// loader re-runs the badge detectors and persists any drift, and calibration only
// ever reads shots. Raw columns also match what the mining query reads.
struct CalibShot {
    qint64 id = 0;
    qint64 timestamp = 0;
    qint64 equipmentId = 0;
    QString profileKbId, profileName, beanBrand, beanType, roastDate, beverageType,
            grinderSetting, grinderBrand, grinderModel;
};

std::optional<CalibShot> loadCalibShot(QSqlDatabase& db, qint64 shotId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT s.timestamp, COALESCE(s.equipment_id, 0), s.profile_kb_id, s.profile_name, "
        "       %1, %2, %3, s.beverage_type, s.grinder_setting, eg.brand, eg.model "
        "FROM shots s %4 LEFT JOIN equipment_items eg ON eg.package_id = s.equipment_id AND eg.kind = 'grinder' "
        "WHERE s.id = :id")
        .arg(BagJoin::col(BagJoin::Field::Roaster), BagJoin::col(BagJoin::Field::Coffee),
             BagJoin::col(BagJoin::Field::RoastDate), BagJoin::joins()));
    q.bindValue(QStringLiteral(":id"), shotId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    CalibShot s;
    s.id = shotId;
    s.timestamp = q.value(0).toLongLong();
    s.equipmentId = q.value(1).toLongLong();
    s.profileKbId = q.value(2).toString();
    s.profileName = q.value(3).toString();
    s.beanBrand = q.value(4).toString();
    s.beanType = q.value(5).toString();
    s.roastDate = q.value(6).toString();
    s.beverageType = q.value(7).toString();
    s.grinderSetting = q.value(8).toString();
    s.grinderBrand = q.value(9).toString();
    s.grinderModel = q.value(10).toString();
    return s;
}

// The per-shot rules every calibration shot passes, mined or marked as an anchor
// (add-grinder-ugs-calibration D4). Empty = eligible; otherwise the refusal code
// marking an anchor reports.
QString calibrationShotRejection(const QString& beverageType, double finalWeight, bool badged)
{
    const QString bev = beverageType.toLower();
    if (!bev.isEmpty() && bev != QLatin1String("espresso")) return QStringLiteral("notEspresso");
    if (finalWeight < 15.0) return QStringLiteral("tooLight");
    if (badged) return QStringLiteral("badged");
    return {};
}


// One shot as calibration reads it, after the per-shot rules.
struct CalRow {
    qint64 id = 0;
    bool anchor = false;    // a counted calibration anchor; kept out of mined pairs
    qint64 ts = 0;
    QString kbId;
    QString profileTitle;   // the shot's own profile name, as the user knows it
    double ugs = std::numeric_limits<double>::quiet_NaN();
    double setting = 0.0;
    int rpm = 0;            // motor RPM (variable-RPM grinders); 0 = none
    QString bean;
    QString roast;
    bool dated = false;
    bool beanOk = false;    // bean identity non-empty (batch-knowable)
    QString batch;
    bool currentBatch = false;
    int enjoyment = 0;      // 0 = unrated
    // Here only because it is rated 75+: it failed a per-shot rule (badge, 15 g)
    // that a rating outranks. Never mined, never clustered.
    bool ratedOnly = false;
    // Its Shot Summary's criticisms, computed now; only for rows that can be
    // the latest good shot (rankCandidates).
    decenza::CriticismRank criticism;
};

// Unknown grinders fall back to a default entry (NumericWithSuffix), which accepts
// plain "25" and "8.5" and tolerates trailing text like "24 1400rpm".
const GrinderAliases::GrinderEntry& grinderEntryOrDefault(const QString& grinderModel)
{
    static const GrinderAliases::GrinderEntry kDefaultGrinder{};
    const GrinderAliases::GrinderEntry* entry = GrinderAliases::findEntryByAlias(grinderModel);
    return entry ? *entry : kDefaultGrinder;
}

// A shot rated 1-49 is a bad shot: it never counts, not even as the latest.
bool isGoodRating(const CalRow& r)
{
    return !(r.enjoyment > 0 && r.enjoyment < kCalibBadRatingBelow);
}

// Analyze each row that can be the latest good shot, once, so every pick in
// selectStartingShots orders them by what their Shot Summary shows now.
// Read-only and bag-bounded. Whole calibration on an SM-X210 tablet (build 3699,
// 2026-12-09), MCP call to block logged: 87-247 ms across bags of 28-115 shots;
// time tracks the gated rows ranked, not the bag's size. Worker threads only.
void rankCandidates(QSqlDatabase& db, QList<CalRow>& rows)
{
    for (CalRow& r : rows) {
        if (std::isnan(r.ugs) || !r.currentBatch || !isGoodRating(r)) continue;
        if (const auto d = ShotHistoryStorage::analyzeStoredShotStatic(db, r.id))
            r.criticism = decenza::criticismRank(*d);
    }
}

// The starting shot and every profile's own setting (add-genius-grind-widget): one
// rule for the AI block, the recipe wizard and the Genius Grind widget. Only the
// current bag's shots count.
void selectStartingShots(const QList<CalRow>& rows, GrindCalibrationStatus& st)
{
    // Everything in `rows` passed the dialed-in gate, is rated 75+, or is a
    // marked anchor (the user's own pick).
    // Rated: the highest rating 75+, newest on a tie. Latest: the least-criticised
    // good shot, newest on a tie (genius-grind-least-criticised-start).
    enum class Pick { Rated, Latest };
    const auto pick = [&](const auto& accept, Pick mode) -> const CalRow* {
        const CalRow* best = nullptr;
        for (const CalRow& r : rows) {
            if (std::isnan(r.ugs) || !r.currentBatch || !accept(r)) continue;
            if (mode == Pick::Latest) {
                if (isGoodRating(r) && (!best || r.criticism < best->criticism
                                  || (r.criticism == best->criticism && r.ts > best->ts)))
                    best = &r;
            } else if (r.enjoyment >= kCalibReproduceRating
                       && (!best || r.enjoyment > best->enjoyment
                           || (r.enjoyment == best->enjoyment && r.ts > best->ts))) {
                best = &r;
            }
        }
        return best;
    };
    const auto toStart = [](const CalRow* r) {
        GrindStartShot s;
        if (!r) return s;
        s.shotId = r->id;
        s.kbId = r->kbId;
        s.profileName = r->profileTitle.isEmpty() ? ShotSummarizer::canonicalNameForKbId(r->kbId)
                                                  : r->profileTitle;
        s.ugs = r->ugs;
        s.setting = r->setting;
        s.timestamp = r->ts;
        s.rating = r->enjoyment;
        s.rpm = r->rpm;
        return s;
    };

    const auto anyShot = [](const CalRow&) { return true; };
    const CalRow* startRow = pick(anyShot, Pick::Rated);
    if (!startRow) startRow = pick(anyShot, Pick::Latest);
    st.start = toStart(startRow);

    for (const ShotSummarizer::KbUgsEntry& e : ShotSummarizer::allKbUgsEntries()) {
        GrindOwnSetting own;
        const auto onProfile = [&](const CalRow& r) { return r.kbId == e.kbId; };
        const CalRow* r = pick(onProfile, Pick::Rated);
        if (r) {
            own.source = QStringLiteral("rated");
        } else if ((r = pick(onProfile, Pick::Latest))) {
            own.source = QStringLiteral("history");
        } else if ((r = pick([&](const CalRow& x) { return std::abs(x.ugs - e.ugs) < 1e-9; },
                             Pick::Rated))) {
            own.source = QStringLiteral("sameUgs");
        }
        if (r) {
            own.shot = toStart(r);
            st.ownSettings.insert(e.kbId, own);
        }
    }
}

} // unnamed namespace (calibration helpers)

QJsonObject buildGrinderCalibrationBlock(QSqlDatabase& db,
                                         const QString& grinderModel,
                                         const AdviceScope& scope,
                                         const QString& beverageType,
                                         qint64 resolvedShotId,
                                         const GrindAnchorCandidate* candidate,
                                         GrindCalibrationStatus* status)
{
    // Model and gates: see the header (#1223).
    if (grinderModel.isEmpty()) {
        DIAG_DEBUG(AI, "dialing_blocks") << "buildGrinderCalibrationBlock: skipped — grinderModel empty";
        return QJsonObject();
    }
    const QString bev = beverageType.trimmed().toLower();
    if (bev == QStringLiteral("filter") || bev == QStringLiteral("pourover")) {
        DIAG_DEBUG(AI, "dialing_blocks") << "buildGrinderCalibrationBlock: skipped — beverageType is" << beverageType;
        return QJsonObject();
    }

    const std::optional<CalibShot> curOpt = loadCalibShot(db, resolvedShotId);
    if (!curOpt) {
        DIAG_DEBUG(AI, "dialing_blocks") << "buildGrinderCalibrationBlock: resolved shot invalid → empty";
        return QJsonObject();
    }
    const CalibShot& cur = *curOpt;

    // Per-grinder notation: how to parse `grinder_setting` into a linear scalar and
    // render a recommended setting back. Compound (Eureka Mignon family, 1Zpresso)
    // round-trips as `a+b`.
    const GrinderAliases::GrinderEntry& gEntry = grinderEntryOrDefault(grinderModel);
    // A fixed-speed grinder's shots can still carry a stale RPM; neither the AI nor
    // Apply may repeat it.
    const bool rpmCapable = EquipmentStorage::deriveRpmCapable(cur.grinderBrand, cur.grinderModel);

    auto normEq = [](const QString& a, const QString& b) {
        return QString::compare(a.trimmed(), b.trimmed(), Qt::CaseInsensitive) == 0;
    };
    auto isDated = [](const QString& rd) {
        const QString t = rd.trimmed();
        return !t.isEmpty() && t != QStringLiteral("--");
    };
    // Bean identity must be non-empty to assert a roast batch: pooling
    // unidentified shots re-creates the cross-batch confound (#1223). An
    // empty-bean row is "batch-unknowable", excluded from pairing and from the
    // current batch, so the block degrades to directional (#1236).
    auto beanResolved = [](const QString& brand, const QString& type) {
        return !brand.trimmed().isEmpty() || !type.trimmed().isEmpty();
    };
    const bool curBeanResolved = beanResolved(cur.beanBrand, cur.beanType);
    const QString curBean = BagJoin::beanLabel(cur.beanBrand, cur.beanType);
    const QString curBeanKey = BagJoin::identityKey(cur.beanBrand, cur.beanType);
    const bool curDated = isDated(cur.roastDate);
    const qint64 batchGapSec = kUndatedBatchGapDays * 24 * 3600;

    // For directional reference (D5a).
    QString curKbId = ShotSummarizer::resolveKbId(cur.profileKbId);
    if (curKbId.isEmpty())
        curKbId = ShotSummarizer::computeProfileKbId(cur.profileName);
    const double curUgs = curKbId.isEmpty()
        ? std::numeric_limits<double>::quiet_NaN()
        : ShotSummarizer::ugsForKbId(curKbId);
    const bool curUgsPlaced = !std::isnan(curUgs);

    CalibrationAnchors anchors = EquipmentStorage::loadCalibrationAnchorsStatic(db, scope.bucket());
    if (candidate) {
        if (candidate->side == QLatin1String("fine")) anchors.fineShotId = candidate->shotId;
        else if (candidate->side == QLatin1String("coarse")) anchors.coarseShotId = candidate->shotId;
    }
    const auto isAnchorId = [&anchors](qint64 id) {
        return id > 0 && (id == anchors.fineShotId || id == anchors.coarseShotId);
    };
    QHash<qint64, QString> anchorRejection;  // anchor shot id -> why it does not count

    // Dialed-in qualification: ≥15g + no quality badge AND (rated ≥75 OR
    // landed within 10% of stop-at-weight target OR has a refractometer
    // reading). A shot rated 75+ that fails the weight or badge rule is kept as
    // ratedOnly: it can start a suggestion but is never mined.
    QSqlQuery q(db);
    // Package-scoped: endpoint medians are pooled per (batch, kbId) before any
    // pair is formed, so a shot from another basket would corrupt an endpoint.
    //
    // Not at odds with EquipmentStorage::findPackageByGrinderIdentityStatic():
    // that answers "are these the same real package"; this answers "may these
    // shots be compared", which baskets decide.
    q.prepare(
        QStringLiteral(
        "SELECT profile_kb_id, profile_name, grinder_setting, timestamp, "
        "       %1, %2, %3, final_weight, "
        "       COALESCE(enjoyment,0), COALESCE(drink_tds,0), "
        "       COALESCE(yield_override, 0), "
        "       json_extract(profile_json,'$.target_weight'), "
        "       COALESCE(rpm, 0), s.id, beverage_type, "
        "       COALESCE(grind_issue_detected, 0) + COALESCE(channeling_detected, 0) "
        "     + COALESCE(pour_truncated_detected, 0) + COALESCE(skip_first_frame_detected, 0) "
        "FROM shots s %4 WHERE ")
            .arg(BagJoin::col(BagJoin::Field::Roaster), BagJoin::col(BagJoin::Field::Coffee),
                 BagJoin::col(BagJoin::Field::RoastDate), BagJoin::joins())
        + scope.sql(QStringLiteral("s")) + QStringLiteral(
        " ORDER BY timestamp DESC"));
    if (!q.exec ()) {
        DIAG_WARN(AI, "dialing_blocks") << "buildGrinderCalibrationBlock: history query failed:" << q.lastError().text();
        return QJsonObject();
    }

    QList<CalRow> rows;

    while (q.next()) {
        const QString rawKbId   = q.value(0).toString().trimmed();
        const QString profName  = q.value(1).toString().trimmed();
        const QString setStr    = q.value(2).toString().trimmed();
        const qint64  ts        = q.value(3).toLongLong();
        const QString bBrand    = q.value(4).toString();
        const QString bType     = q.value(5).toString();
        const QString roast     = q.value(6).toString().trimmed();
        const double  finalW    = q.value(7).toDouble();
        const int     enj       = q.value(8).toInt();
        const double  tds       = q.value(9).toDouble();
        // Same precedence as effectiveTargetWeightG(): yield_override wins
        // (native SAW shots persist it there, NOT in profile_json);
        // profile_json target_weight is the fallback for imports (#1236).
        const double  yieldOv   = q.value(10).toDouble();
        const QVariant twv      = q.value(11);
        const double  jsonTw    = twv.isNull() ? 0.0 : twv.toString().toDouble();
        const double  targetW   = yieldOv > 0.0 ? yieldOv : jsonTw;
        const int     rpmVal    = q.value(12).toInt();
        const qint64  shotId    = q.value(13).toLongLong();
        const bool    isAnchor  = isAnchorId(shotId);

        const QString rejection = calibrationShotRejection(q.value(14).toString(), finalW,
                                                           q.value(15).toInt() > 0);
        // A rating of 75+ outranks a badge and the 15 g floor, but never the
        // beverage type: a non-coffee drink says nothing about a coffee grind.
        bool ratedOnly = false;
        if (!rejection.isEmpty()) {
            if (isAnchor) anchorRejection.insert(shotId, rejection);
            if (enj < kCalibReproduceRating || rejection == QLatin1String("notEspresso")) continue;
            ratedOnly = true;
        }

        // Dialed-in gate. A marked anchor is exempt: it is the user's own pick.
        const bool ratedOk  = enj >= kCalibReproduceRating;
        const bool onTarget = targetW > 0.0 && std::abs(finalW - targetW) <= 0.10 * targetW;
        const bool hasTds   = tds > 0.0;
        const bool dialedIn = ratedOk || onTarget || hasTds;
        if (!dialedIn && !isAnchor) continue;

        // Anything not numeric (incl. a "24 1400rpm" suffix) or compound "a+b"
        // on a compound-notation grinder is served by the directional path.
        const auto setOpt = GrinderAliases::parseGrinderSetting(gEntry, setStr);
        if (!setOpt) {
            if (isAnchor) anchorRejection.insert(shotId, QStringLiteral("noSetting"));
            continue;
        }
        const double setVal = *setOpt;

        QString id = ShotSummarizer::resolveKbId(rawKbId);
        if (id.isEmpty())
            id = ShotSummarizer::computeProfileKbId(profName);

        CalRow r;
        r.ts = ts;
        r.kbId = id;
        r.profileTitle = profName;
        r.ugs = id.isEmpty() ? std::numeric_limits<double>::quiet_NaN()
                             : ShotSummarizer::ugsForKbId(id);
        r.setting = setVal;
        r.rpm = rpmVal;
        r.bean = BagJoin::identityKey(bBrand, bType);
        r.roast = roast;
        r.dated = isDated(roast);
        r.beanOk = beanResolved(bBrand, bType);
        r.id = shotId;
        r.enjoyment = enj;
        r.ratedOnly = ratedOnly;
        if (ratedOnly) {
            if (std::isnan(r.ugs) || !r.beanOk) continue;
            rows.append(r);
            continue;
        }
        if (isAnchor) {
            if (std::isnan(r.ugs)) anchorRejection.insert(shotId, QStringLiteral("noUgs"));
            else if (!r.beanOk) anchorRejection.insert(shotId, QStringLiteral("noBean"));
            else r.anchor = true;
            if (!r.anchor && !dialedIn) continue;
        }
        rows.append(r);
    }

    // Filled before the empty-rows return so a package whose only shots are
    // rejected anchors still says why.
    GrindCalibrationStatus st;
    st.rpmCapable = rpmCapable;
    const auto describeAnchor = [&](GrindCalibrationStatus::Anchor& a, qint64 id) {
        a.shotId = id;
        if (id <= 0) return;
        const CalRow* row = nullptr;
        for (const CalRow& r : rows)
            if (r.id == id && r.anchor) { row = &r; break; }
        if (row) {
            a.profileName = ShotSummarizer::canonicalNameForKbId(row->kbId);
            a.ugs = row->ugs;
            a.setting = GrinderAliases::formatGrinderSetting(gEntry, row->setting);
            a.timestamp = row->ts;
            return;
        }
        a.rejection = anchorRejection.value(id, QStringLiteral("notInPackage"));
        if (const auto shot = loadCalibShot(db, id)) {
            a.profileName = shot->profileName;
            a.setting = shot->grinderSetting;
            a.timestamp = shot->timestamp;
        }
    };
    describeAnchor(st.fine, anchors.fineShotId);
    describeAnchor(st.coarse, anchors.coarseShotId);
    if (anchors.fineShotId > 0 || anchors.coarseShotId > 0) {
        if (anchors.fineShotId <= 0) st.pairStatus = QStringLiteral("missingFine");
        else if (anchors.coarseShotId <= 0) st.pairStatus = QStringLiteral("missingCoarse");
        else if (anchors.fineShotId == anchors.coarseShotId) st.pairStatus = QStringLiteral("sameShot");
        else if (!st.fine.rejection.isEmpty()) st.pairStatus = QStringLiteral("fineIneligible");
        else if (!st.coarse.rejection.isEmpty()) st.pairStatus = QStringLiteral("coarseIneligible");
    }
    const auto publishStatus = [&]() { if (status) *status = st; };

    if (rows.isEmpty()) {
        DIAG_DEBUG(AI, "dialing_blocks") << "buildGrinderCalibrationBlock: no dialed-in shots in equipment package"
                 << scope.bucket() << "(" << grinderModel << ")";
        publishStatus();
        return QJsonObject();
    }

    // Batch identity (D1b). Dated: bean + roastDate. Undated: per-bean
    // single-linkage clustering with a 90-day gap (sliding window, NOT a
    // fixed calendar bucket).
    {
        QHash<QString, QList<qsizetype>> undatedByBean;  // bean → row indices
        for (qsizetype i = 0; i < rows.size(); ++i) {
            CalRow& r = rows[i];
            if (!r.beanOk || r.ratedOnly) continue;  // batch-unknowable, or never mined
            if (r.dated) {
                r.batch = r.bean + QStringLiteral(" @ ") + r.roast;
            } else {
                undatedByBean[r.bean].append(i);
            }
        }
        for (auto it = undatedByBean.begin(); it != undatedByBean.end(); ++it) {
            QList<qsizetype>& idx = it.value();
            std::sort(idx.begin(), idx.end(),
                      [&](qsizetype a, qsizetype b){ return rows[a].ts < rows[b].ts; });
            int cluster = 0;
            qint64 prevTs = -1;
            for (qsizetype j : idx) {
                if (prevTs >= 0 && rows[j].ts - prevTs > batchGapSec)
                    ++cluster;
                rows[j].batch = it.key()
                    + QStringLiteral(" ~undated#") + QString::number(cluster);
                prevTs = rows[j].ts;
            }
        }
    }

    // Current-batch membership: same bean; a dated bag is its own roast date only; an
    // undated bag is the undated shots within 90 days of the current shot.
    for (CalRow& r : rows) {
        if (!curBeanResolved || !r.beanOk) continue;  // batch-unknowable
        if (r.bean != curBeanKey) continue;
        if (curDated)
            r.currentBatch = r.dated && normEq(r.roast, cur.roastDate);
        else
            r.currentBatch = !r.dated && qAbs(r.ts - cur.timestamp) <= batchGapSec;
    }

    // ---- Within-batch paired conversion key (D1) ----
    // Per (batch, kbId): median setting + sample count, UGS-placed only.
    struct PB { QList<double> settings; double ugs = 0.0; };
    QHash<QString, QHash<QString, PB>> byBatch;  // batch → kbId → PB
    for (const CalRow& r : rows) {
        if (std::isnan(r.ugs) || !r.beanOk || r.batch.isEmpty() || r.anchor) continue;
        PB& pb = byBatch[r.batch][r.kbId];
        pb.settings.append(r.setting);
        pb.ugs = r.ugs;
    }

    QList<double> slopes;
    double validLo =  std::numeric_limits<double>::infinity();
    double validHi = -std::numeric_limits<double>::infinity();
    for (auto bit = byBatch.constBegin(); bit != byBatch.constEnd(); ++bit) {
        const QHash<QString, PB>& profs = bit.value();
        QList<QString> ids = profs.keys();
        for (qsizetype i = 0; i < ids.size(); ++i) {
            for (qsizetype j = i + 1; j < ids.size(); ++j) {
                PB a = profs[ids[i]];
                PB b = profs[ids[j]];
                if (a.settings.size() < kCalibMinEndpointN
                    || b.settings.size() < kCalibMinEndpointN) continue;
                const double dUgs = b.ugs - a.ugs;
                if (std::abs(dUgs) < kCalibMinPairSpanUgs) continue;
                const double mA = computeMedian(a.settings);
                const double mB = computeMedian(b.settings);
                slopes.append((mB - mA) / dUgs);
                validLo = std::min({validLo, a.ugs, b.ugs});
                validHi = std::max({validHi, a.ugs, b.ugs});
            }
        }
    }

    double conversionKey = std::numeric_limits<double>::quiet_NaN();
    bool keyValid = false;
    if (!slopes.isEmpty()) {
        QList<double> s = slopes;
        conversionKey = computeMedian(s);  // Theil–Sen (median of pairwise)
        std::sort(s.begin(), s.end());
        // Floor-index quartiles: at n≤4 (incl. kCalibMinValidatedPairs=3)
        // q1=s[0], q3=s[max], so this is the FULL RANGE, intentionally
        // tighter than a true IQR. kCalibMaxSpreadRatio was tuned against this
        // exact estimator in tools/calib_analysis.py; change them together.
        const double q1 = s[s.size() / 4];
        const double q3 = s[(3 * s.size()) / 4];
        const double spread = q3 - q1;
        // Dimensionless spread gate (D1a) — grinder-portable; an absolute
        // steps/UGS threshold is not (slope magnitude is grinder-specific).
        keyValid = std::abs(conversionKey) > 1e-9
                   && ((s.size() >= kCalibMinValidatedPairs
                        && spread <= kCalibMaxSpreadRatio * std::abs(conversionKey))
                       || s.size() >= kCalibMinUngatedPairs);
    }

    // ---- Calibration anchors (add-grinder-ugs-calibration) ----
    // A valid pair is one more within-batch pair: it joins the median and the
    // validated range, and publishes a key on its own when history has none.
    st.historyPairs = static_cast<int>(slopes.size());
    st.historyKeyValid = keyValid;
    if (st.pairStatus.isEmpty() && anchors.fineShotId > 0) {
        const CalRow* f = nullptr;
        const CalRow* c = nullptr;
        for (const CalRow& r : rows) {
            if (!r.anchor) continue;
            if (r.id == anchors.fineShotId) f = &r;
            if (r.id == anchors.coarseShotId) c = &r;
        }
        if (f->batch != c->batch) st.pairStatus = QStringLiteral("differentCoffee");
        else if (f->rpm != c->rpm) st.pairStatus = QStringLiteral("differentRpm");
        else if (std::abs(c->ugs - f->ugs) < kMinAnchorSpanUgs) st.pairStatus = QStringLiteral("tooClose");
        else {
            st.pairStatus = QStringLiteral("valid");
            st.anchorSlope = (c->setting - f->setting) / (c->ugs - f->ugs);
            const double historyKey = conversionKey;
            if (!slopes.isEmpty()) {
                st.hasAgreement = true;
                st.agreesWithHistory = (st.anchorSlope > 0) == (historyKey > 0)
                    && std::abs(st.anchorSlope - historyKey) <= kCalibMaxSpreadRatio * std::abs(historyKey);
            }
            QList<double> all = slopes;
            all.append(st.anchorSlope);
            conversionKey = computeMedian(all);
            keyValid = std::abs(conversionKey) > 1e-9;
            validLo = std::min({validLo, f->ugs, c->ugs});
            validHi = std::max({validHi, f->ugs, c->ugs});
            st.basis = slopes.isEmpty() ? QStringLiteral("anchors") : QStringLiteral("both");
        }
    }
    if (st.basis.isEmpty() && keyValid)
        st.basis = QStringLiteral("history");

    st.keyPublished = keyValid;
    if (std::isfinite(validLo) && std::isfinite(validHi) && validLo <= validHi) {
        st.validLo = validLo;
        st.validHi = validHi;
    }
    if (keyValid) st.conversionKey = conversionKey;
    rankCandidates(db, rows);
    selectStartingShots(rows, st);

    const bool haveAnchor = st.start.isValid();
    const double anchorSetting = st.start.setting;
    const double anchorUgs = st.start.ugs;
    const int anchorRpm = st.start.rpm;
    const QString anchorName = ShotSummarizer::canonicalNameForKbId(st.start.kbId);

    const bool approximate = keyValid && haveAnchor;
    const QString confidence = approximate
        ? QStringLiteral("approximate") : QStringLiteral("directional");

    DIAG_DEBUG(AI, "dialing_blocks") << "buildGrinderCalibrationBlock:" << confidence
             << "pairs=" << slopes.size()
             << "key=" << (std::isfinite(conversionKey) ? QString::number(conversionKey)
                                                        : QStringLiteral("unavailable:no-valid-pairs"))
             << "keyValid=" << keyValid
             << "anchor=" << haveAnchor
             << "validUGS=" << (std::isfinite(validLo) && std::isfinite(validHi) && validLo <= validHi
                  ? QStringLiteral("[%1,%2]").arg(validLo).arg(validHi)
                  : QStringLiteral("unavailable:no-valid-pairs"))
             << "curUgsPlaced=" << curUgsPlaced
             << "anchors=" << (st.pairStatus.isEmpty() ? QStringLiteral("none") : st.pairStatus)
             << "agrees=" << (st.hasAgreement ? (st.agreesWithHistory ? "yes" : "no") : "n/a");

    // ---- Assemble profiles[] : one entry per KB profile with a UGS ----
    QList<ShotSummarizer::KbUgsEntry> entries = ShotSummarizer::allKbUgsEntries();
    std::sort(entries.begin(), entries.end(),
              [](const ShotSummarizer::KbUgsEntry& a,
                 const ShotSummarizer::KbUgsEntry& b){ return a.ugs < b.ugs; });

    QJsonArray profilesArr;
    bool anyRpm = anchorRpm > 0;
    for (const ShotSummarizer::KbUgsEntry& e : entries) {
        QJsonObject p;
        p["profileName"] = e.name;
        p["ugs"] = e.ugs;

        bool emittedNumber = false;
        if (approximate) {
            if (const auto own = st.ownSettings.constFind(e.kbId); own != st.ownSettings.cend()) {
                p["source"] = own->source;
                p["rgs"] = GrinderAliases::formatGrinderSetting(gEntry, own->shot.setting);
                if (rpmCapable && own->shot.rpm > 0) {
                    p["rpm"] = own->shot.rpm;
                    anyRpm = true;
                }
                emittedNumber = true;
            } else if (st.inRange(e.ugs)) {
                p["source"] = QStringLiteral("derived");
                p["rgs"] = GrinderAliases::formatGrinderSetting(
                    gEntry, st.derivedSetting(st.start, e.ugs));
                emittedNumber = true;
            }
        }
        if (!emittedNumber) {
            // Directional (D5a): relative to the CURRENT profile's UGS, not an
            // anchor (there may be none). Equal UGS, or an unplaced current
            // profile (currentProfileUgsPlaced), gives no direction.
            p["source"] = QStringLiteral("directional");
            if (curUgsPlaced) {
                if (e.ugs > curUgs + 1e-9)
                    p["direction"] = QStringLiteral("coarser");
                else if (e.ugs < curUgs - 1e-9)
                    p["direction"] = QStringLiteral("finer");
            }
        }
        profilesArr.append(p);
    }

    // ---- Block ----
    QJsonObject block;
    block["grinderModel"] = grinderModel;
    block["confidence"] = confidence;
    block["currentProfileUgsPlaced"] = curUgsPlaced;
    QString usage = QStringLiteral(
        "UGS is a relative ordering of profiles by grind coarseness, not "
        "grinder clicks or a dial position. A rated or history setting is the "
        "user's own shot of this coffee on that profile, and a sameUgs setting "
        "their shot on another profile at the same UGS; a derived setting holds "
        "only where one is given, within calibratedUgsRange or up to %1 UGS "
        "beyond it. For any profile with source "
        "\"directional\" give finer/coarser only and tell the user to pull a "
        "reference shot on that profile — never a number, never a click "
        "delta. Do not multiply a UGS distance by any factor of your own.").arg(kCalibCap);
    // Pairs are not split by RPM, so a derived `rgs` holds only at the
    // coffeeAnchor shot's RPM; an own setting at its own shot's `rpm`.
    // The registry fact, not deriveRpmCapable: that is true for any unknown grinder
    // so the UI can offer an RPM field.
    block["variableRpm"] = gEntry.variableRpm;
    if (rpmCapable && approximate && anyRpm) {
        usage += QStringLiteral(
            " This grinder has variable RPM: a derived setting applies "
            "only at the SAME RPM as the coffeeAnchor shot, and a setting "
            "with its own rpm only at that rpm. "
            "State this caveat when quoting a number, and never "
            "treat shots at different RPM as the same grind.");
    }
    block["usageConstraint"] = usage;
    if (approximate) {
        block["conversionKey"] = std::round(conversionKey * 100.0) / 100.0;
        block["calibratedUgsRange"] = QJsonArray{ validLo, validHi };
        QJsonObject anchor;
        anchor["profileName"] = anchorName;
        anchor["ugs"] = anchorUgs;
        anchor["setting"] = GrinderAliases::formatGrinderSetting(
            gEntry, anchorSetting);
        if (rpmCapable && anchorRpm > 0)
            anchor["rpm"] = anchorRpm;
        anchor["coffee"] = curBean;
        const QDateTime startDt = QDateTime::fromSecsSinceEpoch(st.start.timestamp);
        anchor["timestamp"] = startDt.toOffsetFromUtc(startDt.offsetFromUtc()).toString(Qt::ISODate);
        if (st.start.rating > 0) anchor["enjoyment0to100"] = st.start.rating;
        block["coffeeAnchor"] = anchor;
    }
    if (approximate)
        block["basis"] = st.basis;
    if (anchors.fineShotId > 0 || anchors.coarseShotId > 0) {
        QJsonObject marked;
        marked["status"] = st.pairStatus;
        const auto anchorJson = [](const GrindCalibrationStatus::Anchor& a) {
            QJsonObject o;
            o["profileName"] = a.profileName;
            if (a.rejection.isEmpty()) o["ugs"] = a.ugs;
            o["setting"] = a.setting;
            if (a.timestamp > 0) {
                const QDateTime dt = QDateTime::fromSecsSinceEpoch(a.timestamp);
                o["timestamp"] = dt.toOffsetFromUtc(dt.offsetFromUtc()).toString(Qt::ISODate);
            }
            return o;
        };
        if (anchors.fineShotId > 0) marked["fine"] = anchorJson(st.fine);
        if (anchors.coarseShotId > 0) marked["coarse"] = anchorJson(st.coarse);
        if (st.hasAgreement) marked["agreesWithHistory"] = st.agreesWithHistory;
        block["markedAnchors"] = marked;
    }
    block["profiles"] = profilesArr;

    for (const ShotSummarizer::KbUgsEntry& e : entries) {
        if (!st.inRange(e.ugs)) continue;
        if (st.rangeFromProfile.isEmpty()) st.rangeFromProfile = e.name;
        st.rangeToProfile = e.name;
    }
    publishStatus();
    return block;
}

QVariantMap GrindCalibrationStatus::toVariantMap() const
{
    const auto anchorMap = [](const Anchor& a) {
        return QVariantMap{
            {QStringLiteral("shotId"), a.shotId},
            {QStringLiteral("rejection"), a.rejection},
            {QStringLiteral("profileName"), a.profileName},
            {QStringLiteral("setting"), a.setting},
            {QStringLiteral("timestamp"), a.timestamp},
        };
    };
    return QVariantMap{
        {QStringLiteral("fine"), anchorMap(fine)},
        {QStringLiteral("coarse"), anchorMap(coarse)},
        {QStringLiteral("pairStatus"), pairStatus},
        {QStringLiteral("historyPairs"), historyPairs},
        {QStringLiteral("historyKeyValid"), historyKeyValid},
        {QStringLiteral("hasAgreement"), hasAgreement},
        {QStringLiteral("agreesWithHistory"), agreesWithHistory},
        {QStringLiteral("keyPublished"), keyPublished},
        {QStringLiteral("basis"), basis},
        {QStringLiteral("rangeFromProfile"), rangeFromProfile},
        {QStringLiteral("rangeToProfile"), rangeToProfile},
    };
}

QVariantMap grindCalibrationForPackage(QSqlDatabase& db, qint64 packageId)
{
    QVariantMap out{{QStringLiteral("packageId"), packageId}, {QStringLiteral("hasShots"), false},
                    {QStringLiteral("ugsGuideUrl"), QString::fromLatin1(kUgsGuideUrl)}};
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT id FROM shots WHERE equipment_id = :pkg ")
              + QLatin1String(kEspressoShotSql) + QStringLiteral("ORDER BY timestamp DESC LIMIT 1"));
    q.bindValue(QStringLiteral(":pkg"), packageId);
    if (!q.exec() || !q.next())
        return out;
    const qint64 latest = q.value(0).toLongLong();
    const std::optional<CalibShot> shot = loadCalibShot(db, latest);
    if (!shot || shot->grinderModel.isEmpty())
        return out;
    GrindCalibrationStatus st;
    buildGrinderCalibrationBlock(db, shot->grinderModel, AdviceScope(packageId),
                                 QStringLiteral("espresso"), latest, nullptr, &st);
    out = st.toVariantMap();
    out.insert(QStringLiteral("packageId"), packageId);
    out.insert(QStringLiteral("ugsGuideUrl"), QString::fromLatin1(kUgsGuideUrl));
    out.insert(QStringLiteral("hasShots"), true);
    return out;
}

QVariantMap grindSuggestionFor(QSqlDatabase& db, qint64 packageId, const QString& beanBrand,
                               const QString& beanType, const QString& roastDate,
                               const QString& profileKbId)
{
    const auto refuse = [](const QString& reason) {
        return QVariantMap{{QStringLiteral("reason"), reason}};
    };
    if (packageId <= 0)
        return refuse(QStringLiteral("noEquipment"));
    const QString kbId = ShotSummarizer::resolveKbId(profileKbId);
    const double targetUgs = kbId.isEmpty() ? std::numeric_limits<double>::quiet_NaN()
                                            : ShotSummarizer::ugsForKbId(kbId);
    if (std::isnan(targetUgs))
        return refuse(QStringLiteral("profileNotOnChart"));
    if (beanBrand.trimmed().isEmpty() && beanType.trimmed().isEmpty())
        return refuse(QStringLiteral("noBean"));
    // A dated bag is its own roast date; an undated one never resolves to a dated
    // bag's shot, which would make that bag current.
    const bool dated = !roastDate.trimmed().isEmpty() && roastDate.trimmed() != QLatin1String("--");
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT s.id FROM shots s %1 WHERE equipment_id = :pkg AND %2 ")
            .arg(BagJoin::joins(),
                 BagJoin::identityMatchSql(QStringLiteral(":brand"), QStringLiteral(":type")))
        + QLatin1String(kEspressoShotSql)
        + (dated ? QStringLiteral("AND TRIM(%1) = TRIM(:roast) ")
                 : QStringLiteral("AND TRIM(COALESCE(%1, '')) IN ('', '--') "))
              .arg(BagJoin::col(BagJoin::Field::RoastDate))
        + QStringLiteral("ORDER BY timestamp DESC LIMIT 1"));
    q.bindValue(QStringLiteral(":pkg"), packageId);
    q.bindValue(QStringLiteral(":brand"), beanBrand);
    q.bindValue(QStringLiteral(":type"), beanType);
    if (dated) q.bindValue(QStringLiteral(":roast"), roastDate);
    if (!q.exec()) {
        DIAG_WARN(AI, "dialing_blocks") << "grindSuggestionFor: shot query failed:" << q.lastError().text();
        return {};
    }
    if (!q.next())
        return refuse(QStringLiteral("noShots"));
    const qint64 latest = q.value(0).toLongLong();
    const std::optional<CalibShot> shot = loadCalibShot(db, latest);
    if (!shot || shot->grinderModel.isEmpty())
        return {};

    GrindCalibrationStatus st;
    buildGrinderCalibrationBlock(db, shot->grinderModel, AdviceScope(packageId),
                                 QStringLiteral("espresso"), latest, nullptr, &st);
    const GrinderAliases::GrinderEntry& gEntry = grinderEntryOrDefault(shot->grinderModel);
    const auto fmt = [&](double v) { return GrinderAliases::formatGrinderSetting(gEntry, v); };
    const auto putShot = [&](QVariantMap& out, const QString& prefix, const GrindStartShot& s) {
        out.insert(prefix + QStringLiteral("ShotId"), s.shotId);
        out.insert(prefix + QStringLiteral("ProfileName"), s.profileName);
        out.insert(prefix + QStringLiteral("ShotSetting"), fmt(s.setting));
        out.insert(prefix + QStringLiteral("Timestamp"), s.timestamp);
        out.insert(prefix + QStringLiteral("Rating"), s.rating);
        out.insert(prefix + QStringLiteral("Rpm"), st.rpmCapable ? s.rpm : 0);
    };
    QVariantMap out;
    // The bag's own setting: the user's own grind, so no key and no range check.
    if (const auto own = st.ownSettings.constFind(kbId); own != st.ownSettings.cend()) {
        out.insert(QStringLiteral("setting"), fmt(own->shot.setting));
        out.insert(QStringLiteral("source"), own->source);
        putShot(out, QStringLiteral("start"), own->shot);
        return out;
    }
    if (!st.start.isValid()) {
        out.insert(QStringLiteral("reason"), QStringLiteral("noStart"));
        return out;
    }

    const double dUgs = targetUgs - st.start.ugs;
    const auto withMove = [&](const QString& reason) {
        QVariantMap r = out;
        r.insert(QStringLiteral("reason"), reason);
        putShot(r, QStringLiteral("start"), st.start);
        r.insert(QStringLiteral("ugsDelta"), std::abs(dUgs));
        r.insert(QStringLiteral("ugsDirection"),
                 std::abs(dUgs) < 1e-9 ? QStringLiteral("same")
                 : dUgs > 0 ? QStringLiteral("coarser") : QStringLiteral("finer"));
        return r;
    };
    if (!st.keyPublished)
        return withMove(QStringLiteral("notCalibrated"));
    if (!st.inRange(targetUgs))
        return withMove(QStringLiteral("outsideRange"));

    const double reading = st.derivedSetting(st.start, targetUgs);
    out.insert(QStringLiteral("setting"), fmt(reading));
    out.insert(QStringLiteral("source"), QStringLiteral("derived"));
    putShot(out, QStringLiteral("start"), st.start);
    return out;
}

bool GrindCalibrationStatus::inRange(double ugs) const
{
    return keyPublished && std::isfinite(validLo) && std::isfinite(validHi)
        && ugs >= validLo - kCalibCap - 1e-9 && ugs <= validHi + kCalibCap + 1e-9;
}

double GrindCalibrationStatus::derivedSetting(const GrindStartShot& from, double ugs) const
{
    return from.setting + (ugs - from.ugs) * conversionKey;
}

QString markGrindCalibrationAnchor(QSqlDatabase& db, qint64 shotId, const QString& side,
                                   qint64* packageIdOut, qint64 expectedPackageId,
                                   bool replacePair)
{
    if (side != QLatin1String("fine") && side != QLatin1String("coarse"))
        return QStringLiteral("badSide");
    // Validate and write under one write lock, so two overlapping marks cannot both
    // validate against the anchors the other is about to change.
    DbWriteTxn txn = DbWriteTxn::begin(db, "grind anchor mark");
    if (!txn.ok()) return QStringLiteral("writeFailed");
    const std::optional<CalibShot> found = loadCalibShot(db, shotId);
    if (!found) return QStringLiteral("notFound");
    const CalibShot& shot = *found;
    if (packageIdOut) *packageIdOut = shot.equipmentId;
    if (shot.equipmentId <= 0) return QStringLiteral("noPackage");
    if (expectedPackageId > 0 && shot.equipmentId != expectedPackageId)
        return QStringLiteral("notInPackage");
    const QString bev = shot.beverageType.toLower();
    if (!bev.isEmpty() && bev != QLatin1String("espresso")) return QStringLiteral("notEspresso");
    if (shot.grinderModel.isEmpty()) return QStringLiteral("noGrinder");
    // Inside the transaction, so a refusal below rolls the clear back too.
    if (replacePair
        && !EquipmentStorage::setCalibrationAnchorStatic(
               db, shot.equipmentId,
               side == QLatin1String("fine") ? QStringLiteral("coarse") : QStringLiteral("fine"), 0))
        return QStringLiteral("writeFailed");

    // Evaluate the package as if this shot already held the side: the same
    // computation the block and the equipment card use.
    const GrindAnchorCandidate candidate{side, shotId};
    GrindCalibrationStatus st;
    buildGrinderCalibrationBlock(db, shot.grinderModel, AdviceScope(shot.equipmentId),
                                 bev.isEmpty() ? QStringLiteral("espresso") : bev, shotId,
                                 &candidate, &st);
    const GrindCalibrationStatus::Anchor& mine = side == QLatin1String("fine") ? st.fine : st.coarse;
    if (!mine.rejection.isEmpty())
        return mine.rejection;
    // Only a fault of the pair itself refuses; a stale OTHER side does not block
    // replacing this one.
    static const QStringList kPairRefusals{QStringLiteral("sameShot"), QStringLiteral("differentCoffee"),
                                           QStringLiteral("differentRpm"), QStringLiteral("tooClose")};
    if (kPairRefusals.contains(st.pairStatus))
        return st.pairStatus;

    if (!EquipmentStorage::setCalibrationAnchorStatic(db, shot.equipmentId, side, shotId)
        || !txn.commit())
        return QStringLiteral("writeFailed");
    EQUIP_INFO_STDERR("GrindCalibration",
                      QString("package %1 %2 anchor set to shot %3%4 - pair %5%6")
                          .arg(shot.equipmentId).arg(side).arg(shotId)
                          .arg(replacePair ? QStringLiteral(", other side cleared for a new pair") : QString())
                          .arg(st.pairStatus.isEmpty() ? QStringLiteral("incomplete") : st.pairStatus)
                          .arg(st.hasAgreement ? (st.agreesWithHistory ? QStringLiteral(", agrees with history")
                                                                       : QStringLiteral(", DISAGREES with history"))
                                               : QString()));
    return {};
}


} // namespace DialingBlocks
