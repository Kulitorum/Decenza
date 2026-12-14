// Profile-knowledge resolution cluster (restructure-kb-as-validated-json).
//
// A separate TU because these `ShotSummarizer::` statics depend only on the
// `:/ai/*` resources, NOT on the prompt/summary/dialing machinery, so offline
// consumers (the `shot_eval` tool, tst_shotrecord_cache) link a lean closure
// ({this TU} + ai.qrc).
//
// DATA SOURCE: resources/ai/profile_knowledge.json (schema:
// resources/ai/profile_knowledge.schema.json; build-time gate:
// tools/validate_kb.py).
#include "core/diagnosticlogging.h"
#include "shotsummarizer.h"
#include "shotanalysis.h"  // ShotAnalysis::ExpertBand (expertBandForKbId return)

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <QFile>
#include <QTextStream>
#include <QStringList>
#include <QSet>
#include <QHash>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QMutex>
#include <QMutexLocker>
#include <QDebug>

QMap<QString, ShotSummarizer::ProfileKnowledge> ShotSummarizer::s_profileKnowledge;
QMap<QString, QString> ShotSummarizer::s_aliasToId;
QList<ShotSummarizer::ProfileAlias> ShotSummarizer::s_profileAliases;
std::atomic<bool> ShotSummarizer::s_knowledgeLoaded{false};

QString ShotSummarizer::s_profileCatalog;

QString ShotSummarizer::s_crossProfileReference;

static QString normalizeProfileKey(const QString& key)
{
    QString normalized = key.toLower().trimmed();
    normalized.replace(QChar(0x00E9), 'e');  // é
    normalized.replace(QChar(0x00E8), 'e');  // è
    normalized.replace(QChar(0x00EA), 'e');  // ê
    normalized.replace(QChar(0x00EB), 'e');  // ë
    normalized.replace(QStringLiteral(" & "), QStringLiteral(" and "));
    return normalized;
}

// Does NOT trust tools/validate_kb.py: the ExpertBand factories check
// lo<hi / positivity via Q_ASSERT only,
// compiled out under QT_NO_DEBUG, so a malformed shape (non-numeric lo/hi →
// toDouble()==0.0; hi<=lo; non-positive bound) would build a *wrong* band in
// release. Every invalid shape degrades to "no band" (D6) and is logged
// loudly as an authoring issue.
static std::optional<ShotAnalysis::ExpertBand>
expertBandFromJson(const QString& whoFor, const QJsonObject& eb)
{
    using EB = ShotAnalysis::ExpertBand;
    if (eb.isEmpty()) return std::nullopt;

    auto reject = [&](const char* why) -> std::optional<EB> {
        DIAG_WARN(AI, "ShotSummarizer") << "expertBand dropped for" << whoFor
                   << "—" << why << "(degraded to no band)";
        return std::nullopt;
    };

    const QString axis = eb.value(QStringLiteral("axis")).toString();
    const QString conf = eb.value(QStringLiteral("confidence")).toString();
    QString src = eb.value(QStringLiteral("src")).toString();
    // provenance=inferred carries no src; the factories require a non-empty
    // provenance string.
    if (src.isEmpty())
        src = eb.value(QStringLiteral("provenance")).toString(QStringLiteral("inferred"));

    const bool hasLo = eb.contains(QStringLiteral("lo"));
    const bool hasHi = eb.contains(QStringLiteral("hi"));
    // toDouble() yields 0.0 for a string/bool/null — only trust real numbers.
    if (hasLo && !eb.value(QStringLiteral("lo")).isDouble())
        return reject("lo is not numeric");
    if (hasHi && !eb.value(QStringLiteral("hi")).isDouble())
        return reject("hi is not numeric");
    const double lo = eb.value(QStringLiteral("lo")).toDouble();
    const double hi = eb.value(QStringLiteral("hi")).toDouble();

    if (axis == QStringLiteral("pressurePeak")) {
        if (!(hasLo && hasHi))      return reject("pressurePeak needs lo and hi");
        if (!(lo > 0.0 && lo < hi)) return reject("pressure band requires 0 < lo < hi");
        return EB::pressureBand(lo, hi, src, conf);
    }
    if (axis == QStringLiteral("extractionFlow")) {
        if (hasLo && hasHi) {
            if (!(lo >= 0.0 && lo < hi)) return reject("flow band requires 0 <= lo < hi");
            return EB::flowBand(lo, hi, src, conf);
        }
        if (hasLo) {
            if (!(lo > 0.0)) return reject("flow floor requires lo > 0");
            return EB::flowFloor(lo, src, conf);
        }
        return reject("extractionFlow needs lo (and optionally hi)");
    }
    return reject("unknown expertBand.axis");
}

