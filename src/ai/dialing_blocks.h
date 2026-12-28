#pragma once

#include "dialing_helpers.h"
#include "aiconversation.h"
#include "../core/basketaliases.h"
#include "../core/puckprep.h"
#include "../history/shotprojection.h"
#include "../history/shotscope.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QtGlobal>
#include <limits>
#include <QVariantMap>

class QSqlDatabase;
class Settings;
class ProfileManager;

// Shared by `dialing` action=context (MCP) and the in-app advisor (openspec
// `add-dialing-blocks-to-advisor`).
//
// Threading: builders taking a `QSqlDatabase&` run SQL on the caller's thread,
// which MUST own a background-thread connection (`withTempDb`,
// `core/dbutils.h`). `buildSawPredictionBlock` is main-thread only: `Settings*`
// and `ProfileManager*` are not safe from a worker thread.
//
// Each builder returns an empty object/array when its preconditions don't
// hold; callers suppress the key entirely (no `null` placeholders).

namespace DialingBlocks {

// An all-time-best from years ago ran on different beans and possibly worn
// burrs; its parameters don't transfer.
constexpr qint64 kBestRecentShotWindowDays = 90;

// The pump of the longest frame (#1158). Read from the steps, NOT the runtime
// phase markers, which are merged/truncated at runtime and misread a
// flow-controlled D-Flow / Q pour as "pressure" (#1147).
//
// "" when no usable steps or no `pump` (de1app / visualizer imports): a
// confidently-wrong value is worse than an absent one.
//
// Feeds the stop-at-weight rule in ShotSummarizer::shotAnalysisSystemPrompt():
// a flow pour stopped at weight pins yield and duration, so neither is grind
// feedback (#1147).
//
// Inline so test binaries can use it without linking the DB-dependent builders.
inline QString pourControlFromProfileJson(const QString& profileJson)
{
    if (profileJson.isEmpty()) return QString();
    QJsonParseError err{};
    const QJsonObject obj =
        QJsonDocument::fromJson(profileJson.toUtf8(), &err).object();
    if (err.error != QJsonParseError::NoError) return QString();
    const QJsonArray steps = obj.value(QStringLiteral("steps")).toArray();
    if (steps.isEmpty()) return QString();

    // The longest frame, not the last, so a short trailing decline frame
    // can't flip the classification.
    QString pump;
    double maxSeconds = -1.0;
    for (const QJsonValue& sv : steps) {
        const QJsonObject step = sv.toObject();
        const QJsonValue secVal = step.value(QStringLiteral("seconds"));
        const double sec = secVal.isString()
            ? secVal.toString().toDouble()
            : secVal.toDouble();
        if (sec > maxSeconds) {
            maxSeconds = sec;
            pump = step.value(QStringLiteral("pump")).toString();
        }
    }
    if (pump.isEmpty()) return QString();
    return pump == QStringLiteral("flow")
        ? QStringLiteral("flow") : QStringLiteral("pressure");
}

// (#1158) Frame durations are maximums; under stop-at-weight a
// "Pouring (127s)" frame really runs ~25s. Stated next to the frames, it stops
// the model reading the frame ceiling as the intended shot length (#1147).
//
// The prose history blocks omit it on purpose: they tell the model not to
// comment on frame-level detail. Phrased conditionally so it stays correct if
// targetWeightG is a volume/timer fallback. Pass the target weight from the
// SAME shot as the steps.
inline QString withStopAtWeightNote(QString steps, double targetWeightG)
{
    if (steps.isEmpty() || targetWeightG <= 0) return steps;
    steps += QStringLiteral(
        "\nStop-at-weight: if a target weight is set (see targetWeightG), "
        "the shot ends when the scale reaches it — usually well before "
        "the frame durations above elapse — so the actual shot time and "
        "final yield follow the weight cutoff, not the frame timers.\n");
    return steps;
}

// One assembler for both advisor surfaces, so a new block reaches both.
struct AdvisorContextBlocks {
    QJsonArray dialInSessions;
    // Emitted INSTEAD of dialInSessions when the history query ran and matched
    // nothing. A model given no anchor invents one (it cited a "70/100 shot"
    // that appeared nowhere in its context). Empty when the query failed: a
    // failure is not evidence that nothing matched.
    QJsonObject noDialInHistory;
    QJsonObject bestRecentShot;
    QJsonObject grinderContext;
    QJsonObject grinderCalibration;
    QJsonArray recentAdvice;
};

constexpr int kRecentAdviceTurns = 3;
constexpr int kDialInHistoryLimit = 5;

// `dialing` action=context omits the calibration table (#1164): ~33 rows that
// change only with dial-in history and matter only when weighing a profile
// switch, so the MCP client fetches it on demand from
// `dialing` action=grinder_calibration. The one-shot advisor paths include it
// because they have no follow-up tool call.
//
// A parameter, never a second assembler: a hand-written copy at the MCP tool
// left that surface with no `noDialInHistory` block.
enum class GrinderCalibration { Include, Omit };

// `recentAssistantTurns` is passed in because loading it needs AIConversation,
// whose QSettings and network dependencies would then reach the narrow
// decenza_dialingblockslib that tst_dialing_blocks links. Callers load it with
// kRecentAdviceTurns.
AdvisorContextBlocks buildAdvisorContextBlocks(
    QSqlDatabase& db,
    const ShotProjection& shot,
    qint64 resolvedShotId,
    const QList<AIConversation::HistoricalAssistantTurn>& recentAssistantTurns,
    int historyLimit = kDialInHistoryLimit,
    GrinderCalibration calibration = GrinderCalibration::Include);

// A session is a run of shots on the same profile within ~60 minutes of each
// other. An empty return means "matched nothing" only when `queryRan` comes
// back true; on false the caller must stay silent rather than state an absence.
QJsonArray buildDialInSessionsBlock(QSqlDatabase& db,
                                    const QString& profileKbId,
                                    const AdviceScope& scope,
                                    qint64 resolvedShotId,
                                    int historyLimit,
                                    bool* queryRan = nullptr);

// Names the equipment package matched on (DialingHelpers::equipmentSetToJson)
// so the model sees the filter rather than inferring one.
QJsonObject buildNoDialInHistoryBlock(const ShotProjection& shot);

// Highest-rated shot on the profile within `kBestRecentShotWindowDays`, with a
// `changeFromBest` diff against `currentShot`. Empty when none is rated or
// `profileKbId` is empty.
QJsonObject buildBestRecentShotBlock(QSqlDatabase& db,
                                     const QString& profileKbId,
                                     const AdviceScope& scope,
                                     qint64 resolvedShotId,
                                     const ShotProjection& currentShot);

// Bean-scoped, falling back to cross-bean. Empty when `grinderModel` is empty
// or both queries return no rows.
QJsonObject buildGrinderContextBlock(QSqlDatabase& db,
                                     const QString& grinderModel,
                                     const AdviceScope& scope,
                                     const QString& beverageType,
                                     const QString& beanBrand);

// `currentBean` block for the resolved shot. Every field comes from the shot's
// saved metadata only, never from `Settings::dye()` or other live machine
// state, so both surfaces produce byte-equivalent JSON for the same shot.
//
// A small struct rather than `ShotProjection`, so the in-app advisor (which
// carries a `ShotSummary`) can call the helper without building a projection.
struct CurrentBeanBlockInputs {
    // Basket specs and the puck-prep rollup are DERIVED in buildCurrentBeanBlock
    // from BasketAliases / PuckPrep; the caller supplies identity only.
    DialingHelpers::ShotIdentity identity;

