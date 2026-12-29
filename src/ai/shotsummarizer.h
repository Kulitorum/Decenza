#pragma once

#include <QObject>
#include <QString>
#include <QList>
#include <QMap>
#include <QVector>
#include <QPointF>
#include <QVariant>
#include <atomic>
#include <limits>

#include "../history/shotprojection.h"
#include "shotanalysis.h"  // ShotAnalysis::ExpertBand — expertBandForKbId return type (D14)
#include "dialing_blocks.h"  // CurrentBeanBlockInputs — carried on ShotSummary
struct HistoryPhaseMarker;

struct PhaseSummary {
    QString name;
    double startTime = 0;
    double endTime = 0;
    double duration = 0;
    bool isFlowMode = false;

    // Pressure metrics (bar)
    double avgPressure = 0;
    double maxPressure = 0;
    double minPressure = 0;
    double pressureAtStart = 0;
    double pressureAtMiddle = 0;
    double pressureAtEnd = 0;

    // Flow metrics (mL/s)
    double avgFlow = 0;
    double maxFlow = 0;
    double minFlow = 0;
    double flowAtStart = 0;
    double flowAtMiddle = 0;
    double flowAtEnd = 0;

    // Temperature metrics (C)
    double avgTemperature = 0;

    double weightGained = 0;
};

struct ShotSummary {
    // Profile info
    QString profileTitle;
    QString profileType;
    QString profileNotes;
    QString profileAuthor;
    QString beverageType;   // "espresso", "filter", etc.

    // Overall metrics
    double totalDuration = 0;
    double doseWeight = 0;
    double finalWeight = 0;
    double targetWeight = 0;   // Profile's target yield (0 = not set)
    double ratio = 0;  // finalWeight / doseWeight

    QList<PhaseSummary> phases;

    QVector<QPointF> pressureCurve;
    QVector<QPointF> flowCurve;
    QVector<QPointF> tempCurve;
    QVector<QPointF> weightCurve;

    QVector<QPointF> pressureGoalCurve;
    QVector<QPointF> flowGoalCurve;
    QVector<QPointF> tempGoalCurve;

    // From DB, or computed at summarize time.
    QString profileKbId;

    // The same list the in-app Shot Summary dialog shows: QVariantMaps with
    // "text" and "type" ("good" | "caution" | "warning" | "observation" |
    // "verdict"). Sharing it keeps the suppression cascade in one place.
    // See docs/SHOT_REVIEW.md §3.
    QVariantList summaryLines;

    // The cascade dominator, for callers that must not re-run detectors.
    bool pourTruncatedDetected = false;

    QString profileSteps;

    // 0 = not set.
    double targetTemperatureC = 0;

    // 0 = not set.
    double recommendedDoseG = 0;

    // From the shot's saved record, not a live-DYE snapshot.
    QString beanBrand;
    QString beanType;
    QString roastDate;
    QString roastLevel;
    QString grinderBrand;
    QString grinderModel;
    QString grinderBurrs;
    QString grinderSetting;
    int rpm = 0;  // 0 = unset / non-adjustable grinder
    // Compact-JSON Bean Base snapshot; "" = unlinked.
    QString beanBaseJson;
    double drinkTds = 0;
    double drinkEy = 0;
    int enjoymentScore = 0;
    QString tastingNotes;
    // "sour"|"balanced"|"bitter" and "thin"|"medium"|"heavy"; "" = unset.
    // Count as tasting feedback for the advisor's "did it taste?" gate
    // (add-ai-taste-intake).
    QString tasteBalance;
    QString tasteBody;

    // Why the shot ended (#1161 surface, #1280 prompt anchor): one of
    // "weight" | "volume" | "manual" | "profileEnd" | "". Emitted into the
    // shot block only for {manual, weight, volume}, same gating as
    // dialing_blocks.cpp, so the LLM does not invent a stop reason when
    // yieldG looks short.
    QString stoppedBy;

    // The authoritative bean/grinder identity, shared with dialing action=context
    // so the two cannot drift. The flat fields above mirror a subset for the
    // prose body and the `shot` block; keep them in sync.
    DialingBlocks::CurrentBeanBlockInputs beanInputs;