void ShotSummarizer::loadProfileKnowledge()
{
    // Reached from the main thread and from ShotHistoryStorage's background loads
    // (loadShotRecordStatic -> prepareAnalysisInputs -> getAnalysisFlags). Every KB static is
    // written only under this lock and published by the store to s_knowledgeLoaded.
    if (s_knowledgeLoaded.load(std::memory_order_acquire)) return;
    static QMutex mutex;
    QMutexLocker locker(&mutex);
    if (s_knowledgeLoaded.load(std::memory_order_relaxed)) return;

    QFile file(QStringLiteral(":/ai/profile_knowledge.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        DIAG_WARN(AI, "ShotSummarizer") << "Failed to load profile knowledge resource";
        // Latch even on failure: the resource won't reappear within a
        // process (test binaries may not link the qrc). Empty KB → every
        // consumer no-ops.
        s_knowledgeLoaded = true;
        return;
    }
    const QByteArray raw = file.readAll();
    file.close();

    QJsonParseError perr {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        DIAG_WARN(AI, "ShotSummarizer") << "profile_knowledge.json parse error:"
                   << perr.errorString();
        s_knowledgeLoaded = true;
        return;
    }
    const QJsonArray profiles = doc.object().value(QStringLiteral("profiles")).toArray();

    for (const QJsonValue& pv : profiles) {
        const QJsonObject po = pv.toObject();
        ProfileKnowledge pk;
        pk.id          = po.value(QStringLiteral("id")).toString();
        pk.name        = po.value(QStringLiteral("displayName")).toString();
        pk.content     = po.value(QStringLiteral("prose")).toString();
        pk.skipCatalog = po.value(QStringLiteral("skipCatalog")).toBool(false);
        pk.family      = po.value(QStringLiteral("family")).toString();

        for (const QJsonValue& f : po.value(QStringLiteral("analysisFlags")).toArray()) {
            const QString flag = f.toString().trimmed();
            if (!flag.isEmpty()) pk.analysisFlags << flag;
        }

        for (const QJsonValue& r : po.value(QStringLiteral("roastAffinity")).toArray()) {
            const QString level = r.toString().trimmed();
            if (!level.isEmpty()) pk.roastAffinity << level;
        }

        const QJsonValue ugsv = po.value(QStringLiteral("ugs"));
        if (ugsv.isObject()) {
            const QJsonObject u = ugsv.toObject();
            pk.ugs = u.value(QStringLiteral("value")).toDouble(
                         std::numeric_limits<double>::quiet_NaN());
            pk.ugsInferred = u.value(QStringLiteral("inferred")).toBool(false);
        }

        if (pk.id.isEmpty()) {
            DIAG_WARN(AI, "ShotSummarizer") << "KB entry with empty id — skipped";
            continue;
        }
        pk.expertBand = expertBandFromJson(
            pk.id, po.value(QStringLiteral("expertBand")).toObject());

        // Runtime backstop in case a hand-run/IDE build bypassed the
        // validator: a duplicate id or an alias re-pointing to a *different*
        // id is loud, never a silent QMap overwrite.
        if (s_profileKnowledge.contains(pk.id))
            DIAG_WARN(AI, "ShotSummarizer") << "duplicate KB id" << pk.id
                       << "— later entry overwrites earlier (validator gate"
                          " should have rejected this)";
        s_profileKnowledge.insert(pk.id, pk);

        // Under the resolver's normalization, so the validator and runtime
        // agree on what "collides".
        const QString edt = po.value(QStringLiteral("defaultForEditorType")).toString();
        // D2: an editor-default entry's aliases name the editor *namespace*
        // and MUST NOT anchor a prefix, or "D-Flow" would prefix every
        // D-Flow/* title (PR Kulitorum/Decenza#1192). The step-3 fallback
        // serves the namespace.
        const bool isEditorDefault =
            (edt == QStringLiteral("dflow") || edt == QStringLiteral("aflow"));

        auto registerAlias = [&](const QString& alias, bool profileAnchor) {
            const QString key = normalizeProfileKey(alias);
            const auto it = s_aliasToId.constFind(key);
            if (it != s_aliasToId.constEnd() && it.value() != pk.id)
                DIAG_WARN(AI, "ShotSummarizer") << "alias collision —" << alias
                           << "maps to both" << it.value() << "and" << pk.id
                           << "(validator gate should have rejected this)";
            const bool firstSeen = (it == s_aliasToId.constEnd());
            s_aliasToId.insert(key, pk.id);
            // First registration only, mirroring the validator's
            // profile_aliases.setdefault (first-wins); a colliding key would
            // otherwise add a second entry with an undefined tiebreak.
            if (profileAnchor && firstSeen)
                s_profileAliases.append(ProfileAlias{ key, pk.id });
        };
        registerAlias(pk.name, !isEditorDefault);
        for (const QJsonValue& a : po.value(QStringLiteral("alsoMatches")).toArray()) {
            const QString alias = a.toString().trimmed();
            if (!alias.isEmpty()) registerAlias(alias, !isEditorDefault);
        }
        if (isEditorDefault)
            registerAlias(QStringLiteral("__editor_default__:") + edt, false);
    }

    // Longest key first: profilePrefixResolve returns the first boundary
    // match, so that is the longest (D1). The order of equal-length entries
    // is irrelevant: two prefixes of the same key with equal length are the
    // same string, an alias collision (D5).
    std::sort(s_profileAliases.begin(), s_profileAliases.end(),
              [](const ProfileAlias& a, const ProfileAlias& b) {
                  return a.key.size() > b.key.size();
              });

    DIAG_DEBUG(AI, "ShotSummarizer") << "Loaded" << s_profileKnowledge.size()
             << "profile knowledge entries (" << s_aliasToId.size()
             << "alias keys )";

    buildProfileCatalog();
    buildCrossProfileReference();
    s_knowledgeLoaded.store(true, std::memory_order_release);
}

void ShotSummarizer::buildProfileCatalog()
{
    // The advisor's switching guidance is built on `family`.
    QStringList lines;
    for (auto it = s_profileKnowledge.constBegin(); it != s_profileKnowledge.constEnd(); ++it) {
        const ProfileKnowledge& pk = it.value();
        if (pk.skipCatalog) continue;
        QString entry = pk.name;
        if (!pk.family.isEmpty())
            entry += QStringLiteral(" [family: ") + pk.family + QStringLiteral("]");
        lines << entry;
    }
    lines.sort(Qt::CaseInsensitive);
    s_profileCatalog = lines.join('\n');

    DIAG_DEBUG(AI, "ShotSummarizer") << "Built profile catalog with" << lines.size() << "entries";
}

void ShotSummarizer::buildCrossProfileReference()
{
    QStringList sections;
    for (auto it = s_profileKnowledge.constBegin(); it != s_profileKnowledge.constEnd(); ++it) {
        const ProfileKnowledge& pk = it.value();
        if (!pk.skipCatalog) continue;
        sections << QStringLiteral("## ") + pk.name + QStringLiteral("\n\n") + pk.content;
    }
    s_crossProfileReference = sections.join(QStringLiteral("\n\n"));
}

QString ShotSummarizer::crossProfileReferenceContent()
{
    loadProfileKnowledge();
    return s_crossProfileReference;
}

const QString& ShotSummarizer::dialInReference()
{
    // Main-thread callers today; a function-local static stays correct if that
    // changes, since it is initialised exactly once (C++11 [stmt.dcl]/4).
    static const QString content = [] {
        QFile file(QStringLiteral(":/ai/espresso_dial_in_reference.md"));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            DIAG_WARN(AI, "ShotSummarizer") << "Failed to load dial-in reference resource";
            return QString();
        }
        QString text = QTextStream(&file).readAll();
        const qsizetype pos = text.indexOf(QStringLiteral("\n---\n"));
        if (pos > 0)
            text = text.mid(pos + 5).trimmed();
        DIAG_DEBUG(AI, "ShotSummarizer") << "Loaded dial-in reference tables ("
                 << text.size() << "chars)";
        return text;
    }();
    return content;
}

