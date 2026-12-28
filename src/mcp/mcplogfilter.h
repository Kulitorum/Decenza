#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

// Shared filter/tail helpers for the AI log tools and CrashHandler's crash narrative, unit-testable without the persisted
// log file or a shot database.

namespace McpLogFilter {

// One spelling for WebDebugLogger, which writes it, and its readers
// (sessionIndex(), sessionLinesMatching()'s backward scan, and CrashHandler
// isolating the crashed run).
inline const QString& sessionStartMarker()
{
    static const QString marker = QStringLiteral("========== SESSION START:");
    return marker;
}

// One line (or, after dedupeConsecutive(), one run of consecutive identical
// lines) addressed by its absolute position within whatever range the caller
// is searching (whole log, one session, or one shot's debug log). `count`/
// `lastLine` are only meaningful after dedupeConsecutive() — a plain
// filterLines() result always has count == 1 and lastLine == line.
struct LineMatch {
    qsizetype line = 0;      // absolute line number of the first occurrence
    QString text;            // text of the first occurrence
    qsizetype count = 1;     // consecutive occurrences collapsed into this entry
    qsizetype lastLine = 0;  // absolute line of the last occurrence; never a sentinel
};

// DEBUG < INFO < WARN < ERROR < FATAL; -1 for anything else (session markers,
// trim banners — lines WebDebugLogger itself did not emit via handleMessage()).
inline int levelRank(const QString& level)
{
    static const QHash<QString, int> ranks = {
        {QStringLiteral("DEBUG"), 0},
        {QStringLiteral("INFO"), 1},
        {QStringLiteral("WARN"), 2},
        {QStringLiteral("ERROR"), 3},
        {QStringLiteral("FATAL"), 4},
    };
    return ranks.value(level.toUpper(), -1);
}

// WebDebugLogger's persisted format: "[<elapsed>] <LEVEL> <message>" (handleMessage()).
inline QString lineLevel(const QString& line)
{
    static const QRegularExpression re(QStringLiteral(R"(^\[[^\]]*\]\s*([A-Za-z]+))"));
    const auto m = re.match(line);
    return m.hasMatch() ? m.captured(1).toUpper() : QString();
}

// `markers` are the BRACKETED tokens ("[Scale]", "[DE1]") that DecenzaLog::markerFilter() composes;
// an empty list matches nothing, which is what a caller asking for no subsystem
// should get rather than everything.
//
// Case-SENSITIVE, unlike filterLines()' human-typed `filter`: a marker is a fixed
// token emitted by a macro, so "[scale]" could only match prose.
//
// Substring, never a pattern: read as a regex, "[Scale]" is a character class
// that matches nearly every line.
//
// One definition shared by the connections-page views and the MCP tools.
inline bool matchesAnyMarker(const QString& line, const QStringList& markers)
{
    for (const QString& marker : markers) {
        if (!marker.isEmpty() && line.contains(marker, Qt::CaseSensitive)) return true;
    }
    return false;
}

// Shared by native QML, the host log service, and persisted snapshots.
inline bool lineMatches(const QString& line, const QStringList& markers,
                        const QString& minLevel)
{
    if (!matchesAnyMarker(line, markers)) return false;
    if (minLevel.isEmpty()) return true;
    const int minimum = levelRank(minLevel);
    if (minimum < 0) return true;
    return levelRank(lineLevel(line)) >= minimum;
}

// The prefix a line carries, and which of the four grammars it is written in.
//
// `app` action=log's description names only the registered subsystems; reporting
// the other three kinds turns "this subsystem does not exist" into "this
// subsystem is not searchable by marker".
enum class PrefixKind { RegisteredMarker, UnregisteredBracket, ClassPrefix, None };

struct LinePrefix {
    PrefixKind kind = PrefixKind::None;
    QString token;  // "Scale", "MqttClient", … ; empty for None
};

inline LinePrefix linePrefix(const QString& line, const QSet<QString>& registeredTokens)
{
    // Skip the leading "[<time>] LEVEL " field; what follows is the message.
    static const QRegularExpression head(QStringLiteral(R"(^\[[^\]]*\]\s*[A-Za-z]+\s+)"));
    const auto hm = head.match(line);
    if (!hm.hasMatch()) return {};
    const QString msg = line.mid(hm.capturedLength(0));

    static const QRegularExpression bracket(QStringLiteral(R"(^\[([A-Za-z][A-Za-z0-9 _.\-]*)\])"));
    const auto bm = bracket.match(msg);
    if (bm.hasMatch()) {
        const QString tok = bm.captured(1);
        return {registeredTokens.contains(tok) ? PrefixKind::RegisteredMarker
                                               : PrefixKind::UnregisteredBracket, tok};
    }
    static const QRegularExpression cls(QStringLiteral(R"(^([A-Z][A-Za-z0-9]*):\s)"));
    const auto cm = cls.match(msg);
    if (cm.hasMatch()) return {PrefixKind::ClassPrefix, cm.captured(1)};
    return {};
}

// Element 0 of `lines` is absolute line number `startLine` within the addressed range.
inline QList<LineMatch> filterLines(const QStringList& lines, qsizetype startLine,
                                     const QString& filter, bool regexMode,
                                     const QString& minLevel, QString* errorOut = nullptr)
{
    QList<LineMatch> result;

    const bool hasFilter = !filter.isEmpty();
    QRegularExpression filterRe;
    if (hasFilter && regexMode) {
        filterRe = QRegularExpression(filter, QRegularExpression::CaseInsensitiveOption);
        if (!filterRe.isValid()) {
            if (errorOut) *errorOut = QStringLiteral("Invalid regex: ") + filterRe.errorString();
            return result;
        }
    }

    const bool hasMinLevel = !minLevel.isEmpty();
    const int minRank = hasMinLevel ? levelRank(minLevel) : -1;

    result.reserve(lines.size());
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString& line = lines[i];
        if (hasFilter) {
            const bool matches = regexMode
                ? filterRe.match(line).hasMatch()
                : line.contains(filter, Qt::CaseInsensitive);
            if (!matches) continue;
        }
        if (hasMinLevel && levelRank(lineLevel(line)) < minRank) continue;
        result.append({startLine + i, line, 1, startLine + i});
    }
    return result;
}