    // PORTAL analysis/status from the shared projection; includes invalid measurements.
    QVariantMap portalAnalysis;
};

class ShotSummarizer : public QObject {
    Q_OBJECT

public:
    static QJsonObject buildPortalBlock(const QVariantMap& analysis);
    explicit ShotSummarizer(QObject* parent = nullptr);

    // No live/ShotMetadata path: a fresh shot is saved before any AI window
    // opens and reaches the advisor via onShotReady.
    ShotSummary summarizeFromHistory(const ShotProjection& shotData) const;

    // Key names mirror dialing action=context's response so one system prompt
    // reads either surface. Byte-stable for identical input, so prompt
    // caching keeps hitting.
    QString buildUserPrompt(const ShotSummary& summary) const;

    // Compact: indentation is ~20% of the payload's tokens on Sonnet 5.5, and
    // this part changes every shot, so no cache spans shots.
    static QString serializePayload(const QJsonObject& payload);

    // The unserialized envelope, so callers with DB scope can append
    // `dialInSessions`, `bestRecentShot`, `sawPrediction` and `grinderContext`.
    QJsonObject buildUserPromptObject(const ShotSummary& summary) const;

    // Fields shared by the advisor and MCP dialing context.
    QJsonObject buildDialingContext(const ShotSummary& summary) const;

    QString buildShotAnalysisProse(const ShotSummary& summary) const;

    static QString systemPrompt(const QString& beverageType = "espresso");
    static QString espressoSystemPrompt();
    static QString filterSystemPrompt();

    // Dial-in reference tables are espresso only. A set profileKbId bypasses
    // fuzzy matching; profileType is the fallback for custom-titled profiles.
    static QString shotAnalysisSystemPrompt(const QString& beverageType, const QString& profileTitle,
                                               const QString& profileType = QString(),
                                               const QString& profileKbId = QString());
    static QString shotAnalysisSystemPrompt(const ShotProjection& shot);

    // The KB entry matched to a profile, under its heading; empty when none matches.
    static QString profileKnowledgeSection(const QString& profileTitle, const QString& profileType,
                                           const QString& profileKbId);
    static QString profileKnowledgeSection(const ShotProjection& shot);

    // Empty if no match.
    static QString computeProfileKbId(const QString& profileTitle, const QString& editorType = QString());

    // Empty string if no match.
    static QString findProfileSection(const QString& profileTitle, const QString& profileType = QString());
    // light/medium-light/medium/medium-dark/dark. Empty = no claim or
    // unresolved title.
    static QStringList roastAffinityForTitle(const QString& profileTitle);
    // "finer" | "coarser" | "same" | "" (either UGS unknown). A filter-family
    // profile counts as coarser than any profile with a UGS. DIRECTION ONLY:
    // per the KB's own rule, UGS distance never maps to a grinder-click count.
    static QString grindDirectionBetweenKbIds(const QString& sourceKbId, const QString& targetKbId);

    // No fuzzy matching; empty if absent. Lets MCP ship one profile's entry
    // without the system prompt, reference tables and catalog (#987).
    static QString profileKnowledgeForKbId(const QString& profileKbId);

    // Empty if kbId is not found.
    static QStringList getAnalysisFlags(const QString& kbId);

    // === Candidate-set accessors (resolve-profile-kb-by-shape) ===
    //
    // A profile resolved by SHAPE can match several KB entries at once.
    // Collapsing that to a winner would assert an identity the shape never
    // established, so the set is carried through and each fact transfers by
    // which error it risks:
    //
    //   - A flag silencing a SHAPE-DERIVED diagnosis takes the UNION: the
    //     structure is shared by construction, and missing it calls a
    //     deliberate curve a fault. Missing beats wrong.
    //   - A flag disabling a detector reading PHYSICS requires UNANIMITY:
    //     one member's say-so would hide a genuinely faulty shot.
    //   - Assertive facts (expert band, UGS) require UNANIMITY and are
    //     withheld otherwise: they are NUMBERS a re-tuned derivative may have
    //     moved. Withholding is a strict no-op.
    //
    // Anything unclassified defaults to unanimity. A single-member set
    // degenerates to the plain single-id lookup.
    static QStringList getAnalysisFlags(const QStringList& kbIds);
    static double ugsForKbIds(const QStringList& kbIds);