// #1198: a renamed profile that keeps a documented name as its start
// ("D-Flow / Q - Jeff", "Damian's Q2") inherits that entry. Prefix-only (D4),
// longest-wins via the sort (D1), editors excluded as anchors (D2).
// Built-ins never reach here (exact match wins first; D8).
QString ShotSummarizer::profilePrefixResolve(const QString& normalizedKey)
{
    if (normalizedKey.isEmpty()) return QString();
    for (const ProfileAlias& ra : std::as_const(s_profileAliases)) {
        const qsizetype n = ra.key.size();
        // Need strictly MORE than the alias: an exact-length match is the
        // step-1 exact case, already handled by the caller.
        if (normalizedKey.size() <= n) continue;
        if (!normalizedKey.startsWith(ra.key)) continue;
        const QChar sep = normalizedKey.at(n);
        // A boundary is ANY character that is not a letter (D3): a following
        // LETTER must block, so "d-flow / quark" does not match "d-flow / q"
        // and "d-flowx" does not match "d-flow". An enumerated punctuation
        // set misses what users type: "Best practice (light roast)_cris"
        // would lose flow_trend_ok AND channeling_expected. Over the 100
        // shipped profiles this rule changes 0 resolutions and introduces 0
        // new alias-prefix overlaps; pinned by
        // tst_shotsummarizer::profilePrefix_longestAliasWinsAcrossBoundary and
        // ::everyShippedProfileResolvesToAKbEntry.
        //
        // isLetter() is Unicode-aware, so a CJK or Cyrillic letter blocks
        // exactly as an ASCII one does.
        if (!sep.isLetter()) return ra.id;
    }
    return QString();
}

