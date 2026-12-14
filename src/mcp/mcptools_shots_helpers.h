#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QString>
#include <QStringList>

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

} // namespace McpShotsHelpers