    QString roastLevel;
    // The day the shot was pulled (local ISO date): what the freshness dates are
    // measured to.
    QString referenceDate;
    QString grinderSetting;
    // Grinder RPM (0 = unset / not an adjustable-RPM grinder): a second grind
    // axis, so the advisor can qualify numeric recommendations.
    int rpm = 0;
    double doseWeightG = 0;
    // Compact-JSON linked-bean snapshot ("" = unlinked, Visualizer canonical
    // or Bean Base sourced), parsed into a `beanBase` sub-object.
    QString beanBaseJson;
};

// The one mapping both `dialing` action=context (MCP) and the advisor's
// `summarizeFromHistory` use. Inline so test binaries that link only
// shotsummarizer.cpp pick it up without dialing_blocks.cpp.
inline CurrentBeanBlockInputs beanInputsFromProjection(const ShotProjection& sd)
{
    CurrentBeanBlockInputs in;
    in.identity = DialingHelpers::identityFromShot(sd);
    in.roastLevel = sd.roastLevel;
    in.referenceDate = DialingHelpers::shotLocalDate(sd);
    in.grinderSetting = sd.grinderSetting;
    in.rpm = static_cast<int>(sd.rpm);
    in.doseWeightG = sd.doseWeightG;
    in.beanBaseJson = sd.beanBaseJson;
    return in;
}

// Inline so test binaries that link only `shotsummarizer.cpp` can use it
// without the DB-dependent builders in `dialing_blocks.cpp`.
inline QJsonObject buildCurrentBeanBlock(const CurrentBeanBlockInputs& in)
{
    QJsonObject bean;
    bean["brand"] = in.identity.beanBrand;
    bean["type"] = in.identity.beanType;
    bean["roastLevel"] = in.roastLevel;
    bean["grinderBrand"] = in.identity.grinderBrand;
    bean["grinderModel"] = in.identity.grinderModel;
    bean["grinderBurrs"] = in.identity.grinderBurrs;
    bean["grinderSetting"] = in.grinderSetting;
    if (in.rpm > 0)
        bean["rpm"] = in.rpm;
    bean["doseWeightG"] = in.doseWeightG;

    // A custom basket carries identity alone. relativeFlow is a directional
    // word, not an ordered scale (add-basket-equipment).
    if (!in.identity.basketBrand.isEmpty() || !in.identity.basketModel.isEmpty()) {
        QJsonObject basket;
        basket["brand"] = in.identity.basketBrand;
        basket["model"] = in.identity.basketModel;
        if (const BasketAliases::BasketEntry* e =
                BasketAliases::findEntry(in.identity.basketBrand, in.identity.basketModel)) {
            basket["wallProfile"] = BasketAliases::wallProfileName(e->wall);
            basket["relativeFlow"] = BasketAliases::flowRateName(e->flow);
            basket["precision"] = e->precision;
            if (e->doseMaxG > 0) {
                QJsonObject dose;
                dose["min"] = e->doseMinG;
                dose["max"] = e->doseMaxG;
                basket["doseRangeG"] = dose;
            }
        }
        bean["basket"] = basket;
    }

    // The advisor branches its channeling guidance on `distribution`
    // ("none/light → fix prep" vs "thorough → grind/dose") (add-puckprep-equipment).
    if (!in.identity.puckPrep.isEmpty()) {
        QJsonObject puck;
        for (const QString& k : PuckPrep::flagKeys())
            puck[k] = PuckPrep::has(in.identity.puckPrep, k);
        puck["distribution"] = PuckPrep::distribution(in.identity.puckPrep);
        bean["puckPrep"] = puck;
    }

    const QJsonObject freshness = DialingHelpers::buildBeanFreshness(
        in.identity.roastDate, in.identity.frozenDate, in.identity.defrostDate, in.identity.storageHint,
        in.identity.openedDate, in.referenceDate);
    if (!freshness.isEmpty())
        bean["beanFreshness"] = freshness;

    // roasterTastingNotes is the roaster's flavor EXPECTATION, which the AI
    // compares against the user's tasting feedback to pick an extraction
    // direction; roastedFor flags filter roasts pulled as espresso.
    if (!in.beanBaseJson.isEmpty()) {
        const QJsonObject src = QJsonDocument::fromJson(in.beanBaseJson.toUtf8()).object();
        QJsonObject bb;
        auto put = [&](const char* outKey, const char* srcKey) {
            const QString v = src.value(QLatin1String(srcKey)).toString();
            if (!v.isEmpty()) bb[QLatin1String(outKey)] = v;
        };
        put("roasterTastingNotes", "tastingNotes");
        put("description", "description");
        put("origin", "origin");
        put("region", "region");
        put("producer", "producer");
        put("variety", "variety");
        put("process", "process");
        put("roastLevel", "degree");          // Bean Base's richer string, e.g. "Light To Medium-light"
        put("roastedFor", "beanType");        // "Espresso" | "Filter" | "Omni"
        put("harvest", "harvest");
        // Canonical-sourced blobs carry a single `elevation` display string;
        // Bean Base-sourced blobs carry numeric min/max. Pass through both.
        put("elevation", "elevation");
        const int loM = src.value(QLatin1String("minElevationM")).toInt();
        const int hiM = src.value(QLatin1String("maxElevationM")).toInt();
        if (loM > 0) bb["minElevationM"] = loM;
        if (hiM > 0) bb["maxElevationM"] = hiM;
        if (!bb.isEmpty())
            bean["beanBase"] = bb;
    }

    return bean;
}

// Per-user cross-profile grinder calibration block (#1223, openspec
// `fix-grinder-calibration-cross-profile`). Model:
//   grind(profile, coffeeBatch) ≈ batchBaseline + UGS·conversionKey
// `conversionKey` is mined from WITHIN-ROAST-BATCH paired slopes (same batch,
// two profiles), which cancels the per-batch baseline that makes a pooled
// all-coffee slope wrong-signed. It is gated dimensionlessly (IQR ≤
// ratio·|key|, grinder-portable; ten or more pairs publish without the gate)
// and is a per-grinder runtime value, never a shipped constant. Numbers start
// from the highest-rated, else the latest good, shot of the CURRENT roast batch
// and are never extrapolated past a hard UGS cap. With no usable signal the
// block is *directional*: each profile carries only finer/coarser from KB UGS
// ordering vs the current profile, never a fabricated number. `confidence` is
// `"approximate"` (a key is published and the coffee has a starting shot) or
// `"directional"`. `resolvedShotId` supplies the current roast batch and
// current-profile UGS.
//
// Empty when `grinderModel` is empty, `beverageType` is filter / pourover, the
// resolved shot is invalid, the history query fails, or the package has no
// dialed-in shots; otherwise directional at minimum.
//
// The package's optional fine/coarse anchors (add-grinder-ugs-calibration)
// count as one more within-batch pair; `markedAnchors` and `basis` appear only
// when they matter.
//
// `candidate` evaluates one anchor side as if it held a different shot (mark
// validation); `status` receives what the equipment card and the review page
// show. Both come from the same computation as the block, so the AI, the card
// and the mark check cannot disagree.
struct GrindAnchorCandidate {
    QString side;     // "fine" | "coarse"
    qint64 shotId = 0;
};

// A shot the grind numbers rest on: the calibration's starting shot, or a profile's
// own setting (add-genius-grind-widget).
struct GrindStartShot {
    qint64 shotId = 0;     // 0 = none
    QString kbId;
    QString profileName;   // the shot's own profile title (the knowledge-base name if it has none)
    double ugs = std::numeric_limits<double>::quiet_NaN();
    double setting = std::numeric_limits<double>::quiet_NaN();
    qint64 timestamp = 0;  // epoch seconds
    int rating = 0;        // 0 = unrated
    int rpm = 0;           // 0 = none recorded
    bool isValid() const { return shotId > 0; }
};

// A profile's own setting from the current bag.
struct GrindOwnSetting {
    GrindStartShot shot;
    QString source;        // rated | history | sameUgs
};

struct GrindCalibrationStatus {
    struct Anchor {
        qint64 shotId = 0;     // 0 = unset
        QString rejection;     // empty = counts; else a refusal code (notEspresso, tooLight,
                               // badged, noSetting, noUgs, noBean, notInPackage)
        QString profileName;
        double ugs = 0.0;
        QString setting;       // formatted for the grinder
        qint64 timestamp = 0;  // epoch seconds
    };
    Anchor fine;
    Anchor coarse;
    // "" (no anchors), valid, missingFine, missingCoarse, fineIneligible,
    // coarseIneligible, sameShot, differentCoffee, differentRpm, tooClose
    QString pairStatus;
    double anchorSlope = std::numeric_limits<double>::quiet_NaN();
    int historyPairs = 0;
    bool historyKeyValid = false;       // mined pairs alone pass the Phase 1 gate
    bool hasAgreement = false;          // agreesWithHistory is meaningful
    bool agreesWithHistory = false;
    bool keyPublished = false;
    double conversionKey = std::numeric_limits<double>::quiet_NaN();
    QString basis;                      // "", history, anchors, both
    QString rangeFromProfile;           // KB profiles at the ends of the numeric window
    QString rangeToProfile;
    double validLo = std::numeric_limits<double>::quiet_NaN();  // validated UGS window
    double validHi = std::numeric_limits<double>::quiet_NaN();
    GrindStartShot start;               // the intercept every derived number moves from
    QHash<QString, GrindOwnSetting> ownSettings;  // kbId -> the bag's own setting
    bool rpmCapable = false;            // EquipmentStorage::deriveRpmCapable for the package's grinder
    // A published key, and `ugs` inside the validated window plus the extrapolation cap.
    bool inRange(double ugs) const;
    // `from`'s setting moved to `ugs` by the key. Meaningful only when inRange(ugs).
    double derivedSetting(const GrindStartShot& from, double ugs) const;
    QVariantMap toVariantMap() const;
};

QJsonObject buildGrinderCalibrationBlock(QSqlDatabase& db,
                                         const QString& grinderModel,
                                         const AdviceScope& scope,
                                         const QString& beverageType,
                                         qint64 resolvedShotId,
                                         const GrindAnchorCandidate* candidate = nullptr,
                                         GrindCalibrationStatus* status = nullptr);

inline constexpr double kMinAnchorSpanUgs = 2.0;

// The UGS chart author's own guide, linked (never paraphrased) by the app and web.
inline constexpr const char* kUgsGuideUrl = "https://videoblurb.com/UGS/";

// The calibration status of an equipment package, computed against its latest
// espresso shot. An empty map when the package has no espresso shot or grinder.
QVariantMap grindCalibrationForPackage(QSqlDatabase& db, qint64 packageId);

// The grind suggestion for the profile with KB id `profileKbId` (as the profile catalog
// resolves it) on this bag and equipment (recipe wizard and Genius Grind widget). A profile the bag has its own setting for gets it with or
// without a key; any other is the starting shot moved by the key.
// {setting, source (rated | history | sameUgs | derived), start* fields
// (startShotSetting is the shot's own setting)}. Without a number: {reason
// (noEquipment | profileNotOnChart | noBean | noShots | noStart | notCalibrated |
// outsideRange)}; notCalibrated and outsideRange also carry the start* fields,
// ugsDelta and ugsDirection. An empty map when the
// history cannot be read or the shot has no grinder.
QVariantMap grindSuggestionFor(QSqlDatabase& db, qint64 packageId, const QString& beanBrand,
                               const QString& beanType, const QString& roastDate,
                               const QString& profileKbId);

// Undated shots of one coffee more than this far apart belong to different bags.
constexpr qint64 kUndatedBatchGapDays = 90;

// Mark `shotId` as its package's `side` anchor. Returns an empty string on
// success, else the refusal code (the per-shot codes above, notFound, noPackage,
// noGrinder, writeFailed, or a pair status). Nothing is written on refusal.
// `expectedPackageId` > 0 refuses ("notInPackage") a shot that now belongs to
// another package. `replacePair` first clears the other side, so this shot starts a
// new pair (on any bag) instead of being judged against the old one.
QString markGrindCalibrationAnchor(QSqlDatabase& db, qint64 shotId, const QString& side,
                                   qint64* packageIdOut = nullptr, qint64 expectedPackageId = 0,
                                   bool replacePair = false);

// Empty when, in this order (so tests can exercise each gate in isolation):
// the shot is not espresso; it lacks usable flow samples in the last 2
// seconds; `settings` or `profileManager` is null; the calibration domain's
// `currentScaleType()` is empty; `ProfileManager::baseProfileName()` is empty.
QJsonObject buildSawPredictionBlock(Settings* settings,
                                    ProfileManager* profileManager,
                                    const ShotProjection& currentShot);

// One `structuredNext` block (ShotSummarizer's "Response Format" schema) as
// short fragments. Shared by `buildRecentAdviceBlock`'s fallback when the model
// omitted `reasoning` and AIManager::emitRecentShotContext.
struct StructuredNextSummary {
    QStringList predictedParts;  // "grinder 4.75", "dose 18.0g", "stop at 36.0g", "profile X"
    QStringList expectedParts;   // "32-38s", "1.0-1.5 ml/s", "6.0-9.0 bar"
};

inline StructuredNextSummary summarizeStructuredNext(const QJsonObject& sn)
{
    StructuredNextSummary out;
    if (sn.contains(QStringLiteral("grinderSetting")))
        out.predictedParts << QStringLiteral("grinder %1").arg(sn.value("grinderSetting").toString());
    // A number field shows only as a positive JSON number; a string or null
    // would otherwise read as 0.
    const auto positive = [&sn](const char* key) {
        const QJsonValue v = sn.value(QLatin1String(key));
        return v.isDouble() && v.toDouble() > 0.0;
    };
    if (positive("rpm"))
        out.predictedParts << QStringLiteral("%1 RPM").arg(sn.value("rpm").toInt());
    if (positive("doseG"))
        out.predictedParts << QStringLiteral("dose %1g").arg(sn.value("doseG").toDouble(), 0, 'f', 1);
    if (positive("targetWeightG"))
        out.predictedParts << QStringLiteral("stop at %1g").arg(sn.value("targetWeightG").toDouble(), 0, 'f', 1);
    if (sn.contains(QStringLiteral("profileTitle")))
        out.predictedParts << QStringLiteral("profile %1").arg(sn.value("profileTitle").toString());

    const QJsonArray dur = sn.value(QStringLiteral("expectedDurationSec")).toArray();
    const QJsonArray flow = sn.value(QStringLiteral("expectedFlowMlPerSec")).toArray();
    const QJsonArray pressure = sn.value(QStringLiteral("expectedPeakPressureBar")).toArray();
    if (dur.size() == 2)
        out.expectedParts << QStringLiteral("%1-%2s")
            .arg(dur.at(0).toDouble(), 0, 'f', 0).arg(dur.at(1).toDouble(), 0, 'f', 0);
    if (flow.size() == 2)
        out.expectedParts << QStringLiteral("%1-%2 ml/s")
            .arg(flow.at(0).toDouble(), 0, 'f', 1).arg(flow.at(1).toDouble(), 0, 'f', 1);
    if (pressure.size() == 2)
        out.expectedParts << QStringLiteral("%1-%2 bar")
            .arg(pressure.at(0).toDouble(), 0, 'f', 1).arg(pressure.at(1).toDouble(), 0, 'f', 1);
    return out;
}

// Closed-loop coaching (#1053). Turns come from
// `AIConversation::recentAssistantTurns(max)` (in-app) or
// `AIConversation::loadRecentAssistantTurnsForKey(...)` (MCP).
struct RecentAdviceInputs {
    QList<AIConversation::HistoricalAssistantTurn> turns;  // most-recent-first; caller-capped
    QString currentProfileKbId;
    qint64 currentShotId = 0;  // excluded from follow-up lookup
};

// Pairs each turn with the user's follow-up shot on the same profile. Turns
// that don't qualify (cross-profile, no follow-up shot yet) are skipped without
// consuming a turnsAgo slot.
QJsonArray buildRecentAdviceBlock(QSqlDatabase& db,
                                  const RecentAdviceInputs& in);

} // namespace DialingBlocks