QString ShotSummarizer::resolveKbInput(const QString& kbId)
{
    if (kbId.isEmpty()) return QString();
    if (s_profileKnowledge.contains(kbId)) return kbId;
    const QString norm = normalizeProfileKey(kbId);
    const QString exact = s_aliasToId.value(norm);
    if (!exact.isEmpty()) return exact;
    // D6: a legacy persisted variant title ("d-flow / q - jeff") heals to
    // its parent profile id under recompute-on-load.
    return profilePrefixResolve(norm);
}

// editorTypeHint is a raw editorType ("dflow"/"aflow") or the profileType
// description string ("D-Flow (lever-style...)").
QString ShotSummarizer::matchProfileKey(const QMap<QString, ShotSummarizer::ProfileKnowledge>& /*knowledge*/,
                                        const QString& profileTitle, const QString& editorTypeHint)
{
    // Exact alias (built-ins always resolve here, D8), then the
    // profile-prefix step (#1198).
    if (!profileTitle.isEmpty()) {
        const QString norm = normalizeProfileKey(profileTitle);
        const QString id = s_aliasToId.value(norm);
        if (!id.isEmpty()) return id;
        const QString rp = profilePrefixResolve(norm);
        if (!rp.isEmpty()) return rp;
    }

    // Fallback: the entry whose defaultForEditorType matches, for D-Flow /
    // A-Flow profiles with fully custom titles.
    if (!editorTypeHint.isEmpty()) {
        QString et;
        if (editorTypeHint.startsWith(QStringLiteral("dflow"), Qt::CaseInsensitive) ||
            editorTypeHint.startsWith(QStringLiteral("D-Flow"), Qt::CaseInsensitive))
            et = QStringLiteral("dflow");
        else if (editorTypeHint.startsWith(QStringLiteral("aflow"), Qt::CaseInsensitive) ||
                 editorTypeHint.startsWith(QStringLiteral("A-Flow"), Qt::CaseInsensitive))
            et = QStringLiteral("aflow");
        if (!et.isEmpty()) {
            const QString synthetic = normalizeProfileKey(
                QStringLiteral("__editor_default__:") + et);
            const QString id = s_aliasToId.value(synthetic);
            if (!id.isEmpty()) return id;
        }
    }
    return QString();
}

QString ShotSummarizer::findProfileSection(const QString& profileTitle, const QString& profileType)
{
    if (profileTitle.isEmpty() && profileType.isEmpty()) return QString();
    loadProfileKnowledge();
    const QString id = matchProfileKey(s_profileKnowledge, profileTitle, profileType);
    return id.isEmpty() ? QString() : s_profileKnowledge.value(id).content;
}

