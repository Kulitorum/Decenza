#pragma once

#include "mcptoolregistry.h"

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Helpers extracted from mcptools_shots.cpp so the pure-JSON-shape pieces
// can be unit-tested without spinning up the full MCP / DB / thread stack.

namespace McpShotsHelpers {

// Fits a shot into typical LLM context windows: the full payload is ~85K chars
// (mostly time-series), the summary ~3K. Allowlists the summary's arrays rather
// than denylisting series, so a newly added series is excluded by construction.
inline void stripTimeSeriesFields(QJsonObject& obj)
{
    // detectorResults is a JSON object, not an array, so it needs no entry.
    static const QSet<QString> summaryArrays = {
        QStringLiteral("summaryLines"),
        QStringLiteral("phases"),
        QStringLiteral("phaseSummaries"),
    };
    const QStringList keys = obj.keys();
    for (const QString& key : keys) {
        if (obj.value(key).isArray() && !summaryArrays.contains(key))
            obj.remove(key);
    }
    // Heavy, but not arrays — these have to be named.
    obj.remove(QStringLiteral("debugLog"));
    obj.remove(QStringLiteral("profileJson"));
}

// Gives detectorResults one envelope shape the AI can iterate over. QML reads
// ShotProjection directly, not this JSON.
inline void reshapeDetectorEnvelopes(QJsonObject& obj)
{
    if (!obj.contains("detectorResults"))
        return;
    QJsonObject d = obj.value("detectorResults").toObject();

    // Its thresholds would be read as dialing targets.
    QJsonObject grind = d.value("grind").toObject();
    grind.remove("gates");
    if (d.contains("grind"))
        d["grind"] = grind;

    QJsonObject pour;
    pour["truncated"] = d.value("pourTruncated").toBool();
    pour["startSec"] = d.value("pourStartSec").toDouble();
    pour["endSec"] = d.value("pourEndSec").toDouble();
    // peakPressureBar is only emitted when pourTruncated; surface null
    // otherwise so the envelope shape stays uniform across shots.
    pour["peakPressureBar"] = d.contains("peakPressureBar")
        ? d.value("peakPressureBar")
        : QJsonValue(QJsonValue::Null);
    d["pour"] = pour;
    d.remove(QStringLiteral("pourTruncated"));
    d.remove(QStringLiteral("pourStartSec"));
    d.remove(QStringLiteral("pourEndSec"));
    d.remove(QStringLiteral("peakPressureBar"));

    QJsonObject skip;
    skip["detected"] = d.value("skipFirstFrame").toBool();
    d["skipFirstFrame"] = skip;

    QJsonObject verdict;
    verdict["category"] = d.value("verdictCategory").toString();
    d["verdict"] = verdict;
    d.remove(QStringLiteral("verdictCategory"));

    obj["detectorResults"] = d;
}

// Unrated and unmeasured are null, so they are not read as a zero.
inline QJsonValue measured(double value)
{
    return value > 0 ? QJsonValue(value) : QJsonValue();
}

// A row of the history screen's list.
inline QJsonObject shotRow(const QVariantMap& shot)
{
    QJsonObject o{
        {"id", shot.value("id").toLongLong()},
        {"timestamp", mcpLocalTime(QDateTime::fromSecsSinceEpoch(shot.value("timestamp").toLongLong()))},
        {"profileName", shot.value("profileName").toString()},
        {"beanBrand", shot.value("beanBrand").toString()}, {"beanType", shot.value("beanType").toString()},
        {"doseG", shot.value("doseWeightG").toDouble()}, {"yieldG", shot.value("finalWeightG").toDouble()},
        {"durationSec", shot.value("durationSec").toDouble()},
        {"enjoyment0to100", measured(shot.value("enjoyment0to100").toDouble())},
        {"drinkTdsPct", measured(shot.value("drinkTdsPct").toDouble())},
        {"drinkEyPct", measured(shot.value("drinkEyPct").toDouble())},
        {"grinderModel", shot.value("grinderModel").toString()},
        {"grinderSetting", shot.value("grinderSetting").toString()},
        {"notes", shot.value("espressoNotes").toString()}};
    if (const double target = shot.value("targetWeightG").toDouble(); target > 0)
        o["targetWeightG"] = target;
    if (const qint64 rpm = shot.value("rpm").toLongLong(); rpm > 0)
        o["rpm"] = rpm;
    // No name: that recipe has been deleted.
    if (const QString recipeName = shot.value("recipeName").toString(); !recipeName.isEmpty()) {
        o["recipeId"] = shot.value("recipeId").toLongLong();
        o["recipeName"] = recipeName;
    }
    // Absent means it ran to the profile's end, or that nothing recorded why.
    const QString stoppedBy = shot.value("stoppedBy").toString();
    if (QStringList{"manual", "weight", "volume"}.contains(stoppedBy))
        o["stoppedBy"] = stoppedBy;
    for (const char* key : {"channelingDetected", "grindIssueDetected", "skipFirstFrameDetected", "pourTruncatedDetected"})
        if (shot.value(QLatin1String(key)).toBool())
            o[QLatin1String(key)] = true;
    return o;
}

inline QJsonObject shotLink(qint64 shotId, const QString& profileName)
{
    return {{"uri", QStringLiteral("decenza://shots/%1").arg(shotId)}, {"mimeType", "application/json"},
            {"title", profileName.isEmpty() ? QStringLiteral("Shot") : profileName}};
}

} // namespace McpShotsHelpers