    // The skipCatalog entries of profile_knowledge.json, which apply across
    // profiles. Not for filter/pour-over beverage types.
    static QString crossProfileReferenceContent();

    // `kbId` is any value resolveKbInput accepts. `ugsForKbId` is NaN when
    // unresolved or the entry has no `ugs`. `ugsInferredForKbId`: estimated,
    // not a two-anchor calibration. `canonicalNameForKbId` is empty when
    // unresolved. `allKbUgsEntries` has one entry per identity with a UGS.
    static double ugsForKbId(const QString& kbId);
    static bool ugsInferredForKbId(const QString& kbId);
    static QString canonicalNameForKbId(const QString& kbId);

    // Accepts a current `id` OR a legacy normalized title/alias from old shot
    // records (D14a); "" when unresolved, never fuzzy. Group/dedupe on this:
    // declared-equivalent titles ("D-Flow / Q" ≡ "Damian's Q") collapse to
    // one `id`, which canonicalNameForKbId's displayName cannot do.
    static QString resolveKbId(const QString& kbIdOrAlias);

    struct KbUgsEntry {
        QString kbId;
        QString name;               // displayName
        double ugs       = std::numeric_limits<double>::quiet_NaN();
        bool ugsInferred = false;
    };
    static QList<KbUgsEntry> allKbUgsEntries();

    // The type is owned by ShotAnalysis so analyzeShot need not depend on
    // ShotSummarizer. Looked up on every call rather than stored on the shot,
    // so a KB correction applies retroactively (recompute-on-load). A
    // malformed band degrades to std::nullopt, never a wrong band. A profile
    // has a band iff a cited source states a pressure-peak OR extraction-flow
    // band for it.
    static std::optional<ShotAnalysis::ExpertBand>
    expertBandForKbId(const QString& kbId);

    // Candidate-set form (see the block above getAnalysisFlags(QStringList)):
    // a disputed band yields std::nullopt. On the shipped set, of the TWO
    // shape buckets with more than one entry, ONE disagrees (d-flow has no
    // band, d-flow-la-pavoni-variant cites 6–9 bar); the other
    // ({gentle-flat-long-preinfusion-family, preinfuse-then-45ml-of-water})
    // agrees on none. Both numbers are pinned by
    // tst_shotsummarizer::collidingBucketsDisagreeOnAssertiveFactsButAgreeOnSuppression;
    // re-derive them from that test rather than trusting this sentence.
    static std::optional<ShotAnalysis::ExpertBand>
    expertBandForKbIds(const QStringList& kbIds);

