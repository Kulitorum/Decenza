#pragma once

#include "../core/grinderaliases.h"

#include <QJsonObject>
#include <QRegularExpression>
#include <QString>

// Reads one field of a reply's `structuredNext`. An LLM writes these fields, so "advised something
// we can't use" is a distinct state from "advised nothing".
namespace AdvisedValue {

enum class Kind {
    None,      // field absent, or explicitly empty: nothing was asked for
    Usable,
    Unusable,  // something was asked for, but not in a form we can use
};

// The JSON type is not guaranteed. A model may emit an unquoted `"grinderSetting": 4.75`, and
// QJsonValue::toString() returns a null QString for a non-string
// (qtbase/src/corelib/serialization/qjsonvalue.cpp:776), which would read as "unchanged".
inline Kind text(const QJsonObject& advice, const char* key, QString& out)
{
    out.clear();
    const QJsonValue v = advice.value(QLatin1StringView(key));
    if (v.isUndefined())
        return Kind::None;
    if (!v.isString())
        return Kind::Unusable;
    out = v.toString().trimmed();
    return out.isEmpty() ? Kind::None : Kind::Usable;
}

// Models do write prose here ("a touch coarser than 9", GPT-5.6 Terra and GPT-5.4 mini, observed
// live 2026-07-30). Whitespace does NOT mean prose: every Eureka Mignon and 1Zpresso entry uses
// compound notation, written "1 + 4" as readily as "1+4".
inline Kind grind(const QJsonObject& advice, QString& out)
{
    const Kind kind = text(advice, "grinderSetting", out);
    // "8.75 (one step finer)" advises 8.75 and "28 clicks" is a setting, but "2 clicks finer" does
    // not advise 2.
    static const QRegularExpression note(QStringLiteral(R"(\s*\(.*\)$)"));
    static const QRegularExpression words(
        QStringLiteral(R"((?:^\S+\s+(?!clicks?$)|\+\s*\S+\s+)[^\d+\s])"),
        QRegularExpression::CaseInsensitiveOption);
    out.remove(note);
    const bool setting = GrinderAliases::looksLikeSetting(out) && !words.match(out).hasMatch();
    return kind == Kind::Usable && !setting ? Kind::Unusable : kind;
}

// rpm, doseG, targetWeightG. QJsonValue::toInt() returns 0 for a JSON string ("rpm": "1400"), for
// null, and for a model that writes 0 meaning "unchanged" against the schema's OMIT, so none of
// those may pass for a value.
inline Kind number(const QJsonObject& advice, const char* key, double& out)
{
    out = 0.0;
    const QJsonValue v = advice.value(QLatin1StringView(key));
    if (v.isUndefined())
        return Kind::None;
    if (!v.isDouble() || v.toDouble() <= 0.0)
        return Kind::Unusable;
    out = v.toDouble();
    return Kind::Usable;
}

}  // namespace AdvisedValue
