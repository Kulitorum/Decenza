#pragma once

#include <QList>
#include <QSqlQuery>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// A shot's bean, read in one place: the bean_values row its bean_values_id
// links (version-coffee-bags). Every SQL reader names a field through col() and
// adds joins() to its FROM. Writers do not use it.
namespace BagJoin {

enum class Field {
    Roaster, Coffee, RoastDate, RoastLevel, BeanBaseJson, BeanBaseId,
    FrozenDate, DefrostDate, StorageHint, OpenedDate, BeanNotes, BagId,
};

struct Column {
    Field field;
    const char* column;  // SELECT alias, and the name the shot map / filter allow-list use
    const char* key;     // shot map / ShotProjection key
    const char* values;  // column on bean_values
};

inline const QList<Column>& columns()
{
    static const QList<Column> cols = {
        { Field::Roaster,      "bean_brand",    "beanBrand",    "roaster_name" },
        { Field::Coffee,       "bean_type",     "beanType",     "coffee_name" },
        { Field::RoastDate,    "roast_date",    "roastDate",    "roast_date" },
        { Field::RoastLevel,   "roast_level",   "roastLevel",   "roast_level" },
        { Field::BeanBaseJson, "beanbase_json", "beanBaseJson", "beanbase_json" },
        { Field::BeanBaseId,   "beanbase_id",   "beanBaseId",   "beanbase_id" },
        { Field::FrozenDate,   "frozen_date",   "frozenDate",   "frozen_date" },
        { Field::DefrostDate,  "defrost_date",  "defrostDate",  "defrost_date" },
        { Field::StorageHint,  "storage_hint",  "storageHint",  "storage_hint" },
        { Field::OpenedDate,   "opened_date",   "openedDate",   "opened_date" },
        { Field::BeanNotes,    "bean_notes",    "beanNotes",    "bean_notes" },
        { Field::BagId,        "bag_id",        "bagId",        "bag_id" },
    };
    return cols;
}

inline const Column& column(Field f)
{
    for (const Column& c : columns())
        if (c.field == f)
            return c;
    Q_UNREACHABLE();
}

inline QString valuesAlias(const QString& shotAlias)
{
    return shotAlias + QStringLiteral("_bv");
}

// The SQL expression for one bean field of the shot aliased `shotAlias`.
inline QString col(Field f, const QString& shotAlias = QStringLiteral("s"))
{
    return valuesAlias(shotAlias) + QLatin1Char('.') + QLatin1String(column(f).values);
}

// What a reader adds to its FROM after the shots table. Every table it adds is
// aliased from `shotAlias`, never by a bare table name: callers join
// `coffee_bags b`/`cb` themselves and correlate on an outer `coffee_bags.id`,
// which a bare inner name would capture.
inline QString joins(const QString& shotAlias = QStringLiteral("s"))
{
    return QStringLiteral(" LEFT JOIN bean_values %1 ON %1.id = %2.bean_values_id ")
        .arg(valuesAlias(shotAlias), shotAlias);
}

// `fields`, each under its column name, comma-separated, for a SELECT list.
inline QString selectList(const QList<Field>& fields, const QString& shotAlias = QStringLiteral("s"))
{
    QStringList parts;
    for (Field f : fields)
        parts << QStringLiteral("%1 AS %2").arg(col(f, shotAlias), QLatin1String(column(f).column));
    return parts.join(QStringLiteral(", "));
}

// One text field read by selectList(), by its alias.
inline QString value(const QSqlQuery& query, Field f)
{
    return query.value(QLatin1String(column(f).column)).toString();
}

// Text fields read by selectList(), copied into `shot` under their map keys.
// bagId is left to the caller: its NULL reading (-1) is the caller's convention.
inline void readInto(const QSqlQuery& query, const QList<Field>& fields, QVariantMap& shot)
{
    for (Field f : fields) {
        if (f != Field::BagId)
            shot[QLatin1String(column(f).key)] = value(query, f);
    }
}

// "Same bean": roaster and coffee equal after trimming, ignoring case. SQLite's
// LOWER folds ASCII only, so the C++ key folds ASCII only too: the two sides of a
// query that matches in SQL and filters in C++ must agree.
inline QString identityKeySql(const QString& shotAlias = QStringLiteral("s"))
{
    return QStringLiteral("LOWER(TRIM(COALESCE(%1,''))) || char(31) || LOWER(TRIM(COALESCE(%2,'')))")
        .arg(col(Field::Roaster, shotAlias), col(Field::Coffee, shotAlias));
}

// Two SQL text expressions (columns or placeholders) equal by the same rule. Both
// sides are COALESCEd: a null QString binds as SQL NULL (qsql_sqlite.cpp:506,
// qsqlresult.cpp:604-605), which equals nothing.
inline QString sameTextSql(const QString& lhs, const QString& rhs)
{
    return QStringLiteral("LOWER(TRIM(COALESCE(%1,''))) = LOWER(TRIM(COALESCE(%2,'')))").arg(lhs, rhs);
}

// One bean text field equals `param` (a placeholder or an expression).
inline QString fieldMatchSql(Field f, const QString& param, const QString& shotAlias = QStringLiteral("s"))
{
    return sameTextSql(col(f, shotAlias), param);
}

// The shot's bean equals the bean bound at the two placeholders.
inline QString identityMatchSql(const QString& roasterParam, const QString& coffeeParam,
                                const QString& shotAlias = QStringLiteral("s"))
{
    return fieldMatchSql(Field::Roaster, roasterParam, shotAlias) + QStringLiteral(" AND ")
        + fieldMatchSql(Field::Coffee, coffeeParam, shotAlias);
}

inline QString asciiLower(QString s)
{
    for (QChar& ch : s)
        if (ch.unicode() >= 'A' && ch.unicode() <= 'Z')
            ch = QChar(ch.unicode() + ('a' - 'A'));
    return s;
}

// SQLite's TRIM strips spaces only; so does this.
inline QString sqlTrim(const QString& s)
{
    qsizetype b = 0, e = s.size();
    while (b < e && s.at(b) == QLatin1Char(' ')) ++b;
    while (e > b && s.at(e - 1) == QLatin1Char(' ')) --e;
    return s.mid(b, e - b);
}

// U+001F, not a printable character: "A|B"+"C" and "A"+"B|C" must stay two keys.
inline constexpr QChar kKeySeparator{0x1F};

inline QString identityKey(const QString& roaster, const QString& coffee)
{
    return asciiLower(sqlTrim(roaster)) + kKeySeparator + asciiLower(sqlTrim(coffee));
}

inline bool sameBean(const QString& roasterA, const QString& coffeeA,
                     const QString& roasterB, const QString& coffeeB)
{
    return identityKey(roasterA, coffeeA) == identityKey(roasterB, coffeeB);
}

// "Roaster Coffee", as BagName.fullName builds it in QML.
inline QString beanLabel(const QString& roaster, const QString& coffee)
{
    return (roaster.trimmed() + QLatin1Char(' ') + coffee.trimmed()).trimmed();
}

} // namespace BagJoin