    // Curve helpers — pure functions, static so file-scope helpers here
    // (makeWholeShotPhase) and ShotComparison's metrics share one implementation.
    static double findValueAtTime(const QVector<QPointF>& data, double time);
    static double calculateAverage(const QVector<QPointF>& data, double startTime, double endTime);
    static double calculateMax(const QVector<QPointF>& data, double startTime, double endTime);
    static double calculateMin(const QVector<QPointF>& data, double startTime, double endTime);
private:
    static QString profileTypeDescription(const QString& editorType);
    // A synthetic single phase spanning the full shot, for shots with no
    // phase markers (legacy shots, or aborted before frame 0 emitted).
    static PhaseSummary makeWholeShotPhase(const QVector<QPointF>& pressure,
                                           const QVector<QPointF>& flow,
                                           const QVector<QPointF>& temperature,
                                           const QVector<QPointF>& weight,
                                           double totalDuration);
    // Skips phases with `endTime <= startTime`, but the caller's parallel
    // HistoryPhaseMarker list keeps them, so the marker stream `analyzeShot`
    // consumes is unaffected.
    static QList<PhaseSummary> buildPhaseSummariesForRange(
        const QVector<QPointF>& pressure,
        const QVector<QPointF>& flow,
        const QVector<QPointF>& temperature,
        const QVector<QPointF>& weight,
        const QList<HistoryPhaseMarker>& markers,
        double totalDuration);
    // Precondition: `summary.beverageType`, `totalDuration` and `finalWeight`
    // are already populated. A forgotten `finalWeight` stays 0.0 and silently
    // disables the grind-vs-yield arms.
    //
    // The slow path of `summarizeFromHistory()`; its fast path consumes the
    // pre-computed `summaryLines` + `detectorResults.pourTruncated` from
    // `convertShotRecord` instead (PR Kulitorum/Decenza#939, D).
    void runShotAnalysisAndPopulate(ShotSummary& summary,
        const QVector<QPointF>& pressure,
        const QVector<QPointF>& flow,
        const QVector<QPointF>& weight,
        const QVector<QPointF>& conductanceDerivative,
        const QList<HistoryPhaseMarker>& markers,
        const QVector<QPointF>& pressureGoal,
        const QVector<QPointF>& flowGoal,
        const QStringList& analysisFlags,
        // The KB candidate set from resolveProfileKb() on the shot's OWN
        // stored profile. Not derived from summary.profileKbId: that column
        // holds a TITLE resolution only, so the Arm 1 gate and expert band
        // would disagree with the shape-resolved analysisFlags. Empty means
        // genuinely no context (resolve-profile-kb-by-shape).
        const QStringList& kbIds,
        double firstFrameSeconds,
        double targetWeightG,
        int frameCount,
        const QVector<double>& framePressureLimitsBar) const;

    // Shared prompt sections
    static QString sharedCorePhilosophy();
    static QString sharedGrinderGuidance();
    static QString sharedBeanKnowledge();
    static QString sharedForbiddenSimplifications();
    static QString sharedResponseGuidelines();

    // Parsed from the validated resources/ai/profile_knowledge.json
    // (restructure-kb-as-validated-json).
    struct ProfileKnowledge {
        QString id;         // The ONLY key.
        QString name;       // displayName; never a key.
        QString content;    // Assembled LLM blob (re-authored prose + the
                            // struct-rendered cited band sentence, D9).
        QStringList analysisFlags;
        QStringList roastAffinity;     // empty = no claim (add-recipe-wizard-tea)
        bool skipCatalog = false;      // cross-cutting reference, not a profile
        QString family;                // validated-enum cluster tag ("" if skipCatalog)
        double ugs = std::numeric_limits<double>::quiet_NaN();
        bool ugsInferred = false;
        // Cited expert band (absent → std::nullopt → strict no-op, D6).
        std::optional<ShotAnalysis::ExpertBand> expertBand;
    };
    // Keyed by `id` — exactly one entry per canonical identity.
    static QMap<QString, ProfileKnowledge> s_profileKnowledge;
    // displayName + alsoMatches + editor-type defaults. A miss falls to the
    // profile-prefix step.
    static QMap<QString, QString> s_aliasToId;
    // For the longest-boundary-prefix step (#1198). Excludes the
    // defaultForEditorType entries (D2: editors are namespaces, not profile
    // anchors) and __editor_default__. Sorted longest-key-first so the first
    // boundary hit is the longest match (D1, D5).
    struct ProfileAlias { QString key; QString id; };
    static QList<ProfileAlias> s_profileAliases;
    static std::atomic<bool> s_knowledgeLoaded;
    static void loadProfileKnowledge();
    static QString matchProfileKey(const QMap<QString, ProfileKnowledge>& knowledge,
                                   const QString& profileTitle, const QString& editorTypeHint);
    // #1198, D1–D5. `normalizedKey` is already normalizeProfileKey'd. Prefix
    // only, never substring; "" when no alias matches.
    static QString profilePrefixResolve(const QString& normalizedKey);
    // Same contract as resolveKbId. id-passthrough → exact alias →
    // profile-prefix (#1198).
    static QString resolveKbInput(const QString& kbId);

    // One line per KB profile, for cross-profile awareness.
    static QString s_profileCatalog;
    static void buildProfileCatalog();

    // Shared by the in-app AI and MCP.
    static const QString& dialInReference();

    static QString s_crossProfileReference;
    static void buildCrossProfileReference();
};
