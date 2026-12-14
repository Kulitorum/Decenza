#pragma once

#include <QString>
#include <QDate>
#include <QLocale>
#include <QRegularExpression>

// Normalize a stored roast-date string to ISO yyyy-MM-dd for the Visualizer
// payload. Bean-bag shots store ISO; legacy pre-bag shots stored the user's
// display format (e.g. US "12.15.2025").
//
// Visualizer parses roast_date with Date.strptime(user's Visualizer date
// format), falling back to Date.parse (app/models/concerns/date_parseable.rb),
// so a dot-separated string is read correctly only when it matches the
// viewer's setting. ISO always misses strptime (the UI offers only dot formats)
// and resolves identically for every user, which keeps Coffee Management's
// (roaster, name, parsed-date) bag matching correct.
namespace RoastDate {

// Only for a numeric date valid under *both* orders: the legacy display string
// was written in the locale's order.
inline bool localePrefersMonthFirst()
{
    const QString fmt = QLocale().dateFormat(QLocale::ShortFormat);
    const qsizetype mPos = fmt.indexOf(QLatin1Char('M'));
    const qsizetype dPos = fmt.indexOf(QLatin1Char('d'));
    if (mPos < 0 || dPos < 0)
        return true;  // no order to read — default to month-first
    return mPos < dPos;
}

// `raw` unchanged when it is not a date we can confidently parse.
inline QString toIso(const QString& raw);

// The day a stored roast date names, for comparing two of them: de1app's "--"
// is no date, the same as an empty one.
inline QString dayKey(const QString& raw)
{
    const QString s = raw.trimmed();
    return s == QLatin1String("--") ? QString() : toIso(s);
}

inline QString toIso(const QString& raw)
{
    const QString s = raw.trimmed();
    if (s.isEmpty())
        return raw;

    static const QRegularExpression re(
        QStringLiteral("^(\\d{1,4})[\\/.\\-](\\d{1,2})[\\/.\\-](\\d{1,4})$"));
    const QRegularExpressionMatch m = re.match(s);
    if (!m.hasMatch())
        return raw;

    const int g1 = m.captured(1).toInt();
    const int g2 = m.captured(2).toInt();
    const int g3 = m.captured(3).toInt();

    // Year-first (yyyy-MM-dd / yyyy.MM.dd / yyyy/MM/dd) — unambiguous.
    if (m.captured(1).size() == 4) {
        const QDate d(g1, g2, g3);
        return d.isValid() ? d.toString(Qt::ISODate) : raw;
    }

    // Day/month-first: require a 4-digit trailing year to stay unambiguous.
    if (m.captured(3).size() != 4)
        return raw;
    const QDate monthFirst(g3, g1, g2);  // g1=MM, g2=DD
    const QDate dayFirst(g3, g2, g1);    // g1=DD, g2=MM

    if (monthFirst.isValid() && dayFirst.isValid())
        return (localePrefersMonthFirst() ? monthFirst : dayFirst).toString(Qt::ISODate);
    if (monthFirst.isValid())
        return monthFirst.toString(Qt::ISODate);
    if (dayFirst.isValid())
        return dayFirst.toString(Qt::ISODate);
    return raw;
}

}  // namespace RoastDate
