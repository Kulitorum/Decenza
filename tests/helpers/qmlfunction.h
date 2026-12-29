#pragma once

#include <QString>

namespace QmlTestSource {
inline QString block(const QString& source, const QString& needle)
{
    const qsizetype start = source.indexOf(needle);
    if (start < 0 || source.indexOf(needle, start + 1) >= 0) return QString();
    int depth = 0;
    for (qsizetype i = source.indexOf(QLatin1Char('{'), start); i >= 0 && i < source.size(); ++i) {
        if (source[i] == QLatin1Char('{')) ++depth;
        else if (source[i] == QLatin1Char('}') && --depth == 0)
            return source.mid(start, i - start + 1);
    }
    return QString();
}

inline QString function(const QString& source, const QString& name)
{
    return block(source, QStringLiteral("function ") + name + QLatin1Char('('));
}

inline QString handler(const QString& source, const QString& name)
{
    const QString prefix = name + QStringLiteral(": ");
    return block(source, prefix + QLatin1Char('{')).mid(prefix.size());
}
} // namespace QmlTestSource