// WebDebugLogger's "[<elapsed>] " field (see lineLevel()), not the console's
// "[HH:mm:ss.zzz]" pattern (qSetMessagePattern in main.cpp), which never reaches here.
inline QString stripTimestampPrefix(const QString& line)
{
    static const QRegularExpression re(QStringLiteral(R"(^\[[^\]]*\]\s*)"));
    const auto m = re.match(line);
    return m.hasMatch() ? line.mid(m.capturedLength(0)) : line;
}

// `uniq -c`, not `sort | uniq -c`, ignoring each line's timestamp. Numbers in the
// message are not normalized, so two events sharing a template (e.g. different
// shot ids) are never merged — see design.md Decision 6.
inline QList<LineMatch> dedupeConsecutive(const QList<LineMatch>& matches)
{
    QList<LineMatch> result;
    QString lastKey;
    for (const auto& m : matches) {
        const QString key = stripTimestampPrefix(m.text);
        if (!result.isEmpty() && key == lastKey) {
            result.last().count++;
            result.last().lastLine = m.line;
        } else {
            result.append(m);
            lastKey = key;
        }
    }
    return result;
}

inline QList<LineMatch> paginate(const QList<LineMatch>& matches, qsizetype offset,
                                  qsizetype limit, qsizetype tail)
{
    if (tail > 0) {
        const qsizetype start = qMax(qsizetype(0), matches.size() - tail);
        return matches.mid(start);
    }
    if (offset < 0 || offset >= matches.size()) return {};
    // Clamp here, not only at the callers: QList::mid() treats a NEGATIVE length
    // as "to the end", so limit < 0 would return the whole log from `offset`.
    return matches.mid(offset, qMax(qsizetype(0), limit));
}

// Filters, collapses and pages `lines` by an AI tool's log arguments. `startLine` is the
// first line's absolute number.
inline QJsonObject pageJson(const QStringList& lines, qsizetype startLine, const QJsonObject& args)
{
    const qsizetype offset = qMax(0, args["offset"].toInt()), tail = qMax(0, args["tail"].toInt());
    const qsizetype limit = qBound(1, args["limit"].toInt(500), 2000);
    const bool dedupe = args["dedupe"].toBool();
    QString error;
    QList<LineMatch> matches = filterLines(lines, startLine, args["filter"].toString(), args["regex"].toBool(),
                                           args["minLevel"].toString(), &error);
    if (!error.isEmpty())
        return {{"error", error}};
    if (dedupe)
        matches = dedupeConsecutive(matches);
    const QList<LineMatch> page = paginate(matches, offset, limit, tail);
    QJsonArray rows;
    for (const LineMatch& match : page) {
        QJsonObject row{{"line", qint64(match.line)}, {"text", match.text}};
        if (dedupe) {
            row["count"] = qint64(match.count);
            row["lastLine"] = qint64(match.lastLine);
        }
        rows.append(row);
    }
    return {{"lines", rows}, {"offsetLines", qint64(offset)}, {"returnedLines", qint64(page.size())},
            {"qualifyingLines", qint64(matches.size())}, {"totalLines", qint64(lines.size())},
            {"hasMore", tail == 0 && offset + page.size() < matches.size()}};
}

// The arguments pageJson() reads.
inline QJsonObject pageProperties()
{
    return {{"offset", QJsonObject{{"type", "integer"}, {"description", "First line to return, from 0 (list: first row)"}}},
            {"limit", QJsonObject{{"type", "integer"}, {"description", "Most lines to return: default 500, up to 2000 (list: rows, default 20, up to 100)"}}},
            {"filter", QJsonObject{{"type", "string"}, {"description", "Only log lines containing this text, ignoring case"}}},
            {"regex", QJsonObject{{"type", "boolean"}, {"description", "filter is a regular expression"}}},
            {"tail", QJsonObject{{"type", "integer"}, {"description", "Only the last N matching lines, whatever offset says"}}},
            {"dedupe", QJsonObject{{"type", "boolean"}, {"description", "Collapse consecutive lines that differ only in time"}}}};
}

} // namespace McpLogFilter