QStringList ShotSummarizer::roastAffinityForTitle(const QString& profileTitle)
{
    if (profileTitle.isEmpty()) return {};
    loadProfileKnowledge();
    const QString id = matchProfileKey(s_profileKnowledge, profileTitle, QString());
    return id.isEmpty() ? QStringList() : s_profileKnowledge.value(id).roastAffinity;
}

QString ShotSummarizer::grindDirectionBetweenKbIds(const QString& sourceKbId, const QString& targetKbId)
{
    loadProfileKnowledge();
    const QString srcId = resolveKbInput(sourceKbId);
    const QString dstId = resolveKbInput(targetKbId);
    if (srcId.isEmpty() || dstId.isEmpty()) return {};
    const ProfileKnowledge src = s_profileKnowledge.value(srcId);
    const ProfileKnowledge dst = s_profileKnowledge.value(dstId);
    // Filter profiles carry no UGS because filter grinds sit off the espresso
    // chart, coarser than all of it, Allongé included.
    const bool srcFilter = src.family == QLatin1String("filter");
    const bool dstFilter = dst.family == QLatin1String("filter");
    if (dstFilter && !srcFilter && !std::isnan(src.ugs)) return QStringLiteral("coarser");
    if (srcFilter && !dstFilter && !std::isnan(dst.ugs)) return QStringLiteral("finer");
    if (std::isnan(src.ugs) || std::isnan(dst.ugs)) return {};
    if (srcId == dstId || qFuzzyCompare(src.ugs, dst.ugs)) return QStringLiteral("same");
    return dst.ugs > src.ugs ? QStringLiteral("coarser") : QStringLiteral("finer");
}

QString ShotSummarizer::profileKnowledgeForKbId(const QString& profileKbId)
{
    if (profileKbId.isEmpty()) return QString();
    loadProfileKnowledge();
    const QString id = resolveKbInput(profileKbId);
    return id.isEmpty() ? QString() : s_profileKnowledge.value(id).content;
}

QStringList ShotSummarizer::getAnalysisFlags(const QString& kbId)
{
    if (kbId.isEmpty()) return {};
    loadProfileKnowledge();
    const QString id = resolveKbInput(kbId);
    return id.isEmpty() ? QStringList() : s_profileKnowledge.value(id).analysisFlags;
}

// === Candidate-set transfer rules (resolve-profile-kb-by-shape) ===
//
// THE one place a flag's transfer rule is decided (rules in shotsummarizer.h);
// callers never classify. Classified by what the flag SUPPRESSES: union for
// a SHAPE-derived diagnosis, unanimity for a detector reading PHYSICS.
//
// grind_check_skip is the second kind: it returns EARLY from
// analyzeFlowVsGoal, taking out the choked-puck and yield-overshoot arms
// (mean pressurized flow, yield ratio), so a gusher on a look-alike profile
// must still be reported.
//
// Unlisted flags default to unanimity; a new flag must opt IN here.
static bool flagTransfersAsUnion(const QString& flag)
{
    static const QSet<QString> kUnionFlags = {
        QStringLiteral("flow_trend_ok"),         // silences the flow-trend caution line
        QStringLiteral("channeling_expected"),   // silences the channeling badge + line
    };
    return kUnionFlags.contains(flag);
}

QStringList ShotSummarizer::getAnalysisFlags(const QStringList& kbIds)
{
    if (kbIds.isEmpty()) return {};
    if (kbIds.size() == 1) return getAnalysisFlags(kbIds.first());

    loadProfileKnowledge();

    // Counted through a SET, so an entry listing a flag twice cannot fake
    // unanimity.
    QHash<QString, qsizetype> holders;
    for (const QString& id : kbIds) {
        const QStringList flags = getAnalysisFlags(id);
        const QSet<QString> distinct(flags.begin(), flags.end());
        for (const QString& flag : distinct) ++holders[flag];
    }

    QStringList out;
    for (auto it = holders.cbegin(); it != holders.cend(); ++it) {
        // A row here already passes the union test.
        const bool transfers = flagTransfersAsUnion(it.key())
                               || it.value() == kbIds.size();
        if (transfers) out.append(it.key());
    }
    // Sorted so the result never depends on QHash iteration order; the
    // cascade's output is compared across runs.
    out.sort();
    return out;
}

