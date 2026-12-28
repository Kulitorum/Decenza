#pragma once

#include "../history/shotprojection.h"

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtGlobal>

// Pure-logic helpers shared by the MCP `dialing` action=context tool and the
// in-app advisor. In src/ai/ so the AI subsystem never includes from MCP (#1040).

namespace DialingHelpers {

// A run of consecutive shots on the same profile counts as one dial-in
// "session" when the gap between adjacent shots is small enough that the
// user is plausibly still iterating. 60 minutes covers the realistic case
// (pull, taste, adjust grinder, re-dose, pull again) without merging
// unrelated morning/afternoon attempts.
constexpr qint64 kDialInSessionGapSec = 60 * 60;

// Returns indices into the input; sessions and their members keep the input's
// DESC order (newest first).
inline QList<QList<qsizetype>> groupSessions(const QList<qint64>& timestampsDesc,
                                              qint64 thresholdSec = kDialInSessionGapSec)
{
    QList<QList<qsizetype>> sessions;
    if (timestampsDesc.isEmpty())
        return sessions;

    QList<qsizetype> current;
    for (qsizetype i = 0; i < timestampsDesc.size(); ++i) {
        current.append(i);
        const bool isLast = (i == timestampsDesc.size() - 1);
        const bool gapTooLarge = !isLast &&
            qAbs(timestampsDesc[i] - timestampsDesc[i + 1]) > thresholdSec;
        if (isLast || gapTooLarge) {
            sessions.append(current);
            current.clear();
        }
    }
    return sessions;
}

// The shot-identity fields hoistable to a session-level `context` object.
// These describe the user's *setup* (which equipment package, which bean) plus
// the bean storage lifecycle — shot-INVARIANT across a single dial-in session in the
// typical case. Shot-VARIABLE fields (`grinderSetting`, `doseWeightG`,
// `finalWeightG`, `durationSec`, `enjoyment0to100`, `notes`) are NOT hoisted;
// they are what the user is iterating on.
struct ShotIdentity {
    QString grinderBrand;
    QString grinderModel;
    QString grinderBurrs;
    QString beanBrand;
    QString beanType;
    QString roastDate;
    // Bean storage lifecycle (bean-freshness-followup). A session spanning a
    // thaw/open event carries the shared date in `context` and the differing
    // shot overrides it, so the AI can notice a best-rated anchor came from a
    // different, longer-rested portion. No precomputed "different portion"
    // flag: the raw dates are the whole signal.
    QString frozenDate;
    QString defrostDate;
    QString storageHint;
    QString openedDate;
    // The rest of the equipment package, so a session that switched baskets
    // does not read as one setup.
    QString basketBrand;
    QString basketModel;
    QString puckPrep;

