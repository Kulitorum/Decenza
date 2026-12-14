#pragma once

#include "core/dbutils.h"
#include "core/yieldspec.h"

#include <QHash>
#include <QSqlQuery>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <cstddef>
#include <type_traits>

// One ordered table of a storage's columns. The SELECT list, the positional
// read, the INSERT binds, the update map and the QVariantMap round-trip all
// come from it, so none of them can drift from the others. The physical schema
// (CREATE TABLE and migrations) is the one thing not generated from it.
//
// Each factory and setter is pinned to its member's type, so a row built with
// the wrong kind (a double column on a qint64 member, which would truncate)
// does not compile.
namespace StorageColumns {

template<class P> struct MemberOf;
template<class R, class T> struct MemberOf<T R::*> { using Row = R; using Type = T; };
template<auto M> using RowOf = typename MemberOf<decltype(M)>::Row;
template<auto M> using TypeOf = typename MemberOf<decltype(M)>::Type;

template<class Row> struct Column {
    const char* sql;                          // SQLite column name
    const char* key;                          // camelCase struct / QVariantMap key
    bool writable;                            // in INSERT and the update map; false for ids and SQL-defaulted columns
    void (*read)(Row&, const QVariant&);      // SELECT value -> field, read positionally
    QVariant (*bind)(const Row&);             // field -> INSERT bind; null when !writable
    QVariant (*get)(const Row&);              // field -> QVariantMap value
    void (*set)(Row&, const QVariant&);       // QVariantMap value -> field
    bool visualizer = false;                  // Visualizer stores it on its bean record (bags only)
};

template<auto M> QVariant get(const RowOf<M>& r) { return QVariant::fromValue(r.*M); }
template<auto M> void setString(RowOf<M>& r, const QVariant& v)
{
    static_assert(std::is_same_v<TypeOf<M>, QString>);
    r.*M = v.toString();
}
template<auto M> void setI64(RowOf<M>& r, const QVariant& v)
{
    static_assert(std::is_same_v<TypeOf<M>, qint64>);
    r.*M = v.toLongLong();
}
template<auto M> void setDouble(RowOf<M>& r, const QVariant& v)
{
    static_assert(std::is_same_v<TypeOf<M>, double>);
    r.*M = v.toDouble();
}

// Empty string binds as NULL.
template<auto M> constexpr Column<RowOf<M>> str(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, QString>);
    return { sql, key, true, &setString<M>,
             [](const RowOf<M>& r) { return nullIfEmpty(r.*M); },
             &get<M>, &setString<M> };
}

// Zero or negative binds as NULL.
template<auto M> constexpr Column<RowOf<M>> dbl(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, double>);
    return { sql, key, true, &setDouble<M>,
             [](const RowOf<M>& r) { return nullIfZero(r.*M); },
             &get<M>, &setDouble<M> };
}

// Binds 0 and negatives as themselves, for a value whose 0 means something.
template<auto M> constexpr Column<RowOf<M>> signedDbl(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, double>);
    return { sql, key, true, &setDouble<M>,
             [](const RowOf<M>& r) { return QVariant(r.*M); },
             &get<M>, &setDouble<M> };
}

template<auto M> constexpr Column<RowOf<M>> boolean(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, bool>);
    return { sql, key, true,
             [](RowOf<M>& r, const QVariant& v) { r.*M = v.toInt() != 0; },
             [](const RowOf<M>& r) { return QVariant((r.*M) ? 1 : 0); },
             &get<M>,
             [](RowOf<M>& r, const QVariant& v) { r.*M = v.toBool(); } };
}

// A positive value (an id, epoch or RPM); 0 or negative binds as NULL.
template<auto M> constexpr Column<RowOf<M>> positive(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, qint64>);
    return { sql, key, true, &setI64<M>,
             [](const RowOf<M>& r) { return (r.*M) > 0 ? QVariant(r.*M) : QVariant(); },
             &get<M>, &setI64<M> };
}

// NULL or junk reads as "none", and "none" is stored explicitly, so the
// normalized mode is never empty and never binds as NULL.
template<auto M> constexpr Column<RowOf<M>> yieldMode(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, QString>);
    constexpr auto normalize = [](RowOf<M>& r, const QVariant& v) { r.*M = YieldSpec::normalizedMode(v.toString()); };
    return { sql, key, true, normalize,
             [](const RowOf<M>& r) { return QVariant(YieldSpec::normalizedMode(r.*M)); },
             &get<M>, normalize };
}

// Read, but never written by INSERT or the update map.
template<auto M> constexpr Column<RowOf<M>> readOnly(const char* sql, const char* key)
{
    static_assert(std::is_same_v<TypeOf<M>, qint64>);
    return { sql, key, false, &setI64<M>, nullptr, &get<M>, &setI64<M> };
}

template<class Row> constexpr Column<Row> synced(Column<Row> c)
{
    c.visualizer = true;
    return c;
}

template<class Row, std::size_t N>
QString sqlList(const Column<Row> (&cols)[N])
{
    QStringList names;
    for (const Column<Row>& c : cols)
        names << QLatin1String(c.sql);
    return names.join(QStringLiteral(", "));
}

// The writable columns by camelCase key, for a field-by-field update.
template<class Row, std::size_t N>
QHash<QString, const Column<Row>*> writableByKey(const Column<Row> (&cols)[N])
{
    QHash<QString, const Column<Row>*> map;
    for (const Column<Row>& c : cols)
        if (c.writable)
            map.insert(QString::fromLatin1(c.key), &c);
    return map;
}

// Reads a row SELECTed with sqlList(cols), starting at column 0.
template<class Row, std::size_t N>
void readRow(Row& row, const QSqlQuery& query, const Column<Row> (&cols)[N])
{
    for (std::size_t i = 0; i < N; ++i)
        cols[i].read(row, query.value(static_cast<int>(i)));
}

// Prepares an INSERT of row's writable columns into table.
template<class Row, std::size_t N>
void prepareInsert(QSqlQuery& query, const QString& table, const Row& row, const Column<Row> (&cols)[N])
{
    QStringList names, placeholders;
    for (const Column<Row>& c : cols) {
        if (!c.writable)
            continue;
        names << QLatin1String(c.sql);
        placeholders << QStringLiteral("?");
    }
    query.prepare(QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                      .arg(table, names.join(QStringLiteral(", ")), placeholders.join(QStringLiteral(", "))));
    int i = 0;
    for (const Column<Row>& c : cols)
        if (c.writable)
            query.bindValue(i++, c.bind(row));
}

template<class Row, std::size_t N>
QVariantMap toMap(const Row& row, const Column<Row> (&cols)[N])
{
    QVariantMap map;
    for (const Column<Row>& c : cols)
        map.insert(QString::fromLatin1(c.key), c.get(row));
    return map;
}

// Absent keys keep the struct's member defaults.
template<class Row, std::size_t N>
void fromMap(Row& row, const QVariantMap& map, const Column<Row> (&cols)[N])
{
    for (const Column<Row>& c : cols) {
        const auto it = map.constFind(QString::fromLatin1(c.key));
        if (it != map.cend())
            c.set(row, *it);
    }
}

} // namespace StorageColumns