std::optional<ShotAnalysis::ExpertBand>
ShotSummarizer::expertBandForKbIds(const QStringList& kbIds)
{
    if (kbIds.isEmpty()) return std::nullopt;
    if (kbIds.size() == 1) return expertBandForKbId(kbIds.first());

    // Unanimity on axis/lo/hi; `src`/`confidence` are provenance, not claim.
    auto key = [](const std::optional<ShotAnalysis::ExpertBand>& b) -> QString {
        if (!b) return QStringLiteral("(none)");
        return QStringLiteral("%1/%2/%3")
            .arg(static_cast<int>(b->axis))
            .arg(b->lo ? QString::number(*b->lo, 'f', 3) : QStringLiteral("-"),
                 b->hi ? QString::number(*b->hi, 'f', 3) : QStringLiteral("-"));
    };

    const std::optional<ShotAnalysis::ExpertBand> first = expertBandForKbId(kbIds.first());
    const QString firstKey = key(first);
    for (qsizetype i = 1; i < kbIds.size(); ++i) {
        if (key(expertBandForKbId(kbIds.at(i))) != firstKey)
            return std::nullopt;
    }
    return first;
}

double ShotSummarizer::ugsForKbIds(const QStringList& kbIds)
{
    if (kbIds.isEmpty()) return std::numeric_limits<double>::quiet_NaN();
    if (kbIds.size() == 1) return ugsForKbId(kbIds.first());

    const double first = ugsForKbId(kbIds.first());
    for (qsizetype i = 1; i < kbIds.size(); ++i) {
        const double v = ugsForKbId(kbIds.at(i));
        // NaN != NaN: two candidates that both LACK a UGS agree.
        const bool bothAbsent = std::isnan(first) && std::isnan(v);
        if (!bothAbsent && !qFuzzyCompare(first, v))
            return std::numeric_limits<double>::quiet_NaN();
    }
    return first;
}

QString ShotSummarizer::computeProfileKbId(const QString& profileTitle, const QString& editorType)
{
    if (profileTitle.isEmpty() && editorType.isEmpty()) return QString();
    loadProfileKnowledge();
    return matchProfileKey(s_profileKnowledge, profileTitle, editorType);
}

double ShotSummarizer::ugsForKbId(const QString& kbId)
{
    if (kbId.isEmpty()) return std::numeric_limits<double>::quiet_NaN();
    loadProfileKnowledge();
    const QString id = resolveKbInput(kbId);
    return id.isEmpty() ? std::numeric_limits<double>::quiet_NaN()
                        : s_profileKnowledge.value(id).ugs;
}

bool ShotSummarizer::ugsInferredForKbId(const QString& kbId)
{
    if (kbId.isEmpty()) return false;
    loadProfileKnowledge();
    const QString id = resolveKbInput(kbId);
    return id.isEmpty() ? false : s_profileKnowledge.value(id).ugsInferred;
}

QString ShotSummarizer::canonicalNameForKbId(const QString& kbId)
{
    if (kbId.isEmpty()) return QString();
    loadProfileKnowledge();
    const QString id = resolveKbInput(kbId);
    return id.isEmpty() ? QString() : s_profileKnowledge.value(id).name;
}

QString ShotSummarizer::resolveKbId(const QString& kbIdOrAlias)
{
    if (kbIdOrAlias.isEmpty()) return QString();
    loadProfileKnowledge();
    return resolveKbInput(kbIdOrAlias);
}

std::optional<ShotAnalysis::ExpertBand>
ShotSummarizer::expertBandForKbId(const QString& kbId)
{
    // Absence → std::nullopt → strict no-op (D6).
    if (kbId.isEmpty()) return std::nullopt;
    loadProfileKnowledge();
    const QString id = resolveKbInput(kbId);
    if (id.isEmpty()) return std::nullopt;
    return s_profileKnowledge.value(id).expertBand;
}

QList<ShotSummarizer::KbUgsEntry> ShotSummarizer::allKbUgsEntries()
{
    loadProfileKnowledge();

    QList<KbUgsEntry> out;
    for (auto it = s_profileKnowledge.constBegin(); it != s_profileKnowledge.constEnd(); ++it) {
        const ProfileKnowledge& pk = it.value();
        if (std::isnan(pk.ugs)) continue;
        KbUgsEntry e;
        e.kbId = pk.id;
        e.name = pk.name;
        e.ugs = pk.ugs;
        e.ugsInferred = pk.ugsInferred;
        out << e;
    }
    return out;
}