    // Every identity field, once: where it lives on the shot and what it is
    // called in the payload. The hoist, both emits and the fill from a shot all
    // walk this list, so a new piece of equipment is ONE row here.
    struct Field {
        const char* key;
        QString ShotIdentity::* member;
        QString ShotProjection::* source;
        // True for GEAR rather than coffee. Both the hoisted session context and
        // the no-history block select from this flag, so they cannot disagree on
        // what counts as equipment.
        bool equipment;
        // True when an empty value is itself a fact: a shot with no thaw date
        // recorded none, and must not inherit another shot's from the context.
        bool emptyIsData = false;
    };
    static const QList<Field>& fields()
    {
        static const QList<Field> f = {
            { "grinderBrand", &ShotIdentity::grinderBrand, &ShotProjection::grinderBrand, true },
            { "grinderModel", &ShotIdentity::grinderModel, &ShotProjection::grinderModel, true },
            { "grinderBurrs", &ShotIdentity::grinderBurrs, &ShotProjection::grinderBurrs, true },
            { "basketBrand",  &ShotIdentity::basketBrand,  &ShotProjection::basketBrand, true },
            { "basketModel",  &ShotIdentity::basketModel,  &ShotProjection::basketModel, true },
            { "puckPrep",     &ShotIdentity::puckPrep,     &ShotProjection::puckPrep, true },
            { "beanBrand",    &ShotIdentity::beanBrand,    &ShotProjection::beanBrand, false },
            { "beanType",     &ShotIdentity::beanType,     &ShotProjection::beanType, false },
            // Two roasts of one coffee are different beans; without this a
            // restock reads as the same bag.
            { "roastDate",    &ShotIdentity::roastDate,    &ShotProjection::roastDate, false },
            { "frozenDate",   &ShotIdentity::frozenDate,   &ShotProjection::frozenDate, false, true },
            { "defrostDate",  &ShotIdentity::defrostDate,  &ShotProjection::defrostDate, false, true },
            { "storageHint",  &ShotIdentity::storageHint,  &ShotProjection::storageHint, false },
            { "openedDate",   &ShotIdentity::openedDate,   &ShotProjection::openedDate, false, true },
        };
        return f;
    }
};

// Per-shot lists are index-aligned with the input.
struct HoistedSession {
    ShotIdentity context;
    QList<ShotIdentity> perShotOverrides;
    // Per shot, the emptyIsData keys it recorded nothing for while the context
    // has a value; emitted as an explicit null.
    QList<QStringList> unrecorded;
};

inline ShotIdentity identityFromShot(const ShotProjection& shot)
{
    ShotIdentity id;
    for (const auto& f : ShotIdentity::fields())
        id.*f.member = shot.*f.source;
    return id;
}

inline QJsonObject equipmentSetToJson(const ShotIdentity& identity)
{
    QJsonObject obj;
    for (const auto& f : ShotIdentity::fields()) {
        if (!f.equipment) continue;
        const QString v = identity.*f.member;
        if (!v.isEmpty())
            obj[QLatin1String(f.key)] = v;
    }
    return obj;
}

// Sparse: the session context drops a field no shot carried, and a per-shot
// override drops every field that matched the context.
inline QJsonObject identityToJson(const ShotIdentity& identity)
{
    QJsonObject obj;
    for (const auto& f : ShotIdentity::fields()) {
        const QString v = identity.*f.member;
        if (!v.isEmpty())
            obj[QLatin1String(f.key)] = v;
    }
    return obj;
}

inline HoistedSession hoistSessionContext(const QList<ShotIdentity>& shots)
{
    HoistedSession out;
    if (shots.isEmpty()) return out;

    out.perShotOverrides.resize(shots.size());
    out.unrecorded.resize(shots.size());

    for (const auto& f : ShotIdentity::fields()) {
        QString ctx;
        for (const auto& s : shots) {
            if (!(s.*f.member).isEmpty()) { ctx = s.*f.member; break; }
        }
        out.context.*f.member = ctx;
        for (qsizetype i = 0; i < shots.size(); ++i) {
            if (shots[i].*f.member == ctx)
                continue;
            out.perShotOverrides[i].*f.member = shots[i].*f.member;
            if (f.emptyIsData && (shots[i].*f.member).isEmpty())
                out.unrecorded[i] << QLatin1String(f.key);
        }
    }

    return out;
}

// Shipped when storage history is not recorded. The AI judges "recent vs old"
// itself; no day count is shipped.
inline constexpr const char* kBeanFreshnessInstruction =
    "roastDate is the UPPER BOUND on staleness: freezing pauses staling and "
    "airtight/vacuum storage slows it, so these beans can never be older than their "
    "calendar age since roast — only fresher. So if the roast date is recent, "
    "treat the beans as fresh and do NOT ask about storage; nothing storage "
    "could reveal would make recently-roasted beans stale. ONLY when the roast "
    "date is old is freshness ambiguous (frozen since roast and still fresh, vs "
    "left out and staled) — only then ASK how the beans have been stored and "
    "when this portion started being used, before reasoning about age.";

// %1 is the storage hint (e.g. "vacuum-sealed").
inline constexpr const char* kBeanFreshnessStorageHintClause =
    " The user already told you the storage type (%1) — "
    "do NOT ask how they store the beans. If the roast is recent, they are "
    "fresh; only if the roast is old, ask solely when this portion started "
    "being used (its aging-start date), nothing else.";

inline constexpr const char* kBeanFreshnessKnownInstruction =
    "Storage history is known from the dates below — do NOT ask the user "
    "about storage. ";
inline constexpr const char* kBeanFreshnessRestAgeClause =
    "restAgeDays is how long these beans have aged by referenceDate (the day this "
    "shot was pulled), computed for you with frozen time removed: only freezing "
    "pauses aging, so it counts roastDate to frozenDate plus defrostDate to "
    "referenceDate; with frozenDate and no defrostDate the beans are ground "
    "straight from the freezer. Quote it rather than recomputing. ";
inline constexpr const char* kBeanFreshnessNoRestAgeClause =
    "No rest age could be computed from these dates (no usable YYYY-MM-DD roast "
    "date), so do not state one; only freezing pauses aging, so ask for the roast "
    "date if age matters to your advice. ";
inline constexpr const char* kBeanFreshnessKnownTail =
    "openedDate is when this portion was first used: it does NOT reset age, it "
    "only tells you how long these beans have been exposed to air. Low age (about "
    "a week or less, longer for light roasts) means under-rested and gassy — such "
    "beans choke the puck, run long, over-extract, and usually want a COARSER "
    "grind that settles back over the next few days — so a recent roast, or a "
    "portion frozen soon after roast and just thawed, is not simply 'fresher is "
    "better.'";

inline QString shotLocalDate(const ShotProjection& shot)
{
    return shot.timestamp > 0
        ? QDateTime::fromSecsSinceEpoch(shot.timestamp).date().toString(Qt::ISODate) : QString();
}

// Frozen time removed. -1 when the dates can't say (unparsable, out of order,
// or a thaw with no freeze date).
inline int restAgeDays(const QString& roastDate, const QString& frozenDate,
                       const QString& defrostDate, const QString& referenceDate)
{
    // The whole string, not a prefix: "2026-04-05T10:00" is not a stored date.
    auto iso = [](const QString& s) {
        return s.size() == 10 ? QDate::fromString(s, QStringLiteral("yyyy-MM-dd")) : QDate();
    };
    const QDate roast = iso(roastDate), frozen = iso(frozenDate), defrost = iso(defrostDate), ref = iso(referenceDate);
    if (!roast.isValid() || !ref.isValid() || ref < roast)
        return -1;
    if (frozenDate.isEmpty())
        return defrostDate.isEmpty() ? static_cast<int>(roast.daysTo(ref)) : -1;
    if (!frozen.isValid() || frozen < roast || frozen > ref)
        return -1;
    const qint64 beforeFreezing = roast.daysTo(frozen);
    if (defrostDate.isEmpty())
        return static_cast<int>(beforeFreezing);
    if (!defrost.isValid() || defrost < frozen || defrost > ref)
        return -1;
    return static_cast<int>(beforeFreezing + defrost.daysTo(ref));
}

// A shot stamps openedDate on every bag, so on its own it says nothing about
// storage; with a storageHint the user has told us how it is kept.
inline bool storageKnown(const QString& frozenDate, const QString& defrostDate,
                         const QString& storageHint, const QString& openedDate)
{
    return !frozenDate.isEmpty() || !defrostDate.isEmpty()
           || (!openedDate.isEmpty() && !storageHint.isEmpty());
}

inline int shotRestAgeDays(const ShotProjection& shot)
{
    if (!storageKnown(shot.frozenDate, shot.defrostDate, shot.storageHint, shot.openedDate))
        return -1;
    return restAgeDays(shot.roastDate, shot.frozenDate, shot.defrostDate, shotLocalDate(shot));
}

// The `currentBean.beanFreshness` block; empty means nothing to say, and the
// caller omits it. `referenceDate` is the shot's date, or today for a live
// snapshot. Only the known-storage case carries restAgeDays: without storage
// history a calendar age would mislead.
inline QJsonObject buildBeanFreshness(const QString& roastDate,
                                      const QString& frozenDate = QString(),
                                      const QString& defrostDate = QString(),
                                      const QString& storageHint = QString(),
                                      const QString& openedDate = QString(),
                                      const QString& referenceDate = QString())
{
    const bool known = storageKnown(frozenDate, defrostDate, storageHint, openedDate);
    if (roastDate.isEmpty() && !known && storageHint.isEmpty() && openedDate.isEmpty())
        return QJsonObject();
    QJsonObject block;
    // Legacy roast dates can be free text ("04/05/2026" is ambiguous): pass it
    // on as text, never as a date the AI would compute with.
    const bool roastIsIso = roastDate.size() == 10
        && QDate::fromString(roastDate, QStringLiteral("yyyy-MM-dd")).isValid();
    if (!roastDate.isEmpty())
        block[roastIsIso ? "roastDate" : "roastDateText"] = roastDate;
    if (!frozenDate.isEmpty()) block["frozenDate"] = frozenDate;
    if (!defrostDate.isEmpty()) block["defrostDate"] = defrostDate;
    if (!storageHint.isEmpty()) block["storageHint"] = storageHint;
    // An opened date older than the latest thaw belongs to the previous portion.
    if (!openedDate.isEmpty() && !(!defrostDate.isEmpty() && openedDate < defrostDate))
        block["openedDate"] = openedDate;
    if (!referenceDate.isEmpty()) block["referenceDate"] = referenceDate;
    block["freshnessKnown"] = known;
    const int age = known && roastIsIso ? restAgeDays(roastDate, frozenDate, defrostDate, referenceDate) : -1;
    if (age >= 0) block["restAgeDays"] = age;
    if (known) {
        block["instruction"] = QString::fromUtf8(kBeanFreshnessKnownInstruction)
            + QString::fromUtf8(age >= 0 ? kBeanFreshnessRestAgeClause : kBeanFreshnessNoRestAgeClause)
            + QString::fromUtf8(kBeanFreshnessKnownTail);
    } else {
        QString instruction = QString::fromUtf8(kBeanFreshnessInstruction);
        if (!storageHint.isEmpty())
            instruction += QString::fromUtf8(kBeanFreshnessStorageHintClause).arg(storageHint);
        block["instruction"] = instruction;
    }
    return block;
}

// For sawPrediction: the tail of the flow curve tracks the regime active when
// stop-at-weight engaged. `flowSamples` is ShotProjection's `{"x": <time>,
// "y": <flow>}` list; y <= 0 is drip or scale noise. 0.0 when no usable sample
// lands in the window; the caller picks the fallback.
inline double estimateFlowAtCutoff(const QVariantList& flowSamples,
                                    double durationSec,
                                    double windowSec = 2.0)
{
    if (flowSamples.isEmpty() || durationSec <= 0) return 0.0;
    const double windowStart = qMax(0.0, durationSec - windowSec);
    double sum = 0.0;
    int count = 0;
    for (qsizetype i = flowSamples.size() - 1; i >= 0; --i) {
        const QVariantMap pt = flowSamples[i].toMap();
        const double t = pt.value(QStringLiteral("x")).toDouble();
        if (t < windowStart) break;
        const double y = pt.value(QStringLiteral("y")).toDouble();
        if (y > 0) {
            sum += y;
            ++count;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

} // namespace DialingHelpers
