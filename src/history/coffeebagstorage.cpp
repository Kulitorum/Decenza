#include "core/diagnosticlogging.h"
#include "coffeebagstorage.h"
#include "bagjoin.h"
#include "core/dbutils.h"
#include "core/yieldspec.h"
#include "network/beanbase_blob.h"
#include "network/roastdate.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QSqlDatabase>
#include <QSqlRecord>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDate>
#include <algorithm>
#include <QDateTime>
#include <QSet>
#include <QThread>
#include <QDebug>
#include <QPointer>

#include <iterator>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace {

QVariant nullIfEmpty(const QString& s) {
    return s.isEmpty() ? QVariant() : QVariant(s);
}

// -------------------------------------------------------------------------
// Single source of truth for the coffee_bags column set.
//
// Every per-column code representation — the SELECT list, the positional read
// in bagFromQueryRow, the INSERT list + binds, the camelCase->column update
// map, the Visualizer-stored subset, and the QVariantMap round-trip — is
// DERIVED from this one ordered table, so those can't drift out of sync, and
// bagFromQueryRow can no longer read the wrong column positionally because it
// indexes the SAME array the SELECT is built from.
//
// The one thing NOT generated from this table is the physical schema: the
// CREATE TABLE in ensureTableStatic (plus its created_at/updated_at bookkeeping
// columns, which kCols does not model) and the migrations. Adding a column is a
// kCols row here PLUS a matching schema/migration edit there. A `values` row
// lives on the bag's current bean_values row, not on coffee_bags.
//
// `shotCount` is intentionally NOT in this table, and not a CoffeeBag field at
// all: it is a per-query aggregate fed by loadInventoryStatic's subquery alias.
// It rides on InventoryBag (the inventory loader's return type) and is injected
// into the variant map by InventoryBag::toVariantMap, so the CoffeeBag maps stay
// pure column round-trips.
//
// Per-column behaviour is parameterised on the CoffeeBag member pointer so the
// member is named exactly once per row (via the COL_* macros below). The
// static_asserts pin each hook to the member type its conversion expects, so a
// future row built with the wrong COL_* macro (e.g. COL_DBL on a qint64 member,
// which would silently truncate) is a compile error rather than silent
// data corruption.
template<auto M> using BagMemberT = std::remove_reference_t<decltype(std::declval<CoffeeBag&>().*M)>;

template<auto M> void readStr (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, QString>); b.*M = v.toString(); }
template<auto M> void readDbl (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, double>);  b.*M = v.toDouble(); }
template<auto M> void readI64 (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, qint64>);  b.*M = v.toLongLong(); }
template<auto M> void readBool(CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, bool>);    b.*M = v.toInt() != 0; }

template<auto M> QVariant bindStr  (const CoffeeBag& b) { static_assert(std::is_same_v<BagMemberT<M>, QString>); return nullIfEmpty(b.*M); }
template<auto M> QVariant bindDbl  (const CoffeeBag& b) { static_assert(std::is_same_v<BagMemberT<M>, double>);  return nullIfZero(b.*M); }
template<auto M> QVariant bindBool (const CoffeeBag& b) { static_assert(std::is_same_v<BagMemberT<M>, bool>);    return (b.*M) ? 1 : 0; }
template<auto M> QVariant bindEpoch(const CoffeeBag& b) { static_assert(std::is_same_v<BagMemberT<M>, qint64>);  return (b.*M) > 0 ? QVariant(b.*M) : QVariant(); }

template<auto M> QVariant getMember(const CoffeeBag& b) { return QVariant::fromValue(b.*M); }
template<auto M> void setStr (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, QString>); b.*M = v.toString(); }
template<auto M> void setDbl (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, double>);  b.*M = v.toDouble(); }
template<auto M> void setI64 (CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, qint64>);  b.*M = v.toLongLong(); }
template<auto M> void setBool(CoffeeBag& b, const QVariant& v) { static_assert(std::is_same_v<BagMemberT<M>, bool>);    b.*M = v.toBool(); }

struct BagCol {
    const char* sql;                              // SQLite column name
    const char* key;                              // camelCase CoffeeBag / QVariantMap key
    bool visualizer;                              // Visualizer stores this on its bean record
    bool writable;                                // in INSERT + the update map (false only for autoincrement id)
    void (*read)(CoffeeBag&, const QVariant&);    // SELECT row value -> field (read positionally)
    QVariant (*bind)(const CoffeeBag&);           // field -> INSERT bind (NULL-collapsing); null when !writable
    QVariant (*get)(const CoffeeBag&);            // field -> QVariantMap value
    void (*set)(CoffeeBag&, const QVariant&);     // QVariantMap value -> field
};

// kind is NOT NULL DEFAULT 'coffee', but the kCols INSERT names every column,
// so the SQL default never applies — and bindStr's empty->NULL collapse would
// violate the constraint for a CoffeeBag read from a pre-28 source (backup /
// device-transfer import reads the missing column as ""). Normalize at bind
// time instead so stored kinds are always uniform.
QVariant bindKind(const CoffeeBag& b) {
    return b.kind.isEmpty() ? QStringLiteral("coffee") : b.kind;
}

// yield_mode hooks (add-yield-ratio-anchor): NULL / junk normalizes to
// "none" on every path, and "none" is stored explicitly — the normalized
// mode is never empty, so bindStr's empty->NULL collapse never applies.
void readYieldMode(CoffeeBag& b, const QVariant& v) { b.yieldMode = YieldSpec::normalizedMode(v.toString()); }
QVariant bindYieldMode(const CoffeeBag& b) { return YieldSpec::normalizedMode(b.yieldMode); }
void setYieldMode(CoffeeBag& b, const QVariant& v) { b.yieldMode = YieldSpec::normalizedMode(v.toString()); }

// String columns carry an explicit Visualizer flag (the identity/lifecycle
// strings sync; storage_hint/opened_date and the visualizer_* strings do not).
// The numeric/bool columns are local-only, except in_inventory, spelled out below.
#define COL_STR(sqlName, member, viz) \
    BagCol{ sqlName, #member, viz, true, \
            &readStr<&CoffeeBag::member>, &bindStr<&CoffeeBag::member>, \
            &getMember<&CoffeeBag::member>, &setStr<&CoffeeBag::member> }
#define COL_DBL(sqlName, member) \
    BagCol{ sqlName, #member, false, true, \
            &readDbl<&CoffeeBag::member>, &bindDbl<&CoffeeBag::member>, \
            &getMember<&CoffeeBag::member>, &setDbl<&CoffeeBag::member> }
#define COL_BOOL(sqlName, member) \
    BagCol{ sqlName, #member, false, true, \
            &readBool<&CoffeeBag::member>, &bindBool<&CoffeeBag::member>, \
            &getMember<&CoffeeBag::member>, &setBool<&CoffeeBag::member> }
#define COL_EPOCH(sqlName, member) \
    BagCol{ sqlName, #member, false, true, \
            &readI64<&CoffeeBag::member>, &bindEpoch<&CoffeeBag::member>, \
            &getMember<&CoffeeBag::member>, &setI64<&CoffeeBag::member> }
#define COL_ID(sqlName, member) \
    BagCol{ sqlName, #member, false, false, \
            &readI64<&CoffeeBag::member>, nullptr, \
            &getMember<&CoffeeBag::member>, &setI64<&CoffeeBag::member> }

const BagCol kCols[] = {
    COL_ID   ("id",                    id),
    COL_STR  ("roaster_name",          roasterName,         true),
    COL_STR  ("coffee_name",           coffeeName,          true),
    COL_STR  ("roast_date",            roastDate,           true),
    COL_STR  ("roast_level",           roastLevel,          true),
    BagCol   { "kind", "kind", false, true,
               &readStr<&CoffeeBag::kind>, &bindKind,
               &getMember<&CoffeeBag::kind>, &setStr<&CoffeeBag::kind> },
    COL_STR  ("beanbase_id",           beanBaseId,          true),
    COL_STR  ("beanbase_json",         beanBaseData,        true),
    COL_STR  ("frozen_date",           frozenDate,          true),
    COL_STR  ("defrost_date",          defrostDate,         true),
    // Non-frozen storage lifecycle (bean-freshness-followup). Local-only
    // (visualizer=false): the AI reads them, but Visualizer's coffee-bag
    // record has no equivalent field, so an edit touching only these two
    // must NOT trigger a bag PATCH (touchesVisualizerFields stays false).
    // Unlike frozen_date/defrost_date above (visualizer=true — they map to
    // Visualizer's frozen_date/defrosted_date), these have no remote home.
    COL_STR  ("storage_hint",          storageHint,         false),
    COL_STR  ("opened_date",           openedDate,          false),
    COL_STR  ("notes",                 notes,               true),
    COL_DBL  ("start_weight_g",        startWeightG),
    // Visualizer-synced since its API takes archived_at: finishing a bag
    // archives it there (VisualizerSync::bagArchiveForPush).
    BagCol   { "in_inventory", "inInventory", true, true,
               &readBool<&CoffeeBag::inInventory>, &bindBool<&CoffeeBag::inInventory>,
               &getMember<&CoffeeBag::inInventory>, &setBool<&CoffeeBag::inInventory> },
    COL_DBL  ("dose_weight_g",         doseWeightG),
    // Yield spec (add-yield-ratio-anchor). Local-only like the dose
    // (visualizer=false on both columns — Visualizer's bag record
    // has no yield concept, so an anchor edit must never trigger a PATCH).
    // Plain COL_DBL is safe for yield_value (strictly positive in both
    // modes); yield_mode normalizes through YieldSpec so NULL/junk reads as
    // "none". The legacy yield_override_g column is dead in place
    // (migration 34).
    COL_DBL  ("yield_value",           yieldValue),
    BagCol   { "yield_mode", "yieldMode", false, true,
               &readYieldMode, &bindYieldMode,
               &getMember<&CoffeeBag::yieldMode>, &setYieldMode },
    COL_STR  ("visualizer_bag_id",     visualizerBagId,     false),
    COL_STR  ("visualizer_roaster_id", visualizerRoasterId, false),
    COL_BOOL ("visualizer_sync_pending", visualizerSyncPending),
    COL_STR  ("visualizer_seen",       visualizerSeen,      false),
    COL_EPOCH("last_used",             lastUsedEpoch),
};

#undef COL_STR
#undef COL_DBL
#undef COL_BOOL
#undef COL_EPOCH
#undef COL_ID

constexpr int kColCount = static_cast<int>(std::size(kCols));

// bean-values "Shot-visible values are defined once": a bag column is
// shot-visible, living in the bag's current bean_values row, when the shot
// join reads it from bean_values.
bool isValueCol(const BagCol& c)
{
    static const QSet<QString> names = []() {
        QSet<QString> n;
        for (const BagJoin::Column& j : BagJoin::columns())
            n.insert(QLatin1String(j.values));
        return n;
    }();
    return names.contains(QLatin1String(c.sql));
}

// The bag read: coffee_bags `b` joined to its current bean_values row `v`. The
// SELECT list follows kCols' order, so bagFromQueryRow reads it positionally;
// the bag's markers column comes last.
const QString& bagSelectList() {
    static const QString cols = []() {
        QStringList names;
        for (const BagCol& c : kCols)
            names << (isValueCol(c) ? QStringLiteral("v.") : QStringLiteral("b.")) + QLatin1String(c.sql);
        names << QStringLiteral("b.beanbase_markers");
        return names.join(QStringLiteral(", "));
    }();
    return cols;
}

const QString kBagFrom = QStringLiteral(
    " FROM coffee_bags b LEFT JOIN bean_values v ON v.id = b.current_values_id ");

// The bean_values columns, in kCols' order.
const QStringList& valueColumnNames() {
    static const QStringList names = []() {
        QStringList n;
        for (const BagCol& c : kCols)
            if (isValueCol(c))
                n << QLatin1String(c.sql);
        return n;
    }();
    return names;
}

// Callers see a bag's markers (BeanBaseBlob::markerKeys) inside beanBaseData;
// storage splits them out on write and merges them back on read, so no marker
// reaches a bean_values row.
// `blob` without its markers, and the markers as their own object. A blob that
// is not a JSON object is left whole: never rebuild what cannot be parsed.
void splitMarkers(const QString& blob, QString* valuesBlob, QString* markers)
{
    *valuesBlob = blob;
    markers->clear();
    if (blob.trimmed().isEmpty())
        return;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(blob.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;
    QJsonObject obj = doc.object();
    QJsonObject marks;
    for (const QString& key : BeanBaseBlob::markerKeys()) {
        if (obj.contains(key))
            marks.insert(key, obj.take(key));
    }
    if (marks.isEmpty())
        return;
    *valuesBlob = obj.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    *markers = QString::fromUtf8(QJsonDocument(marks).toJson(QJsonDocument::Compact));
}

QString mergeMarkers(const QString& valuesBlob, const QString& markers)
{
    if (markers.isEmpty())
        return valuesBlob;
    const QJsonObject marks = QJsonDocument::fromJson(markers.toUtf8()).object();
    if (marks.isEmpty())
        return valuesBlob;
    QJsonObject obj;
    if (!valuesBlob.trimmed().isEmpty()) {
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(valuesBlob.toUtf8(), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
            return valuesBlob;
        obj = doc.object();
    }
    for (auto it = marks.constBegin(); it != marks.constEnd(); ++it)
        obj.insert(it.key(), it.value());
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// Two detail blobs hold the same details: equal JSON objects (key order and
// spacing aside), else equal text.
bool sameBlob(const QString& a, const QString& b)
{
    if (a == b)
        return true;
    if (a.trimmed().isEmpty() || b.trimmed().isEmpty())
        return a.trimmed().isEmpty() && b.trimmed().isEmpty();
    const QJsonDocument docA = QJsonDocument::fromJson(a.toUtf8());
    const QJsonDocument docB = QJsonDocument::fromJson(b.toUtf8());
    return docA.isObject() && docB.isObject() && docA.object() == docB.object();
}

// camelCase CoffeeBag key -> column descriptor, for the writable columns only
// (everything but the autoincrement id). Drives updateBagFieldsStatic, which
// reaches through the descriptor to the column's sql name and its set/bind
// hooks so update-time value coercion is the SAME logic as insert.
const QHash<QString, const BagCol*>& bagColumnForKey() {
    static const QHash<QString, const BagCol*> map = []() {
        QHash<QString, const BagCol*> m;
        for (const BagCol& c : kCols)
            if (c.writable)
                m.insert(QString::fromLatin1(c.key), &c);
        return m;
    }();
    return map;
}

// The camelCase keys whose values Visualizer stores on its bean record.
// Drives touchesVisualizerFields.
const QSet<QString>& bagVisualizerKeys() {
    static const QSet<QString> keys = []() {
        QSet<QString> s;
        for (const BagCol& c : kCols)
            if (c.visualizer)
                s.insert(QString::fromLatin1(c.key));
        return s;
    }();
    return keys;
}

} // namespace

namespace {

// What a new bag of an existing roast writes onto that bag (`stored`): it
// returns to inventory, and a freeze entered on the form is recorded. Nothing
// else is applied; the bag's details change through Edit. A freeze with a thaw
// given, or onto a finished bag, is written as a pair; otherwise an open bag
// already frozen keeps its dates and an open bag frozen now gets freezeDate,
// which keeps the portion in use (updateBagFieldsInTransaction).
QVariantMap reuseFields(const QVariantMap& bagMap, const CoffeeBag& stored)
{
    QVariantMap fields;
    if (!stored.inInventory)
        fields.insert(QStringLiteral("inInventory"), true);
    const QString freeze = bagMap.value(QStringLiteral("frozenDate")).toString().trimmed();
    const QString thaw = bagMap.value(QStringLiteral("defrostDate")).toString().trimmed();
    if (freeze.isEmpty())
        return fields;
    if (!stored.inInventory || !thaw.isEmpty()) {
        fields.insert(QStringLiteral("frozenDate"), freeze);
        fields.insert(QStringLiteral("defrostDate"), thaw);
    } else if (stored.frozenDate.isEmpty()) {
        fields.insert(QStringLiteral("freezeDate"), freeze);
    }
    return fields;
}

QVariantList valueBinds(const CoffeeBag& bag)
{
    QVariantList binds;
    for (const BagCol& c : kCols)
        if (isValueCol(c))
            binds << c.bind(bag);
    return binds;
}

struct ValuesRow {
    qint64 id = 0;
    CoffeeBag values;
    QString beanNotes;
};

// `asRecorded` compares roast dates as the day they name (RoastDate::dayKey), for
// matching a recorded bean to a row; an edit compares them as written, or a
// reformatted date would never be saved.
bool sameValues(const CoffeeBag& a, const QString& notesA, const CoffeeBag& b, const QString& notesB,
                bool asRecorded)
{
    if (notesA != notesB)
        return false;
    for (const BagCol& c : kCols) {
        if (!isValueCol(c))
            continue;
        const QString x = c.get(a).toString();
        const QString y = c.get(b).toString();
        const QLatin1StringView key(c.key);
        if (key == QLatin1StringView("beanBaseData")) {
            if (!sameBlob(x, y))
                return false;
        } else if (asRecorded && key == QLatin1StringView("roastDate")) {
            if (RoastDate::dayKey(x) != RoastDate::dayKey(y))
                return false;
        } else if (x != y) {
            return false;
        }
    }
    return true;
}

// The rows of `bagId`, its current row first, then newest first.
std::optional<QVector<ValuesRow>> loadValuesRows(QSqlDatabase& db, qint64 bagId, qint64* currentId)
{
    QSqlQuery q(db);
    bool ok = q.prepare(QStringLiteral("SELECT b.current_values_id, v.id, v.%1, v.bean_notes FROM coffee_bags b "
                                       "LEFT JOIN bean_values v ON v.bag_id = b.id WHERE b.id = ? "
                                       "ORDER BY (v.id = b.current_values_id) DESC, v.id DESC")
                            .arg(valueColumnNames().join(QStringLiteral(", v."))));
    if (ok) {
        q.addBindValue(bagId);
        ok = q.exec();
    }
    if (!ok) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "values unreadable:" << q.lastError().text();
        return std::nullopt;
    }
    QVector<ValuesRow> rows;
    if (currentId)
        *currentId = 0;
    while (q.next()) {
        if (currentId)
            *currentId = q.value(0).toLongLong();
        if (q.value(1).isNull())
            continue;
        ValuesRow row;
        row.id = q.value(1).toLongLong();
        int i = 2;
        for (const BagCol& c : kCols)
            if (isValueCol(c))
                c.read(row.values, q.value(i++));
        row.beanNotes = q.value(i).toString();
        rows.append(row);
    }
    if (q.lastError().isValid()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "values scan failed:" << q.lastError().text();
        return std::nullopt;
    }
    return rows;
}

qint64 insertValuesRow(QSqlDatabase& db, qint64 bagId, const CoffeeBag& values, const QString& beanNotes)
{
    QStringList placeholders;
    placeholders.fill(QStringLiteral("?"), valueColumnNames().size() + 2);
    QSqlQuery q(db);
    if (!q.prepare(QStringLiteral("INSERT INTO bean_values (bag_id, %1, bean_notes) VALUES (%2)")
                       .arg(valueColumnNames().join(QStringLiteral(", ")), placeholders.join(QStringLiteral(", "))))) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "values insert for bag" << bagId << "failed:" << q.lastError().text();
        return -1;
    }
    q.addBindValue(bagId);
    for (const QVariant& v : valueBinds(values))
        q.addBindValue(v);
    q.addBindValue(nullIfEmpty(beanNotes));
    if (!q.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "values insert for bag" << bagId << "failed:" << q.lastError().text();
        return -1;
    }
    return q.lastInsertId().toLongLong();
}

bool setCurrentValues(QSqlDatabase& db, qint64 bagId, qint64 valuesId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE coffee_bags SET current_values_id = ? WHERE id = ?"));
    q.addBindValue(valuesId);
    q.addBindValue(bagId);
    if (!q.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "current values not set:" << q.lastError().text();
        return false;
    }
    return true;
}

// bean-values "Editing a bag never changes a saved shot": a change edits the
// current row in place while no shot links it, else becomes a new current row.
// Runs inside the caller's transaction.
bool editCurrentValues(QSqlDatabase& db, qint64 bagId, const QVariantMap& changes)
{
    qint64 currentId = 0;
    const auto rows = loadValuesRows(db, bagId, &currentId);
    if (!rows)
        return false;
    const ValuesRow* current = !rows->isEmpty() && rows->first().id == currentId ? &rows->first() : nullptr;
    CoffeeBag edited = current ? current->values : CoffeeBag();
    const QHash<QString, const BagCol*>& columnFor = bagColumnForKey();
    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
        columnFor.value(it.key())->set(edited, it.value());
    const QString notes = current ? current->beanNotes : QString();
    if (current && sameValues(edited, notes, current->values, notes, /*asRecorded*/ false))
        return true;

    bool inUse = true;
    if (current) {
        QSqlQuery use(db);
        use.prepare(QStringLiteral("SELECT EXISTS (SELECT 1 FROM shots WHERE bean_values_id = ?)"));
        use.addBindValue(current->id);
        if (!use.exec() || !use.next()) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "values use check failed:"
                                                    << use.lastError().text();
            return false;
        }
        inUse = use.value(0).toBool();
    }
    if (!inUse) {
        QStringList assignments;
        for (const QString& name : valueColumnNames())
            assignments << name + QStringLiteral(" = ?");
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE bean_values SET %1 WHERE id = ?").arg(assignments.join(QStringLiteral(", "))));
        for (const QVariant& v : valueBinds(edited))
            update.addBindValue(v);
        update.addBindValue(current->id);
        if (!update.exec()) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "values update failed:"
                                                    << update.lastError().text();
            return false;
        }
        return true;
    }
    const qint64 newId = insertValuesRow(db, bagId, edited, notes);
    return newId > 0 && setCurrentValues(db, bagId, newId);
}

// A SAVEPOINT nests inside a caller's transaction and opens one where there is
// none, deferred. Work that reads before it writes (createOrReuseBagStatic) runs
// inside a DbWriteTxn so the write lock is taken first (dbutils.h).
struct Savepoint {
    QSqlDatabase& db;
    const char* name;
    bool open = false;
    Savepoint(QSqlDatabase& d, const char* n) : db(d), name(n)
    {
        QSqlQuery q(db);
        open = q.exec(QStringLiteral("SAVEPOINT %1").arg(QLatin1String(name)));
        if (!open)
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << name << "could not start:" << q.lastError().text();
    }
    bool release()
    {
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("RELEASE %1").arg(QLatin1String(name)))) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << name << "could not be released:" << q.lastError().text();
            return false;
        }
        open = false;
        return true;
    }
    ~Savepoint()
    {
        if (!open)
            return;
        QSqlQuery q(db);
        q.exec(QStringLiteral("ROLLBACK TO %1").arg(QLatin1String(name)));
        q.exec(QStringLiteral("RELEASE %1").arg(QLatin1String(name)));
    }
};

} // namespace

QVariantMap CoffeeBag::toVariantMap() const
{
    QVariantMap map;
    for (const BagCol& c : kCols)
        map.insert(QString::fromLatin1(c.key), c.get(*this));
    return map;
}

CoffeeBag CoffeeBag::fromVariantMap(const QVariantMap& map)
{
    // Absent keys keep the struct's member defaults, which match the previous
    // map.value(key, <default>) defaults exactly (inInventory = true, the rest
    // 0 / empty string) — so the round-trip behaviour is unchanged.
    CoffeeBag bag;
    for (const BagCol& c : kCols) {
        const QString key = QString::fromLatin1(c.key);
        if (map.contains(key))
            c.set(bag, map.value(key));
    }
    return bag;
}

// static
TeaBrewingData CoffeeBag::teaBrewingFromBlob(const QString& beanBaseData)
{
    TeaBrewingData data;
    if (beanBaseData.isEmpty())
        return data;
    const QJsonDocument doc = QJsonDocument::fromJson(beanBaseData.toUtf8());
    if (!doc.isObject())
        return data;
    const QJsonObject obj = doc.object();
    // The numbers may arrive string-typed: the extraction pipeline normalizes
    // every value to a string on its way through the form fields, so a blob
    // merged from "Get info from page" holds "100", not 100.
    const auto num = [&obj](const QString& key) {
        const QJsonValue v = obj.value(key);
        return v.isString() ? v.toString().toDouble() : v.toDouble();
    };
    data.teaType = obj.value(QStringLiteral("teaType")).toString().trimmed().toLower();
    data.brewTempC = num(QStringLiteral("brewTempC"));
    data.leafGramsPer100Ml = num(QStringLiteral("leafGramsPer100Ml"));
    data.steepTime = obj.value(QStringLiteral("steepTime")).toString();
    return data;
}

// static
const QStringList& CoffeeBag::storageHintValues()
{
    static const QStringList values = [] {
        QStringList v;
        for (const auto& o : kStorageHintOptions)
            if (*o.value)
                v << QString::fromLatin1(o.value);
        return v;
    }();
    return values;
}

// static
bool CoffeeBag::isValidStorageHint(const QString& hint)
{
    return hint.isEmpty() || storageHintValues().contains(hint);
}

// The map projections are implemented in the QtSql-free core helper so the
// same rules are available to the Wasm facade.
int CoffeeBag::daysSince(const QString& iso, const QDate& today)
{
    return CoffeeBagFields::daysSince(iso, today);
}

QVariantList CoffeeBag::lifecycleParts(const QVariantMap& bag, const QDate& today)
{
    return CoffeeBagFields::lifecycleParts(bag, today);
}

QVariantMap CoffeeBag::restockTemplate(QVariantMap bag, const QDate& today)
{
    return CoffeeBagFields::restockTemplate(std::move(bag), today);
}

QVariantMap CoffeeBag::editChanges(const QVariantMap& opened, const QVariantMap& current,
                                   bool replaceBlob)
{
    return CoffeeBagFields::editChanges(opened, current, replaceBlob);
}

// static
QString CoffeeBag::openedDateForShot(const QString& roastDate, const QString& frozenDate,
                                     const QString& defrostDate, const QString& openedDate,
                                     const QDate& today)
{
    if (!frozenDate.isEmpty() && defrostDate.isEmpty())
        return QString();
    const QDate roast = QDate::fromString(roastDate.left(10), QStringLiteral("yyyy-MM-dd"));
    if (roast.isValid() && roast > today)
        return QString();
    // ISO dates order as strings, and "" sorts before any date. A thaw on the
    // freeze day is the portion that stayed out when part of an opened bag was
    // frozen: it keeps its opened date.
    if (!openedDate.isEmpty() && (openedDate >= defrostDate || defrostDate == frozenDate))
        return QString();
    return today.toString(Qt::ISODate);
}

// static
QString CoffeeBag::lifecycleFieldError(const QVariantMap& fields, const QDate& today)
{
    // Roast dates still arrive in legacy free-text forms (old shots, the DYE
    // write-through), so only the storage dates are held to the format.
    struct DateField { const char* key; const char* label; bool strictFormat; };
    static const DateField kDates[] = {
        {"roastDate", "Roast date", false},
        {"frozenDate", "Frozen date", true},
        {"defrostDate", "Thaw date", true},
        {"openedDate", "Opened date", true},
    };
    for (const auto& [key, label, strictFormat] : kDates) {
        const QString value = fields.value(QString::fromLatin1(key)).toString();
        if (value.isEmpty())
            continue;
        const QDate date = QDate::fromString(value, QStringLiteral("yyyy-MM-dd"));
        if (!date.isValid()) {
            if (!strictFormat)
                continue;
            return QStringLiteral("%1 %2 is not a YYYY-MM-DD date").arg(QString::fromLatin1(label), value);
        }
        if (date > today)
            return QStringLiteral("%1 %2 is in the future").arg(QString::fromLatin1(label), value);
    }
    const QString hint = fields.value(QStringLiteral("storageHint")).toString();
    if (!isValidStorageHint(hint))
        return QStringLiteral("storageHint must be one of %1 (or '' to clear); there is no 'frozen' "
                              "value — set frozenDate instead").arg(storageHintValues().join(QStringLiteral(", ")));
    return QString();
}

// static
const QStringList& CoffeeBag::teaOnlyKeys()
{
    static const QStringList keys = {
        QStringLiteral("teaType"), QStringLiteral("garden"), QStringLiteral("cultivar"),
        QStringLiteral("flush"), QStringLiteral("brewTempC"),
        QStringLiteral("leafGramsPer100Ml"), QStringLiteral("steepTime")};
    return keys;
}

// static
const QStringList& CoffeeBag::coffeeOnlyKeys()
{
    static const QStringList keys = {QStringLiteral("roastLevel")};
    return keys;
}

// static
QString CoffeeBag::kindFieldError(const QVariantMap& stored, const QVariantMap& changes)
{
    const QString kind = (changes.contains(QStringLiteral("kind")) ? changes : stored)
                             .value(QStringLiteral("kind")).toString();
    if (kind != QLatin1String("tea"))
        return {};
    QStringList offending;
    for (const QString& key : coffeeOnlyKeys()) {
        const QString v = changes.value(key).toString().trimmed();
        if (!v.isEmpty() && v != QLatin1String("0"))
            offending << key;
    }
    return offending.isEmpty() ? QString()
        : QStringLiteral("%1 do not apply to tea bags").arg(offending.join(QStringLiteral(", ")));
}

// static
QString CoffeeBag::writeError(const QVariantMap& stored, const QVariantMap& changes, const QDate& today)
{
    for (const QString& key : CoffeeBagFields::legacyDialKeys()) {
        const QString value = changes.value(key).toString().trimmed();
        const bool clear = value.isEmpty()
            || (key != QLatin1String("grinderSetting") && value == QLatin1String("0"))
            || (key == QLatin1String("equipmentId") && value == QLatin1String("-1"));
        if (!clear)
            return QStringLiteral("%1 is no longer stored on bags").arg(key);
    }
    if (const QString err = kindFieldError(stored, changes); !err.isEmpty())
        return err;
    const QString fieldError = lifecycleFieldError(changes, today);
    return fieldError.isEmpty() ? lifecycleOrderError(stored, changes) : fieldError;
}

// static
QString CoffeeBag::lifecycleOrderError(const QVariantMap& stored, const QVariantMap& changes)
{
    struct Pair { const char* earlier; const char* later; const char* message; };
    static const Pair kPairs[] = {
        {"roastDate", "frozenDate", "Frozen date is before the roast date"},
        {"frozenDate", "defrostDate", "Thaw date is before the frozen date"},
        {"roastDate", "openedDate", "Opened date is before the roast date"},
    };
    auto dateOf = [&](const char* key) {
        const QString k = QString::fromLatin1(key);
        const QString v = (changes.contains(k) ? changes : stored).value(k).toString();
        return QDate::fromString(v.left(10), QStringLiteral("yyyy-MM-dd"));
    };
    for (const Pair& p : kPairs) {
        if (!changes.contains(QString::fromLatin1(p.earlier)) && !changes.contains(QString::fromLatin1(p.later)))
            continue;
        const QDate earlier = dateOf(p.earlier), later = dateOf(p.later);
        if (earlier.isValid() && later.isValid() && later < earlier)
            return QString::fromLatin1(p.message);
    }
    return QString();
}

QStringList InventoryBag::cardActions(bool finished) const
{
    const bool linked = !bag.beanBaseId.isEmpty();
    QStringList actions{QStringLiteral("restock")};
    if (finished)
        actions << QStringLiteral("restore");
    // Bean Base has no tea, so there is nothing to find for a tea bag.
    if (!finished && !linked && !bag.isTea())
        actions << QStringLiteral("findInBeanBase");
    if (!finished && shotCount > 0)
        actions << QStringLiteral("bagFinished");
    actions << QStringLiteral("edit");
    if (linked)
        actions << QStringLiteral("info");
    if (!finished)
        actions << (bag.frozenDate.isEmpty() ? QStringLiteral("freeze") : QStringLiteral("thaw"));
    // No shots: a mistaken creation, removable outright, finished or not.
    if (shotCount == 0)
        actions << QStringLiteral("delete");
    return actions;
}

QVariantMap InventoryBag::toVariantMap(bool finished, const QDate& today) const
{
    QVariantMap map = bag.toVariantMap();
    map.insert(QStringLiteral("shotCount"), shotCount);
    map.insert(QStringLiteral("actions"), cardActions(finished));
    map.insert(QStringLiteral("lifecycleParts"), CoffeeBag::lifecycleParts(map, today));
    return map;
}

CoffeeBagStorage::CoffeeBagStorage(QObject* parent)
    : QObject(parent)
{
}

CoffeeBagStorage::~CoffeeBagStorage()
{
    *m_destroyed = true;
    // Stop the worker before members vanish. reset() runs ~SerialDbWorker, which
    // quit()s (discarding queued-but-unstarted tasks) and wait()s for the single
    // in-flight task to finish its DB work — all while `this` is still alive. The
    // m_destroyed flag, set just above, suppresses that task's result callback so
    // it can't touch a half-destroyed object.
    m_dbWorker.reset();
}

void CoffeeBagStorage::initialize(const QString& dbPath)
{
    m_dbPath = dbPath;
}

bool CoffeeBagStorage::isDbWorkIdle() const
{
    return !m_dbWorker || m_dbWorker->isIdle();
}

void CoffeeBagStorage::runAsync(const QString& connPrefix,
                                std::function<void(QSqlDatabase&)> work,
                                std::function<void(bool dbOpened)> done)
{
    if (m_dbPath.isEmpty()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "not initialized, dropping" << connPrefix;
        return;
    }
    if (!m_dbWorker)
        m_dbWorker = std::make_unique<SerialDbWorker>(QStringLiteral("CoffeeBagStorageWorker"));
    m_dbWorker->run(m_dbPath, connPrefix, std::move(work), std::move(done), this, m_destroyed);
}

void CoffeeBagStorage::requestFinishedBagCountWithCompletion(QObject* context,
                                                              BagCountCompletion completion)
{
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (completion && contextGuard)
            completion(false, 0, QStringLiteral("databaseUnavailable"));
        return;
    }
    auto count = std::make_shared<qint64>(-1);
    auto error = std::make_shared<QString>();
    runAsync("bags_finished_count",
        [count, error](QSqlDatabase& db) {
            QSqlQuery query(db);
            if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM coffee_bags WHERE in_inventory = 0")) || !query.next()) {
                *error = query.lastError().text();
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "finished-bag count failed:" << *error;
                return;
            }
            *count = query.value(0).toLongLong();
        },
        [count, error, contextGuard, completion](bool dbOpened) {
            const bool success = dbOpened && error->isEmpty() && *count >= 0
                && *count <= std::numeric_limits<int>::max();
            if (completion && contextGuard)
                completion(success, success ? static_cast<int>(*count) : 0,
                           success ? QString() : (dbOpened ? QStringLiteral("queryFailed")
                                                          : QStringLiteral("databaseUnavailable")));
        });
}

void CoffeeBagStorage::requestInventoryWithCompletion(QObject* context,
                                                        InventoryCompletion completion,
                                                        bool finished)
{
    // runAsync silently drops the job when storage was never initialized, and a
    // view gated on "have we loaded yet" would wait forever — the same guard
    // the create and update requests carry, for the same reason.
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (completion && contextGuard)
            completion(false, {}, QStringLiteral("Bag database is not initialized"));
        return;
    }
    auto bags = std::make_shared<QVariantList>();
    auto error = std::make_shared<QString>();
    runAsync(finished ? "bags_finished" : "bags_inv",
        [bags, error, finished](QSqlDatabase& db) {
            const QVector<InventoryBag> inventory = loadInventoryStatic(db, finished, error.get());
            const QDate today = QDate::currentDate();
            for (const InventoryBag& entry : inventory)
                bags->append(entry.toVariantMap(finished, today));
        },
        // A database that would not open or a query that failed is not an
        // empty shelf: the view keeps its list and says the read failed,
        // rather than telling the user they have no bags.
        [bags, error, contextGuard, completion](bool dbOpened) {
            if (!completion || !contextGuard)
                return;
            if (!dbOpened || !error->isEmpty())
                completion(false, {}, !dbOpened ? QStringLiteral("Could not open bag database") : *error);
            else
                completion(true, *bags, QString());
        });
}

void CoffeeBagStorage::requestBag(qint64 bagId)
{
    requestBagWithCompletion(bagId, this, [this](qint64 id, bool success,
                                                 const QVariantMap& bag, const QString& reason) {
        if (success)
            emit bagReady(id, bag);
        else if (reason == QLatin1String("notFound"))
            emit bagReady(id, {});
        else
            emit bagReadFailed(id);
    });
}

void CoffeeBagStorage::requestBagWithCompletion(qint64 bagId, QObject* context,
                                                 BagReadCompletion completion)
{
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (contextGuard && completion)
            completion(bagId, false, {}, QStringLiteral("databaseUnavailable"));
        return;
    }
    auto result = std::make_shared<QVariantMap>();
    auto error = std::make_shared<QString>();
    runAsync("bags_get",
        [bagId, result, error](QSqlDatabase& db) {
            const CoffeeBag bag = loadBagStatic(db, bagId, error.get());
            if (bag.isValid())
                *result = bag.toVariantMap();
        },
        // An empty bagReady means the row is gone, and SettingsDye clears the
        // user's selection on it, so a database that would not open or a query
        // that failed (a column missing after a botched migration) is reported
        // as a failure instead.
        [bagId, result, error, contextGuard, completion](bool dbOpened) {
            if (!dbOpened || !error->isEmpty()) {
                if (!dbOpened)
                    DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "unreadable: database would not open";
                if (contextGuard && completion)
                    completion(bagId, false, {}, !dbOpened ? QStringLiteral("Could not open bag database") : *error);
                return;
            }
            if (contextGuard && completion)
                completion(bagId, !result->isEmpty(), *result,
                           result->isEmpty() ? QStringLiteral("notFound") : QString());
        });
}

void CoffeeBagStorage::requestCreateBagWithCompletion(const QVariantMap& bagMap, QObject* context,
                                                       BagCreateCompletion completion)
{
    QPointer<QObject> contextGuard(context);
    // runAsync silently drops the job when uninitialized, and the caller would
    // wait forever for its completion.
    if (m_dbPath.isEmpty()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag create on uninitialized storage";
        if (completion && contextGuard)
            completion(-1, false, {}, QStringLiteral("Bag database is not initialized"));
        return;
    }
    auto newId = std::make_shared<qint64>(-1);
    auto created = std::make_shared<QVariantMap>();
    auto failure = std::make_shared<QString>();
    auto reused = std::make_shared<bool>(false);
    auto applied = std::make_shared<QVariantMap>();
    runAsync("bags_create",
        [bagMap, newId, created, failure, reused, applied](QSqlDatabase& db) {
            const QString fieldError = CoffeeBag::writeError({}, bagMap, QDate::currentDate());
            if (!fieldError.isEmpty()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "create refused:" << fieldError;
                *failure = fieldError;
                return;
            }
            DbWriteTxn txn = DbWriteTxn::begin(db, "bag create");
            if (!txn.ok())
                return;
            const qint64 id = createOrReuseBagStatic(db, bagMap, reused.get(), failure.get(), applied.get());
            if (id <= 0)
                return;
            QString readError;
            const CoffeeBag stored = loadBagStatic(db, id, &readError);
            if (!readError.isEmpty() || !stored.isValid()) {
                *failure = QStringLiteral("bagUnreadable");
                *reused = false;
                return;
            }
            QVariantMap row = stored.toVariantMap();
            if (!txn.commit()) {
                *reused = false;
                return;
            }
            *newId = id;
            *created = row;
            if (*reused)
                created->insert(QStringLiteral("reused"), true);
        },
        // Write: emit regardless — *newId is -1 on failure, a terminal status.
        [this, newId, created, failure, reused, applied, contextGuard, completion](bool dbOpened) {
            // A reused bag was updated, and its listeners hear it as an update
            // (active-bag cache, Visualizer push, wake-on-restock).
            if (*newId > 0 && *reused) {
                DIAG_INFO(BEANBASE, "CoffeeBagStorage") << "bag" << *newId
                    << "reused for a new bag of the same roast";
                finishBagUpdate(*newId, *applied, true, QString(), *created, false);
            } else if (*newId > 0) {
                emit bagsChanged();
                emit bagCreatedCommitted(*newId, *created);
            }
            if (completion && contextGuard) {
                const bool success = dbOpened && *newId > 0;
                completion(*newId, success, *created,
                           success ? QString() : failure->isEmpty() ? QStringLiteral("createFailed") : *failure);
            }
        });
}

void CoffeeBagStorage::requestUpdateBag(qint64 bagId, const QVariantMap& fields)
{
    updateBag(bagId, fields, nullptr, {}, true);
}

void CoffeeBagStorage::requestUpdateBagWithCompletion(qint64 bagId, const QVariantMap& fields, QObject* context,
                                                       BagUpdateCompletion completion,
                                                       const QVariantMap& expectedEditable)
{
    updateBag(bagId, fields, context, std::move(completion), false,
              std::nullopt, std::nullopt, expectedEditable);
}

void CoffeeBagStorage::requestUpdateBeanBaseDataIfCurrent(
    qint64 bagId, const QString& expectedBeanBaseId, const QString& expectedRawBlob,
    const QString& replacementRawBlob,
    QObject* context, BagUpdateCompletion completion)
{
    updateBag(bagId, {{QStringLiteral("beanBaseData"), replacementRawBlob}},
              context, std::move(completion), false, expectedRawBlob, expectedBeanBaseId);
}

CoffeeBagStorage::LinkResult CoffeeBagStorage::resolveVisualizerBagStatic(
    QSqlDatabase& db, const QString& id, const QVariantMap& fields, qint64* linkedId)
{
    if (VisualizerSync::remoteId(id).isEmpty())
        return LinkResult::Conflict;
    std::optional<DbWriteTxn> txn;
    if (!fields.isEmpty()) {
        txn.emplace(DbWriteTxn::begin(db, "Visualizer bag import"));
        if (!txn->ok())
            return LinkResult::Failed;
    }
    QSqlQuery q(db);
    q.prepare("SELECT kind, id FROM coffee_bags WHERE visualizer_bag_id = ? LIMIT 2");
    q.addBindValue(id);
    if (!q.exec())
        return LinkResult::Failed;
    if (q.next()) {
        if (linkedId) *linkedId = q.value(1).toLongLong();
        if (q.value(0).toString() != QStringLiteral("coffee") || q.next())
            return LinkResult::Conflict;
        return q.lastError().isValid() ? LinkResult::Failed : LinkResult::Linked;
    }
    if (q.lastError().isValid())
        return LinkResult::Failed;
    if (fields.isEmpty())
        return LinkResult::Missing;

    const CoffeeBag bag = CoffeeBag::fromVariantMap(fields);
    if (bag.visualizerBagId != id || bag.coffeeName.isEmpty() || bag.roasterName.isEmpty()
        || !CoffeeBag::writeError({}, fields, QDate::currentDate()).isEmpty())
        return LinkResult::Conflict;
    // A manually created bag of this roast might already be waiting
    // for upload. Do not take over its link or create a duplicate.
    const qint64 match = findSameBeanBagStatic(db, bag, 0, false, SameBeanOrder::VisualizerCollision);
    if (match < 0)
        return LinkResult::Failed;
    if (match > 0)
        return LinkResult::Conflict;
    const qint64 inserted = insertBagStatic(db, bag);
    if (inserted <= 0 || !txn->commit())
        return LinkResult::Failed;
    if (linkedId) *linkedId = inserted;
    return LinkResult::Imported;
}

void CoffeeBagStorage::requestResolveVisualizerBag(const QString& id, const QVariantMap& fields,
                                                  std::function<void(LinkResult, qint64)> done)
{
    if (m_dbPath.isEmpty()) {
        done(LinkResult::Failed, 0);
        return;
    }
    auto result = std::make_shared<std::pair<LinkResult, qint64>>(LinkResult::Failed, 0);
    runAsync("bags_visualizer_import", [id, fields, result](QSqlDatabase& db) {
        result->first = resolveVisualizerBagStatic(db, id, fields, &result->second);
    }, [this, result, ownedDone = std::move(done)](bool) {
        if (result->first == LinkResult::Imported)
            emit bagsChanged(); // no local create signal, recipe relink or upload
        ownedDone(result->first, result->second);
    });
}

void CoffeeBagStorage::requestApplyVisualizerPull(qint64 bagId, const QString& expectedId,
                                                  std::function<VisualizerSync::BagPull(const QVariantMap&)> decide,
                                                  std::function<void(VisualizerSync::BagPull::Result)> done)
{
    using Result = VisualizerSync::BagPull::Result;
    if (m_dbPath.isEmpty()) {
        if (done) done(Result::Failed);
        return;
    }
    auto pull = std::make_shared<VisualizerSync::BagPull>();
    auto outcome = std::make_shared<QString>();  // empty = written (or nothing to write)
    auto refused = std::make_shared<QStringList>();
    // Decided on the bag worker against the row as it stands, so a local edit
    // queued before this job wins over a pull read from an older snapshot; the
    // field write and the seen merge commit together.
    runAsync("bags_vizpull",
        [bagId, expectedId, ownedDecide = std::move(decide), pull, outcome, refused](QSqlDatabase& db) {
            DbWriteTxn txn = DbWriteTxn::begin(db, "Visualizer bag pull");
            if (!txn.ok()) {
                *outcome = QStringLiteral("could not take the write lock");
                return;
            }
            // Validate uniqueness under the same lock as the write, including
            // archive-only pulls and links changed while the GET was in flight.
            qint64 linkedId = 0;
            const auto link = resolveVisualizerBagStatic(db, expectedId, {}, &linkedId);
            if (link != LinkResult::Linked || linkedId != bagId) {
                pull->result = link == LinkResult::Failed ? Result::Failed : Result::Conflict;
                return;
            }
            QString readError;
            const CoffeeBag bag = loadBagStatic(db, bagId, &readError);
            if (!readError.isEmpty()) {
                *outcome = QStringLiteral("bag unreadable");
                return;
            }
            if (!bag.isValid()) {
                pull->result = Result::Conflict;
                return;
            }
            *pull = ownedDecide(bag.toVariantMap());
            if (pull->result != Result::Applied)
                return;
            // A value this bag can't hold is skipped but stays seen, so one bad
            // field can't block every later pull. Each date must be valid on its
            // own; the dates that remain are ordered as a set, since a pull can
            // move roast and freeze together.
            const QDate today = QDate::currentDate();
            for (const QString& key : pull->fields.keys()) {
                const QString err = CoffeeBag::lifecycleFieldError({{key, pull->fields.value(key)}}, today);
                if (!err.isEmpty()) {
                    pull->fields.remove(key);
                    *refused << err;
                }
            }
            const QString orderError = CoffeeBag::lifecycleOrderError(bag.toVariantMap(), pull->fields);
            if (!orderError.isEmpty()) {
                for (const char* key : {"roastDate", "frozenDate", "defrostDate", "openedDate"})
                    pull->fields.remove(QString::fromLatin1(key));
                *refused << orderError;
            }
            if (pull->isEmpty())
                return;
            if (!pull->fields.isEmpty() && !updateBagFieldsInTransaction(db, bagId, pull->fields, nullptr, true))
                *outcome = QStringLiteral("field write failed");
            else if (!mergeVisualizerSeenStatic(db, bagId, pull->seen))
                *outcome = QStringLiteral("seen-state write failed");
            else if (!txn.commit())
                *outcome = QStringLiteral("commit failed: %1").arg(txn.commitError());
        },
        [this, bagId, pull, outcome, refused, ownedDone = std::move(done)](bool dbOpened) {
            const bool renamed = pull->fields.contains(QStringLiteral("coffeeName"))
                              || pull->fields.contains(QStringLiteral("roasterName"));
            if (ownedDone)
                ownedDone(!dbOpened || !outcome->isEmpty() ? Result::Failed
                          : renamed ? Result::Renamed : pull->result);
            if (!refused->isEmpty())
                DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId
                    << "pull from Visualizer skipped:" << refused->join(QStringLiteral("; "));
            if (!dbOpened) {
                DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId
                    << "pull from Visualizer not applied: database would not open - the next pull retries";
                return;
            }
            if (!outcome->isEmpty()) {
                DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId
                    << "pull from Visualizer not applied:" << *outcome << "- the next pull retries";
                return;
            }
            if (pull->fields.isEmpty())
                return;  // only bookkeeping (seen values) changed
            QString what = pull->fields.keys().join(QStringLiteral(", "));
            if (pull->fields.contains(QStringLiteral("inInventory")))
                what = pull->fields.value(QStringLiteral("inInventory")).toBool()
                    ? QStringLiteral("restored on Visualizer - back in inventory")
                    : QStringLiteral("archived on Visualizer - marked finished");
            if (!renamed) // bulk renames are counted in the sync summary
                DIAG_INFO(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId << "updated from Visualizer:" << what;
            emit bagsChanged();
            emit bagPulledFromVisualizer(bagId);
            emitInventoryLifecycle(bagId, pull->fields);
        });
}

bool CoffeeBagStorage::mergeVisualizerSeenStatic(QSqlDatabase& db, qint64 bagId, const QVariantMap& seen)
{
    if (seen.isEmpty())
        return true;
    // A stored value json_set cannot parse would fail every merge forever:
    // start that bag's record afresh instead (its fields read as never seen).
    QSqlQuery repair(db);
    if (!repair.exec(QStringLiteral("UPDATE coffee_bags SET visualizer_seen = NULL WHERE id = %1 "
                                    "AND visualizer_seen IS NOT NULL AND json_valid(visualizer_seen) = 0").arg(bagId)))
        DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId << "seen-state check failed:" << repair.lastError().text();
    // One statement, so a push recording what it sent and a pull recording what
    // it read cannot lose each other's keys (json_set: SQLite JSON1, built in
    // since 3.38).
    QStringList args;
    for (qsizetype i = 0; i < seen.size(); ++i)
        args << QStringLiteral("?, ?");
    QSqlQuery q(db);
    if (!q.prepare(QStringLiteral("UPDATE coffee_bags SET visualizer_seen = "
                                  "json_set(IFNULL(visualizer_seen, '{}'), %1) WHERE id = ?")
                       .arg(args.join(QStringLiteral(", "))))) {
        DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId << "seen-state write failed:" << q.lastError().text();
        return false;
    }
    for (auto it = seen.cbegin(); it != seen.cend(); ++it) {
        q.addBindValue(QStringLiteral("$.\"%1\"").arg(it.key()));
        q.addBindValue(it.value().toString());
    }
    q.addBindValue(bagId);
    if (!q.exec()) {
        DIAG_WARN(VISUALIZER, "CoffeeBagStorage") << "bag" << bagId << "seen-state write failed:" << q.lastError().text();
        return false;
    }
    return true;
}

void CoffeeBagStorage::updateBag(qint64 bagId, const QVariantMap& fields,
                                 QObject* context, BagUpdateCompletion completion,
                                 bool emitLegacySignals,
                                 std::optional<QString> expectedBeanBaseData,
                                 std::optional<QString> expectedBeanBaseId,
                                 QVariantMap expectedEditable)
{
    QPointer<QObject> contextGuard(context);
    // Guarantee a terminal bagUpdated even when uninitialized: runAsync drops
    // the job (no done callback) if m_dbPath is empty, and callers like the MCP
    // bag_update tool arm a one-shot bagUpdated to send their response — without
    // this they would hang forever. (A *destroyed shutdown race still drops the
    // callback, but the app is exiting, so an abandoned response is acceptable.)
    if (m_dbPath.isEmpty()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "requestUpdateBag on uninitialized storage, bag" << bagId;
        emit bagUpdateFinished(bagId, false);
        if (emitLegacySignals) {
            emit bagUpdated(bagId, false, QString());
            emit errorOccurred(QStringLiteral("Couldn't save your bean changes — please try again."));
        }
        if (completion && contextGuard)
            completion(bagId, false, QString(), QStringLiteral("databaseUnavailable"));
        return;
    }
    auto success = std::make_shared<bool>(false);
    auto refusal = std::make_shared<QString>();
    auto committedBag = std::make_shared<QVariantMap>();
    runAsync("bags_update",
        [bagId, fields, success, refusal, committedBag,
         expectedBeanBaseData, expectedBeanBaseId, expectedEditable](QSqlDatabase& db) {
            DbWriteTxn txn = DbWriteTxn::begin(db, expectedBeanBaseData ? "Bean Base link update" : "bag update");
            if (!txn.ok()) {
                *refusal = QStringLiteral("writeLockFailed");
                return;
            }
            if (expectedBeanBaseData || !expectedEditable.isEmpty()) {
                QString readError;
                const CoffeeBag current = loadBagStatic(db, bagId, &readError);
                if (!readError.isEmpty()) {
                    *refusal = QStringLiteral("bagUnreadable");
                    return;
                }
                if (!current.isValid()) {
                    *refusal = QStringLiteral("notFound");
                    return;
                }
                if (expectedBeanBaseData && current.beanBaseData != *expectedBeanBaseData) {
                    *refusal = QStringLiteral("staleData");
                    return;
                }
                if (expectedBeanBaseId && current.beanBaseId != *expectedBeanBaseId) {
                    *refusal = QStringLiteral("staleData");
                    return;
                }
                if (!expectedEditable.isEmpty()) {
                    const QVariantMap currentFields = current.toVariantMap();
                    for (auto it = expectedEditable.cbegin(); it != expectedEditable.cend(); ++it) {
                        if (!currentFields.contains(it.key()) || currentFields.value(it.key()) != it.value()) {
                            *refusal = QStringLiteral("staleData");
                            return;
                        }
                    }
                }
            }
            *success = updateBagFieldsInTransaction(db, bagId, fields, refusal.get());
            if (!*success)
                return;
            // Captured inside the transaction so a failed read rolls back
            // instead of reporting success with stale UI.
            QString readError;
            const CoffeeBag updated = loadBagStatic(db, bagId, &readError);
            if (!readError.isEmpty() || !updated.isValid()) {
                *success = false;
                *refusal = QStringLiteral("bagUnreadable");
                return;
            }
            *committedBag = updated.toVariantMap();
            if (!txn.commit()) {
                *success = false;
                *refusal = QStringLiteral("commitFailed");
            }
        },
        // Write: emit regardless — *success is false on open failure, the
        // terminal status callers (e.g. the MCP bag_update tool) wait on.
        [this, bagId, fields, success, refusal, committedBag, contextGuard, completion,
         emitLegacySignals](bool dbOpened) {
            finishBagUpdate(bagId, fields, *success, *refusal, *committedBag, emitLegacySignals);
            if (completion && contextGuard) {
                const QString reason = !dbOpened ? QStringLiteral("databaseUnavailable")
                    : *refusal == QLatin1String("staleData") ? QStringLiteral("staleData")
                    : *refusal == QLatin1String("notFound") ? QStringLiteral("notFound")
                    : refusal->isEmpty() ? (*success ? QString() : QStringLiteral("writeFailed"))
                                         : QStringLiteral("validationFailed");
                completion(bagId, *success, *refusal, reason);
            }
        });
}

void CoffeeBagStorage::finishBagUpdate(qint64 bagId, const QVariantMap& fields, bool success,
                                       const QString& refusal, const QVariantMap& committedBag,
                                       bool emitLegacySignals)
{
    if (success && !committedBag.isEmpty())
        emit bagUpdateCommitted(bagId, committedBag);
    emit bagUpdateFinished(bagId, success);
    if (emitLegacySignals)
        emit bagUpdated(bagId, success, refusal);
    if (!success) {
        // The dialog has already closed and bagsChanged() is not
        // emitted, so the card still shows the old value — without
        // this the user reads that as "I forgot to pick it", retries,
        // and fails again. Covers every surface: dialog save, the
        // card's Thaw quick action, the post-shot stamp, MCP and web writes.
        if (emitLegacySignals)
            emit errorOccurred(QStringLiteral("Couldn't save your bean changes — please try again."));
        return;
    }
    emit bagsChanged();
    if (touchesVisualizerFields(fields))
        emit bagVisualizerFieldsChanged(bagId);
    emitInventoryLifecycle(bagId, fields);
}

void CoffeeBagStorage::emitInventoryLifecycle(qint64 bagId, const QVariantMap& fields)
{
    // Inventory lifecycle events, whichever surface wrote them (the card's Bag
    // Finished button funnels through requestMarkEmpty; MCP, web updates and
    // Visualizer pulls land here too): exit → roll-on-finish, return →
    // wake-on-restock.
    if (fields.contains(QStringLiteral("inInventory"))) {
        if (fields.value(QStringLiteral("inInventory")).toBool())
            emit bagRestocked(bagId);
        else
            emit bagFinished(bagId);
    }
}

void CoffeeBagStorage::requestMarkEmpty(qint64 bagId)
{
    requestUpdateBag(bagId, {{"inInventory", false}});
}

void CoffeeBagStorage::requestMarkAiPageSearched(qint64 bagId)
{
    requestMarkAiPageSearchedImpl(bagId, nullptr, {});
}

void CoffeeBagStorage::requestMarkAiPageSearchedWithCompletion(qint64 bagId, QObject* context,
                                                               BagSimpleCompletion completion)
{
    requestMarkAiPageSearchedImpl(bagId, context, std::move(completion));
}

void CoffeeBagStorage::requestMarkAiPageSearchedImpl(qint64 bagId, QObject* context,
                                                       BagSimpleCompletion completion)
{
    // A one-key patch of the STORED blob, read-modify-write on the worker
    // thread. The caller (the bag editor) has a working copy that may carry
    // unsaved edits — a canonical pick or an unlink made while the AI search
    // was in flight — and persisting that copy would save them behind the
    // user's back, past a Cancel they are entitled to expect.
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (completion && contextGuard)
            completion(bagId, false, QStringLiteral("databaseUnavailable"));
        return;
    }
    auto failure = std::make_shared<QString>();
    auto changed = std::make_shared<bool>(false);
    runAsync("bags_ai_searched",
        [bagId, failure, changed](QSqlDatabase& db) {
            QSqlQuery read(db);
            read.prepare("SELECT beanbase_markers FROM coffee_bags WHERE id = :id");
            read.bindValue(":id", bagId);
            if (!read.exec() || !read.next()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "ai-search marker read failed:"
                           << read.lastError().text();
                *failure = QStringLiteral("readFailed");
                return;
            }
            QJsonObject obj = QJsonDocument::fromJson(read.value(0).toString().toUtf8()).object();
            if (obj.value(QStringLiteral("aiPageSearched")).toBool())
                return;
            obj[QStringLiteral("aiPageSearched")] = true;

            // A marker is not a bean value (bean-values): it lands on the bag.
            QSqlQuery write(db);
            write.prepare("UPDATE coffee_bags SET beanbase_markers = :markers, "
                          "updated_at = strftime('%s', 'now') WHERE id = :id");
            write.bindValue(":markers",
                            QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
            write.bindValue(":id", bagId);
            if (!write.exec()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "ai-search marker write failed:"
                           << write.lastError().text();
                *failure = QStringLiteral("writeFailed");
                return;
            }
            *changed = true;
        },
        [this, bagId, contextGuard, completion, failure, changed](bool dbOpened) {
            if (*changed)
                emit bagsChanged();
            if (completion && contextGuard) {
                const bool success = dbOpened && failure->isEmpty();
                completion(bagId, success,
                           success ? QString() : (!dbOpened ? QStringLiteral("databaseUnavailable") : *failure));
            }
        });
}

// static
qint64 CoffeeBagStorage::successorBagStatic(QSqlDatabase& db, qint64 finishedBagId)
{
    const CoffeeBag finished = loadBagStatic(db, finishedBagId);
    if (!finished.isValid())
        return -1;
    // Newest = most recently added (id DESC), so a roll lands on the freshest
    // bag, not the most recently touched one.
    return findSameBeanBagStatic(db, finished, finishedBagId, /*openOnly*/ true,
                                 SameBeanOrder::NewestFirst);
}

int CoffeeBagStorage::sameBeanMatch(const CoffeeBag& a, const CoffeeBag& b)
{
    if (a.kind != b.kind)
        return 0;
    if (!a.beanBaseId.isEmpty() && !b.beanBaseId.isEmpty())
        return a.beanBaseId == b.beanBaseId ? 2 : 0;
    const auto norm = [](const QString& s) { return s.trimmed().toCaseFolded(); };
    const QString roaster = norm(a.roasterName);
    const QString coffee = norm(a.coffeeName);
    if (roaster.isEmpty() && coffee.isEmpty())
        return 0;
    return roaster == norm(b.roasterName) && coffee == norm(b.coffeeName) ? 1 : 0;
}

qint64 CoffeeBagStorage::findSameBeanBagStatic(QSqlDatabase& db, const CoffeeBag& probe, qint64 excludeId,
                                                bool openOnly, SameBeanOrder order,
                                                const std::optional<QString>& roastDate)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT b.id, v.beanbase_id, v.roaster_name, v.coffee_name, b.kind, b.in_inventory, "
                                 "COALESCE(b.last_used, 0), v.roast_date") + kBagFrom
                  + QStringLiteral("WHERE b.id <> :self")
                  + (openOnly ? QStringLiteral(" AND b.in_inventory = 1") : QString()));
    query.bindValue(":self", excludeId);
    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "same-bean query failed:" << query.lastError().text();
        return -1;
    }
    const QString wantedRoast = roastDate ? RoastDate::dayKey(*roastDate) : QString();
    struct Candidate { qint64 id; int match; bool open; qint64 lastUsed; };
    QVector<Candidate> matches;
    while (query.next()) {
        CoffeeBag bag;
        bag.beanBaseId = query.value(1).toString();
        bag.roasterName = query.value(2).toString();
        bag.coffeeName = query.value(3).toString();
        bag.kind = query.value(4).toString();
        if (order == SameBeanOrder::VisualizerCollision) {
            if (probe.kind == bag.kind && VisualizerSync::sameVisualizerBag(
                    probe.roasterName, probe.coffeeName, probe.roastDate,
                    bag.roasterName, bag.coffeeName, query.value(7).toString()))
                return query.value(0).toLongLong();
            continue;
        }
        const int match = sameBeanMatch(probe, bag);
        if (match > 0 && (!roastDate || RoastDate::dayKey(query.value(7).toString()) == wantedRoast))
            matches.append({query.value(0).toLongLong(), match, query.value(5).toBool(),
                            query.value(6).toLongLong()});
    }
    if (query.lastError().isValid()) {  // next() ends on an error as at the last row
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "same-bean scan failed:" << query.lastError().text();
        return -1;
    }
    if (matches.isEmpty())
        return 0;
    std::sort(matches.begin(), matches.end(), [order](const Candidate& x, const Candidate& y) {
        if (x.match != y.match)
            return x.match > y.match;
        if (order == SameBeanOrder::OpenThenRecent) {
            if (x.open != y.open)
                return x.open;
            if (x.lastUsed != y.lastUsed)
                return x.lastUsed > y.lastUsed;
        }
        return x.id > y.id;
    });
    return matches.first().id;
}

bool CoffeeBagStorage::hasBeanIdentity(const CoffeeBag& bean)
{
    return !bean.roasterName.trimmed().isEmpty() || !bean.coffeeName.trimmed().isEmpty()
        || !bean.beanBaseId.trimmed().isEmpty();
}

qint64 CoffeeBagStorage::currentValuesIdStatic(QSqlDatabase& db, qint64 bagId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT current_values_id FROM coffee_bags WHERE id = ?"));
    q.addBindValue(bagId);
    if (!q.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "current values unreadable:" << q.lastError().text();
        return -1;
    }
    return q.next() ? q.value(0).toLongLong() : 0;
}

qint64 CoffeeBagStorage::valuesRowForStatic(QSqlDatabase& db, qint64 bagId, const CoffeeBag& values,
                                            const QString& beanNotes)
{
    QString markers;
    CoffeeBag stored = values;
    splitMarkers(values.beanBaseData, &stored.beanBaseData, &markers);
    const auto rows = loadValuesRows(db, bagId, nullptr);
    if (!rows)
        return -1;
    for (const ValuesRow& row : *rows) {
        if (sameValues(row.values, row.beanNotes, stored, beanNotes, /*asRecorded*/ true))
            return row.id;
    }
    return insertValuesRow(db, bagId, stored, beanNotes);
}

qint64 CoffeeBagStorage::placeBeanStatic(QSqlDatabase& db, const CoffeeBag& bean, const QString& beanNotes,
                                         qint64 ownBagId)
{
    if (!hasBeanIdentity(bean))
        return 0;
    const QString roast = RoastDate::dayKey(bean.roastDate);
    qint64 bagId = 0;
    if (ownBagId > 0) {
        // Any row the bag ever held counts, not only its current one: a value
        // correction on a shot from before a rename stays in its bag.
        QString readError;
        const CoffeeBag own = loadBagStatic(db, ownBagId, &readError);
        if (!readError.isEmpty())
            return -1;
        if (own.isValid()) {
            const auto rows = loadValuesRows(db, ownBagId, nullptr);
            if (!rows)
                return -1;
            for (const ValuesRow& row : *rows) {
                CoffeeBag held = row.values;
                held.kind = own.kind;
                if (sameBeanMatch(held, bean) > 0 && RoastDate::dayKey(held.roastDate) == roast) {
                    bagId = ownBagId;
                    break;
                }
            }
        }
    }
    if (bagId == 0)
        bagId = findSameBeanBagStatic(db, bean, 0, /*openOnly*/ false, SameBeanOrder::OpenThenRecent, bean.roastDate);
    if (bagId < 0)
        return -1;
    if (bagId > 0)
        return valuesRowForStatic(db, bagId, bean, beanNotes);

    CoffeeBag created;
    created.kind = bean.kind;
    created.inInventory = false;
    for (const BagCol& c : kCols)
        if (isValueCol(c))
            c.set(created, c.get(bean));
    // The bag's current row may lose a conflicting Bean Base link
    // (insertBagStatic) and never carries bean notes; the shot links the row
    // holding exactly what it recorded.
    const qint64 createdId = insertBagStatic(db, created);
    if (createdId <= 0)
        return -1;
    return valuesRowForStatic(db, createdId, bean, beanNotes);
}

void CoffeeBagStorage::requestTouchLastUsed(qint64 bagId)
{
    requestTouchLastUsedImpl(bagId, nullptr, {});
}

void CoffeeBagStorage::requestTouchLastUsedWithCompletion(qint64 bagId, QObject* context,
                                                          BagSimpleCompletion completion)
{
    requestTouchLastUsedImpl(bagId, context, std::move(completion));
}

void CoffeeBagStorage::requestTouchLastUsedImpl(qint64 bagId, QObject* context,
                                                BagSimpleCompletion completion)
{
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (completion && contextGuard)
            completion(bagId, false, QStringLiteral("databaseUnavailable"));
        return;
    }
    auto success = std::make_shared<bool>(false);
    runAsync("bags_touch",
        [bagId, success](QSqlDatabase& db) {
            *success = touchLastUsedStatic(db, bagId);
        },
        [bagId, success, contextGuard, completion](bool dbOpened) {
            if (completion && contextGuard) {
                const bool ok = dbOpened && *success;
                completion(bagId, ok, ok ? QString() : !dbOpened
                    ? QStringLiteral("databaseUnavailable") : QStringLiteral("notFoundOrWriteFailed"));
            }
        });
}

void CoffeeBagStorage::requestDeleteBag(qint64 bagId)
{
    requestDeleteBagImpl(bagId, nullptr, {}, true);
}

void CoffeeBagStorage::requestDeleteBagWithCompletion(qint64 bagId, QObject* context,
                                                       BagDeleteCompletion completion)
{
    requestDeleteBagImpl(bagId, context, std::move(completion), false);
}

void CoffeeBagStorage::requestDeleteBagImpl(qint64 bagId, QObject* context,
                                             BagDeleteCompletion completion,
                                             bool emitLegacySignals)
{
    QPointer<QObject> contextGuard(context);
    if (m_dbPath.isEmpty()) {
        if (emitLegacySignals)
            emit bagDeleted(bagId, false);
        if (completion && contextGuard)
            completion(bagId, false, QStringLiteral("databaseUnavailable"));
        return;
    }
    auto success = std::make_shared<bool>(false);
    auto reason = std::make_shared<QString>();
    runAsync("bags_delete",
        [bagId, success, reason](QSqlDatabase& db) {
            // Recipes linked to the bag become bean-less with the delete.
            DbWriteTxn txn = DbWriteTxn::begin(db, "bag delete");
            if (!txn.ok()) {
                *reason = QStringLiteral("writeFailed");
                return;
            }
            // Bags with linked shots (through any of their bean_values rows)
            // are history — only Mark as Empty is allowed for them. Delete is
            // for mistaken creations, and takes the bag's rows with it.
            QSqlQuery countQuery(db);
            countQuery.prepare(QStringLiteral("SELECT COUNT(*) FROM shots s %1 WHERE %2 = :id")
                                   .arg(BagJoin::joins(), BagJoin::col(BagJoin::Field::BagId)));
            countQuery.bindValue(":id", bagId);
            if (!countQuery.exec() || !countQuery.next()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "delete pre-check failed:" << countQuery.lastError().text();
                *reason = QStringLiteral("readFailed");
                return;
            }
            if (countQuery.value(0).toInt() > 0) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "refusing to delete bag" << bagId << "with linked shots";
                *reason = QStringLiteral("hasShots");
                return;
            }
            QSqlQuery unlinkQuery(db);
            unlinkQuery.prepare("UPDATE recipes SET bag_id = NULL WHERE bag_id = :id");
            unlinkQuery.bindValue(":id", bagId);
            if (!unlinkQuery.exec()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "delete recipe unlink failed:" << unlinkQuery.lastError().text();
                *reason = QStringLiteral("writeFailed");
                return;
            }
            QSqlQuery valuesQuery(db);
            valuesQuery.prepare("DELETE FROM bean_values WHERE bag_id = :id");
            valuesQuery.bindValue(":id", bagId);
            if (!valuesQuery.exec()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "delete values failed:" << valuesQuery.lastError().text();
                *reason = QStringLiteral("writeFailed");
                return;
            }
            QSqlQuery deleteQuery(db);
            deleteQuery.prepare("DELETE FROM coffee_bags WHERE id = :id");
            deleteQuery.bindValue(":id", bagId);
            *success = deleteQuery.exec();
            if (!*success) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "delete failed:" << deleteQuery.lastError().text();
                *reason = QStringLiteral("writeFailed");
            } else if (deleteQuery.numRowsAffected() == 0) {
                *success = false;
                *reason = QStringLiteral("notFound");
            } else if (!txn.commit()) {
                DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "delete commit failed:" << txn.commitError();
                *success = false;
                *reason = QStringLiteral("writeFailed");
            }
        },
        // Write: emit regardless — *success is false on open failure, terminal.
        [this, bagId, success, reason, contextGuard, completion, emitLegacySignals](bool dbOpened) {
            if (emitLegacySignals)
                emit bagDeleted(bagId, *success);
            if (*success) {
                emit bagRemoved(bagId);
                emit bagsChanged();
            }
            if (completion && contextGuard) {
                const bool ok = dbOpened && *success;
                completion(bagId, ok, ok ? QString()
                    : !dbOpened ? QStringLiteral("databaseUnavailable")
                                : reason->isEmpty() ? QStringLiteral("deleteFailed") : *reason);
            }
        });
}

bool CoffeeBagStorage::ensureTableStatic(QSqlDatabase& db)
{
    QSqlQuery query(db);
    const bool ok = query.exec(R"(
        CREATE TABLE IF NOT EXISTS coffee_bags (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            roaster_name TEXT,
            coffee_name TEXT,
            roast_date TEXT,
            roast_level TEXT,
            kind TEXT NOT NULL DEFAULT 'coffee',
            beanbase_id TEXT,
            beanbase_json TEXT,
            frozen_date TEXT,
            defrost_date TEXT,
            storage_hint TEXT,
            opened_date TEXT,
            notes TEXT,
            start_weight_g REAL,
            in_inventory INTEGER NOT NULL DEFAULT 1,
            dose_weight_g REAL,
            yield_override_g REAL, -- dead: pre-34 absolute yields
            yield_value REAL,
            yield_mode TEXT,
            visualizer_bag_id TEXT,
            visualizer_roaster_id TEXT,
            visualizer_sync_pending INTEGER NOT NULL DEFAULT 0,
            visualizer_seen TEXT,
            last_used INTEGER,
            created_at INTEGER DEFAULT (strftime('%s', 'now')),
            updated_at INTEGER DEFAULT (strftime('%s', 'now'))
        )
    )");
    if (!ok) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "failed to create coffee_bags table:" << query.lastError().text();
        return false;
    }
    query.exec("CREATE INDEX IF NOT EXISTS idx_coffee_bags_inventory ON coffee_bags(in_inventory, last_used DESC)");
    return true;
}


QVariantMap CoffeeBagStorage::bagFieldsFromShotFields(const QVariantMap& shotFields)
{
    QVariantMap bag;
    for (const BagJoin::Column& j : BagJoin::columns()) {
        const auto it = shotFields.constFind(QLatin1String(j.key));
        if (it == shotFields.cend())
            continue;
        for (const BagCol& c : kCols) {
            if (qstrcmp(c.sql, j.values) == 0) {
                bag.insert(QLatin1String(c.key), *it);
                break;
            }
        }
    }
    return bag;
}

CoffeeBag CoffeeBagStorage::bagFromQueryRow(const QSqlQuery& query)
{
    // Positional, from the table bagSelectList() is built from; the markers
    // column follows the kCols columns.
    CoffeeBag bag;
    for (int i = 0; i < kColCount; ++i)
        kCols[i].read(bag, query.value(i));
    bag.beanBaseData = mergeMarkers(bag.beanBaseData, query.value(kColCount).toString());
    return bag;
}

qint64 CoffeeBagStorage::insertBagStatic(QSqlDatabase& db, const CoffeeBag& inBag, const QString& beanNotes)
{
    // A bag never enters the table claiming a record that names another coffee
    // — see dropConflictedCanonicalLink. Creation reaches this state in one
    // screen: pick a near-match in the Bean Base search (which fills the
    // roaster from the record), type your own roaster over it, save.
    CoffeeBag bag = inBag;
    BeanBaseBlob::CanonicalLink link{bag.beanBaseId, bag.beanBaseData};
    if (dropConflictedCanonicalLink({bag.roasterName, bag.coffeeName}, &link)) {
        bag.beanBaseId = link.id;
        bag.beanBaseData = link.blob;
    }
    QString markers;
    splitMarkers(bag.beanBaseData, &bag.beanBaseData, &markers);

    QStringList columns, placeholders;
    QVariantList binds;
    for (const BagCol& c : kCols) {
        if (!c.writable || isValueCol(c))
            continue;
        columns << QString::fromLatin1(c.sql);
        placeholders << QStringLiteral("?");
        binds << c.bind(bag);
    }
    columns << QStringLiteral("beanbase_markers");
    placeholders << QStringLiteral("?");
    binds << nullIfEmpty(markers);

    Savepoint savepoint(db, "bag_insert");
    if (!savepoint.open)
        return -1;
    QSqlQuery query(db);
    query.prepare(QString("INSERT INTO coffee_bags (%1) VALUES (%2)")
                      .arg(columns.join(QStringLiteral(", ")), placeholders.join(QStringLiteral(", "))));
    for (int i = 0; i < binds.size(); ++i)
        query.bindValue(i, binds.at(i));
    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "insert failed:" << query.lastError().text();
        return -1;
    }
    const qint64 bagId = query.lastInsertId().toLongLong();
    const qint64 valuesId = insertValuesRow(db, bagId, bag, beanNotes);
    if (valuesId <= 0 || !setCurrentValues(db, bagId, valuesId) || !savepoint.release())
        return -1;
    return bagId;
}

qint64 CoffeeBagStorage::createOrReuseBagStatic(QSqlDatabase& db, const QVariantMap& bagMap,
                                                bool* reused, QString* refusal, QVariantMap* applied)
{
    *reused = false;
    CoffeeBag bag = CoffeeBag::fromVariantMap(bagMap);
    bag.lastUsedEpoch = QDateTime::currentSecsSinceEpoch();
    // A link whose record names another coffee is dropped before the lookup, as
    // insertBagStatic would drop it: it must not match that coffee's bag by id.
    BeanBaseBlob::CanonicalLink link{bag.beanBaseId, bag.beanBaseData};
    if (dropConflictedCanonicalLink({bag.roasterName, bag.coffeeName}, &link)) {
        bag.beanBaseId = link.id;
        bag.beanBaseData = link.blob;
    }
    // A finished-bag request places a past shot's bean (MCP); it never edits a
    // bag the user has, so only an inventory request reuses.
    if (RoastDate::dayKey(bag.roastDate).isEmpty() || !hasBeanIdentity(bag) || !bag.inInventory)
        return insertBagStatic(db, bag);

    Savepoint savepoint(db, "bag_create_or_reuse");
    if (!savepoint.open)
        return -1;
    const qint64 match = findSameBeanBagStatic(db, bag, 0, false, SameBeanOrder::OpenThenRecent,
                                               bag.roastDate);
    if (match < 0)
        return -1;
    if (match == 0) {
        const qint64 id = insertBagStatic(db, bag);
        return id > 0 && savepoint.release() ? id : -1;
    }
    QString readError;
    const CoffeeBag stored = loadBagStatic(db, match, &readError);
    if (!readError.isEmpty() || !stored.isValid())
        return -1;
    // A reopened bag sorts with the bags just added (inventory orders by last_used).
    const QVariantMap fields = reuseFields(bagMap, stored);
    if ((!fields.isEmpty() && !updateBagFieldsInTransaction(db, match, fields, refusal))
        || !touchLastUsedStatic(db, match) || !savepoint.release())
        return -1;
    *reused = true;
    if (applied)
        *applied = fields;
    return match;
}

bool CoffeeBagStorage::touchLastUsedStatic(QSqlDatabase& db, qint64 bagId)
{
    QSqlQuery query(db);
    query.prepare("UPDATE coffee_bags SET last_used = :now, "
                  "updated_at = strftime('%s', 'now') WHERE id = :id");
    query.bindValue(":now", QDateTime::currentSecsSinceEpoch());
    query.bindValue(":id", bagId);
    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "touch last_used failed:" << query.lastError().text();
        return false;
    }
    return query.numRowsAffected() > 0;
}

CoffeeBag CoffeeBagStorage::loadBagStatic(QSqlDatabase& db, qint64 bagId, QString* readError)
{
    QSqlQuery query(db);
    // prepare() carries the real cause (a missing column); exec() after a
    // failed prepare reports only a parameter-count mismatch.
    bool ok = query.prepare(QStringLiteral("SELECT ") + bagSelectList() + kBagFrom + QStringLiteral("WHERE b.id = :id"));
    if (ok) {
        query.bindValue(":id", bagId);
        ok = query.exec();
    }
    if (!ok) {
        // Logged here so no caller can read a failed query as "not found"
        // silently; callers that act on not-found pass readError.
        const QString error = query.lastError().text();
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "unreadable:" << error;
        if (readError)
            *readError = error;
        return CoffeeBag();
    }
    if (!query.next())
        return CoffeeBag();
    return bagFromQueryRow(query);
}

QVector<InventoryBag> CoffeeBagStorage::loadInventoryStatic(QSqlDatabase& db, bool finished,
                                                         QString* readError)
{
    QVector<InventoryBag> bags;
    QSqlQuery query(db);
    // shot_count subquery feeds the card's single delete-vs-finished action:
    // a bag nothing references is a mistaken creation (trash); one with
    // shots is history ("Bag finished").
    if (!query.exec(QStringLiteral("SELECT %1, "
                                   "(SELECT COUNT(*) FROM shots s %3 WHERE %4 = b.id) AS shot_count "
                                   "%5 WHERE b.in_inventory = %2 "
                                   "ORDER BY b.last_used DESC, b.id DESC")
                        .arg(bagSelectList(), QString::number(finished ? 0 : 1), BagJoin::joins(),
                             BagJoin::col(BagJoin::Field::BagId), kBagFrom))) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << (finished ? "finished-bag" : "inventory")
                                                 << "query failed:" << query.lastError().text();
        if (readError)
            *readError = query.lastError().text();
        return bags;
    }
    // Read shot_count by its alias, not a hardcoded position, so it no longer
    // silently depends on the bag column count.
    const int shotCountCol = query.record().indexOf("shot_count");
    while (query.next()) {
        InventoryBag entry;
        entry.bag = bagFromQueryRow(query);
        if (shotCountCol >= 0)
            entry.shotCount = query.value(shotCountCol).toLongLong();
        bags.append(entry);
    }
    if (query.lastError().isValid()) {  // next() ends on an error as at the last row
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << (finished ? "finished-bag" : "inventory")
                                                 << "scan failed:" << query.lastError().text();
        if (readError)
            *readError = query.lastError().text();
        return {};
    }
    return bags;
}

bool CoffeeBagStorage::updateBagFieldsStatic(QSqlDatabase& db, qint64 bagId,
                                             const QVariantMap& fields, QString* refusal)
{
    DbWriteTxn txn = DbWriteTxn::begin(db, "bag update");
    if (!txn.ok())
        return false;
    return updateBagFieldsInTransaction(db, bagId, fields, refusal) && txn.commit();
}

bool CoffeeBagStorage::updateBagFieldsInTransaction(QSqlDatabase& db, qint64 bagId,
                                                    const QVariantMap& inFields, QString* refusal, bool fromVisualizer)
{
    QVariantMap fields = inFields;
    // freezeDate is a user freezing the bag now (card Freeze, MCP, a reused bag);
    // a plain frozenDate (Visualizer pull, review undo, the edit form) is written
    // as given. Freezing part of an open bag in use records a thaw on the same
    // day for the portion that stays out, which keeps its opened date
    // (openedDateForShot) while every rest age stays true to the freeze day.
    const bool userFreeze = fields.contains(QStringLiteral("freezeDate"));
    const QString freeze = fields.take(QStringLiteral("freezeDate")).toString();
    if (userFreeze)
        fields.insert(QStringLiteral("frozenDate"), freeze);
    // A thaw only means something on a frozen bag, so unfreezing clears it on
    // every surface (the app's freeze toggle always did).
    if (fields.contains(QStringLiteral("frozenDate")) && fields.value(QStringLiteral("frozenDate")).toString().isEmpty())
        fields.insert(QStringLiteral("defrostDate"), QString());
    // The stored row is read only when a check needs it: the kind for a
    // coffee-only field, the other dates for a date.
    static const QStringList kStoredKeys = QStringList{QStringLiteral("roastDate"), QStringLiteral("frozenDate"),
                                                       QStringLiteral("defrostDate"), QStringLiteral("openedDate")}
                                           + CoffeeBag::coffeeOnlyKeys();
    const bool needsStored = std::any_of(kStoredKeys.cbegin(), kStoredKeys.cend(),
                                         [&](const QString& k) { return fields.contains(k); });
    const CoffeeBag current = needsStored ? loadBagStatic(db, bagId) : CoffeeBag();
    if (userFreeze && !freeze.isEmpty() && !fields.contains(QStringLiteral("defrostDate")) && current.inInventory
        && current.frozenDate.isEmpty()
        && !fields.value(QStringLiteral("openedDate"), current.openedDate).toString().isEmpty())
        fields.insert(QStringLiteral("defrostDate"), freeze);
    const QString writeError = CoffeeBag::writeError(
        needsStored ? current.toVariantMap() : QVariantMap(), fields, QDate::currentDate());
    if (!writeError.isEmpty()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "update refused:" << writeError;
        if (refusal)
            *refusal = writeError;
        return false;
    }
    // Legacy keys that passed writeError are clears: drop them. A request of
    // only clears succeeds as a no-op when the bag exists.
    for (const QString& key : CoffeeBagFields::legacyDialKeys())
        fields.remove(key);
    if (fields.isEmpty() && !inFields.isEmpty()) {
        QSqlQuery exists(db);
        if (exists.prepare(QStringLiteral("SELECT 1 FROM coffee_bags WHERE id = ?"))) {
            exists.addBindValue(bagId);
            if (exists.exec())
                return exists.next();
        }
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "could not check bag" << bagId << "exists:"
                                                << exists.lastError().text();
        return false;
    }
    // beanBaseDataPatch: blob keys to set ("" or null removes), merged into the
    // STORED blob here, so an editor's untouched keys never overwrite values a
    // Visualizer pull wrote while it was open.
    if (fields.contains(QStringLiteral("beanBaseDataPatch"))) {
        const QVariantMap patch = fields.take(QStringLiteral("beanBaseDataPatch")).toMap();
        const CoffeeBag stored = loadBagStatic(db, bagId);
        if (!stored.isValid()) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "could not load bag" << bagId << "to patch its details";
            return false;
        }
        QJsonObject blob = QJsonDocument::fromJson(stored.beanBaseData.toUtf8()).object();
        for (auto it = patch.cbegin(); it != patch.cend(); ++it) {
            // Only null or an empty string is a clear: an object value (the
            // `canonical` snapshot) has an empty toString().
            const bool cleared = it.value().isNull()
                || (it.value().typeId() == QMetaType::QString && it.value().toString().isEmpty());
            if (cleared)
                blob.remove(it.key());
            else
                blob.insert(it.key(), QJsonValue::fromVariant(it.value()));
        }
        fields.insert(QStringLiteral("beanBaseData"), QString::fromUtf8(QJsonDocument(blob).toJson(QJsonDocument::Compact)));
    }
    // Renaming a linked bag's identity invalidates the link (see
    // dropConflictedCanonicalLink). The map is partial — a rename arrives as
    // roasterName alone — so the other half of the comparison comes from the
    // stored row.
    bool droppedLink = false;
    if (fields.contains(QStringLiteral("roasterName")) || fields.contains(QStringLiteral("coffeeName"))
        || fields.contains(QStringLiteral("beanBaseId")) || fields.contains(QStringLiteral("beanBaseData"))) {
        const CoffeeBag stored = loadBagStatic(db, bagId);
        if (!stored.isValid()) {
            // The guard cannot run without the stored half of the identity, and
            // failing silently here lets a borrowed link survive the very edit
            // that invalidates it.
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "could not load bag" << bagId
                       << "- canonical-link check skipped for this update";
        } else {
            const BeanBaseBlob::BagIdentity identity{
                fields.value(QStringLiteral("roasterName"), stored.roasterName).toString(),
                fields.value(QStringLiteral("coffeeName"),  stored.coffeeName).toString()};
            BeanBaseBlob::CanonicalLink link{
                fields.value(QStringLiteral("beanBaseId"),   stored.beanBaseId).toString(),
                fields.value(QStringLiteral("beanBaseData"), stored.beanBaseData).toString()};
            droppedLink = dropConflictedCanonicalLink(identity, &link);
            // Check the original canonical names first, including legacy blobs
            // where the working name is the only evidence of a conflict.
            if (fromVisualizer && (fields.contains("coffeeName") || fields.contains("roasterName"))
                && !link.blob.isEmpty()
                && !BeanBaseBlob::isCorruptBlob(link.blob)) {
                link.blob = BeanBaseBlob::mergeBeanDetails(link.blob,
                    {{"roastName", identity.coffee}, {"roasterName", identity.roaster}});
                fields.insert(QStringLiteral("beanBaseData"), link.blob);
            }
            if (droppedLink) {
                fields.insert(QStringLiteral("beanBaseId"), link.id);
                fields.insert(QStringLiteral("beanBaseData"), link.blob);
            }
        }
    }

    // camelCase CoffeeBag key -> column descriptor (writable columns only),
    // derived from kCols. Only listed keys are updatable. Shot-visible values
    // go to the bag's current bean_values row through the edit rule; the
    // markers inside a written blob go to the bag.
    const QHash<QString, const BagCol*>& kColumnFor = bagColumnForKey();

    QStringList assignments;
    QVariantList values;
    QVariantMap valueChanges;
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
        const BagCol* col = kColumnFor.value(it.key(), nullptr);
        if (!col) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "ignoring unknown field" << it.key();
            continue;
        }
        if (isValueCol(*col)) {
            valueChanges.insert(it.key(), it.value());
            continue;
        }
        assignments << QString("%1 = ?").arg(QString::fromLatin1(col->sql));
        // Coerce through the column's own set+bind hooks so update-time value
        // handling is identical to insert: empty string -> NULL, inInventory ->
        // 0/1, an unset (0) numeric -> NULL. The round-trip into a throwaway bag
        // keeps the "is this NULL?" rule in exactly one place (the bind hook).
        CoffeeBag scratch;
        col->set(scratch, it.value());
        values << col->bind(scratch);
    }
    if (assignments.isEmpty() && valueChanges.isEmpty())
        return false;
    if (valueChanges.contains(QStringLiteral("beanBaseData"))) {
        QString valuesBlob, markers;
        splitMarkers(valueChanges.value(QStringLiteral("beanBaseData")).toString(), &valuesBlob, &markers);
        valueChanges.insert(QStringLiteral("beanBaseData"), valuesBlob);
        assignments << QStringLiteral("beanbase_markers = ?");
        values << nullIfEmpty(markers);
    }

    QSqlQuery query(db);
    query.prepare(QString("UPDATE coffee_bags SET %1updated_at = strftime('%s', 'now') WHERE id = ?")
                      .arg(assignments.isEmpty() ? QString() : assignments.join(", ") + QStringLiteral(", ")));
    int pos = 0;
    for (const QVariant& value : values)
        query.bindValue(pos++, value);
    query.bindValue(pos, bagId);

    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "update failed for bag" << bagId << ":" << query.lastError().text();
        return false;
    }
    // Read the row count BEFORE running anything else on this connection.
    // QSQLiteResult::numRowsAffected() is not cached — it calls sqlite3_changes()
    // on the CONNECTION at call time (QTBUG-152551; qtbase/src/plugins/sqldrivers/sqlite/
    // qsql_sqlite.cpp:592-596) — so any later statement would report its own count.
    if (query.numRowsAffected() <= 0)
        return false;
    if (!valueChanges.isEmpty() && !editCurrentValues(db, bagId, valueChanges))
        return false;

    // Queueing only schedules a cloud repair; the row is already written, so its
    // failure must not report the save as failed.
    // A remote rename can detach a canonical link on the current bag.
    // It is not evidence of a bad upload on any of the previous shots.
    if (!fromVisualizer && droppedLink && markShotsForBeanRepairStatic(db, bagId) < 0)
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId
                   << "was unlinked and saved, but its shots were not queued for"
                      " Visualizer repair - they stay wrong on the server";
    return true;
}

bool CoffeeBagStorage::carryValuesInTransaction(QSqlDatabase& db, qint64 bagId, qint64 fromValuesId,
                                                const QStringList& bagKeys)
{
    const auto rows = loadValuesRows(db, bagId, nullptr);
    if (!rows)
        return false;
    const auto from = std::find_if(rows->cbegin(), rows->cend(),
                                   [fromValuesId](const ValuesRow& row) { return row.id == fromValuesId; });
    if (from == rows->cend()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "values row" << fromValuesId << "is not bag" << bagId << "'s";
        return false;
    }
    QVariantMap changes;
    for (const QString& key : bagKeys) {
        const BagCol* col = bagColumnForKey().value(key, nullptr);
        if (col && isValueCol(*col))
            changes.insert(key, col->get(from->values));
    }
    if (!editCurrentValues(db, bagId, changes))
        return false;
    QSqlQuery touch(db);
    touch.prepare(QStringLiteral("UPDATE coffee_bags SET updated_at = strftime('%s', 'now') WHERE id = ?"));
    touch.addBindValue(bagId);
    if (!touch.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "bag" << bagId << "not touched:" << touch.lastError().text();
        return false;
    }
    return true;
}

// static
bool CoffeeBagStorage::dropConflictedCanonicalLink(const BeanBaseBlob::BagIdentity& identity,
                                                   BeanBaseBlob::CanonicalLink* link)
{
    if (!link)
        return false;
    // A corrupt blob is refused outright rather than half-stripped: the id would
    // be cleared while stripCanonicalLink (which also refuses) returned the link
    // keys unchanged. The export guard withholds such a blob anyway.
    if (BeanBaseBlob::isCorruptBlob(link->blob))
        return false;
    if (link->id.isEmpty() && !BeanBaseBlob::isLinked(link->blob))
        return false;
    if (!BeanBaseBlob::canonicalIdentityConflicts(link->blob, identity))
        return false;

    DIAG_DEBUG(BEANBASE, "CoffeeBagStorage") << "dropping canonical link" << link->id
             << "- the record names another coffee than" << identity.roaster
             << "/" << identity.coffee;
    link->id.clear();
    link->blob = BeanBaseBlob::stripCanonicalLink(link->blob);
    return true;
}

// static
int CoffeeBagStorage::markShotsForBeanRepairStatic(QSqlDatabase& db, qint64 bagId)
{
    // The repair cohort is RECORDED here, at the unlink, not discovered later by
    // comparing the library against visualizer.coffee. That is deliberate: the
    // list endpoint OMITS the bean fields (Api::ShotsController#index renders
    // only {clock, id, updated_at}), so a discovery pass read the missing keys
    // back as empty strings, took that for a disagreement, and queued all 349
    // uploaded shots on a real account.
    // Only shots that were actually uploaded can need repairing.
    QSqlQuery query(db);
    query.prepare("UPDATE shots SET bean_repair_pending = 1 "
                  "WHERE bean_values_id IN (SELECT id FROM bean_values WHERE bag_id = :bag) "
                  "AND COALESCE(visualizer_id,'') <> ''");
    query.bindValue(":bag", bagId);
    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "could not queue bean repair for bag" << bagId
                   << ":" << query.lastError().text();
        return -1;
    }
    const int marked = query.numRowsAffected();
    if (marked > 0)
        DIAG_DEBUG(BEANBASE, "CoffeeBagStorage") << "queued" << marked
                 << "uploaded shot(s) of bag" << bagId << "for Visualizer bean repair";
    return marked;
}

bool CoffeeBagStorage::touchesVisualizerFields(const QVariantMap& fields)
{
    // The camelCase keys whose values Visualizer stores on its coffee bag
    // (the columns flagged visualizer==true in kCols): beanBaseId ->
    // canonical_coffee_bag_id; beanBaseData -> the descriptive blob
    // (country/variety/process/tasting/...); roasterName maps to the bag's
    // roaster_id (re-resolved on rename); inInventory -> archived_at.
    // Deliberately EXCLUDES the local-only columns (dose/yield/startWeight/
    // lastUsed and the visualizer_* sync state itself) so a dose/yield stamp
    // never triggers a network PATCH.
    const QSet<QString>& kVisualizerKeys = bagVisualizerKeys();
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        if (kVisualizerKeys.contains(it.key()) || it.key() == QLatin1StringView("beanBaseDataPatch")
            || it.key() == QLatin1StringView("freezeDate"))
            return true;
    return false;
}

bool CoffeeBagStorage::importBagsStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb, bool merge,
                                        QHash<qint64, qint64>& outIdMap,
                                        QHash<qint64, qint64>* outValuesIdMap)
{
    if (!merge) {
        QSqlQuery clearQuery(destDb);
        if (!clearQuery.exec("DELETE FROM bean_values") || !clearQuery.exec("DELETE FROM coffee_bags")) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "failed to clear bags for replace import:"
                       << clearQuery.lastError().text();
            return false;
        }
    }

    // Build the source SELECT tolerantly: a backup from an older version lacks
    // columns added since, and naming a missing column fails the whole SELECT — so missing ones are
    // substituted with NULL, keeping bagFromQueryRow's positional read aligned
    // with kCols while absent fields land on the struct defaults. A source from
    // before bean values holds them on coffee_bags itself.
    QSet<QString> srcColumns;
    {
        QSqlQuery info(srcDb);
        if (!info.exec("PRAGMA table_info(coffee_bags)")) {
            // Must be fatal: an empty column set would substitute NULL for
            // EVERY column below — the SELECT still succeeds and, in replace
            // mode, the cleared inventory gets repopulated with nameless
            // all-NULL bags while this function reports success.
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "failed to read source bag schema:"
                       << info.lastError().text();
            return false;
        }
        while (info.next())
            srcColumns.insert(info.value(1).toString());
    }
    if (!srcColumns.contains(QStringLiteral("id"))) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "source coffee_bags schema has no id column - aborting import";
        return false;
    }
    const bool srcHasValues = srcColumns.contains(QStringLiteral("current_values_id"));
    QStringList selectCols;
    for (const BagCol& c : kCols) {
        const QString col = QLatin1String(c.sql);
        if (isValueCol(c) && srcHasValues)
            selectCols << QStringLiteral("v.") + col;
        else
            selectCols << (srcColumns.contains(col) ? QStringLiteral("b.") + col : QStringLiteral("NULL"));
    }
    selectCols << (srcColumns.contains(QStringLiteral("beanbase_markers")) ? QStringLiteral("b.beanbase_markers")
                                                                          : QStringLiteral("NULL"));
    selectCols << (srcHasValues ? QStringLiteral("v.bean_notes") : QStringLiteral("NULL"));

    QSqlQuery srcBags(srcDb);
    if (!srcBags.exec(QStringLiteral("SELECT %1 FROM coffee_bags b %2")
                          .arg(selectCols.join(QStringLiteral(", ")),
                               srcHasValues ? QStringLiteral("LEFT JOIN bean_values v ON v.id = b.current_values_id")
                                            : QString()))) {
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "failed to query source bags:" << srcBags.lastError().text();
        return false;
    }

    int imported = 0, matched = 0;
    while (srcBags.next()) {
        const CoffeeBag bag = bagFromQueryRow(srcBags);
        const QString beanNotes = srcBags.value(kColCount + 1).toString();
        // bean-values "Device transfer keeps each shot's values": the same kind,
        // bean and roast date is the same bag.
        qint64 destId = merge ? findSameBeanBagStatic(destDb, bag, 0, /*openOnly*/ false,
                                                      SameBeanOrder::OpenThenRecent, bag.roastDate)
                              : 0;
        if (destId < 0)
            return false;
        if (destId > 0) {
            matched++;
        } else {
            destId = insertBagStatic(destDb, bag, beanNotes);
            if (destId < 0)
                return false;
            imported++;
        }
        outIdMap.insert(bag.id, destId);
    }
    if (srcBags.lastError().isValid()) {  // next() ends on an error as at the last row
        DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "source bag scan failed:" << srcBags.lastError().text();
        return false;
    }

    if (srcHasValues && outValuesIdMap) {
        QSqlQuery srcValues(srcDb);
        if (!srcValues.exec(QStringLiteral("SELECT id, bag_id, %1, bean_notes FROM bean_values")
                                .arg(valueColumnNames().join(QStringLiteral(", "))))) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "failed to query source bean values:"
                                                    << srcValues.lastError().text();
            return false;
        }
        while (srcValues.next()) {
            const qint64 destBag = outIdMap.value(srcValues.value(1).toLongLong(), 0);
            if (destBag <= 0)
                continue;
            CoffeeBag values;
            int i = 2;
            for (const BagCol& c : kCols)
                if (isValueCol(c))
                    c.read(values, srcValues.value(i++));
            const qint64 destValues = valuesRowForStatic(destDb, destBag, values, srcValues.value(i).toString());
            if (destValues < 0)
                return false;
            outValuesIdMap->insert(srcValues.value(0).toLongLong(), destValues);
        }
        if (srcValues.lastError().isValid()) {
            DIAG_WARN(BEANBASE, "CoffeeBagStorage") << "source bean values scan failed:"
                                                    << srcValues.lastError().text();
            return false;
        }
    }

    DIAG_DEBUG(BEANBASE, "CoffeeBagStorage") << "bag import -" << imported << "imported," << matched << "matched existing";
    return true;
}

bool CoffeeBagStorage::migrateBagValuesStatic(QSqlDatabase& db, QString* error)
{
    QSqlQuery q(db);
    auto fail = [&](const QString& what) {
        if (error)
            *error = what + QStringLiteral(": ") + q.lastError().text();
        return false;
    };

    const QStringList moved = valueColumnNames();
    if (!q.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS bean_values ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "bag_id INTEGER NOT NULL REFERENCES coffee_bags(id) ON DELETE CASCADE, "
            "%1 TEXT, bean_notes TEXT)").arg(moved.join(QStringLiteral(" TEXT, ")))))
        return fail(QStringLiteral("create bean_values"));
    if (!q.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_bean_values_bag ON bean_values(bag_id)")))
        return fail(QStringLiteral("index bean_values"));

    // Free-text history search matches bean words here, with shots_fts's
    // tokenizer (unicode61: case and diacritics folded), so "cafe" finds "Café".
    static const char* const kFts[] = {
        "CREATE VIRTUAL TABLE IF NOT EXISTS bean_values_fts USING fts5("
        "roaster_name, coffee_name, content='bean_values', content_rowid='id')",
        "CREATE TRIGGER IF NOT EXISTS bean_values_ai AFTER INSERT ON bean_values BEGIN "
        "INSERT INTO bean_values_fts(rowid, roaster_name, coffee_name) "
        "VALUES (new.id, new.roaster_name, new.coffee_name); END",
        "CREATE TRIGGER IF NOT EXISTS bean_values_ad AFTER DELETE ON bean_values BEGIN "
        "INSERT INTO bean_values_fts(bean_values_fts, rowid, roaster_name, coffee_name) "
        "VALUES ('delete', old.id, old.roaster_name, old.coffee_name); END",
        "CREATE TRIGGER IF NOT EXISTS bean_values_au AFTER UPDATE ON bean_values BEGIN "
        "INSERT INTO bean_values_fts(bean_values_fts, rowid, roaster_name, coffee_name) "
        "VALUES ('delete', old.id, old.roaster_name, old.coffee_name); "
        "INSERT INTO bean_values_fts(rowid, roaster_name, coffee_name) "
        "VALUES (new.id, new.roaster_name, new.coffee_name); END",
        "INSERT INTO bean_values_fts(bean_values_fts) VALUES('rebuild')",
    };
    for (const char* sql : kFts) {
        if (!q.exec(QString::fromLatin1(sql)))
            return fail(QStringLiteral("bean_values_fts"));
    }

    QSet<QString> columns;
    if (!q.exec(QStringLiteral("PRAGMA table_info(coffee_bags)")))
        return fail(QStringLiteral("inspect coffee_bags"));
    while (q.next())
        columns.insert(q.value(1).toString());
    // current_values_id is not a declared foreign key: it is set after both
    // rows exist, and a declared one would make the two tables a cycle.
    for (const char* added : {"current_values_id INTEGER", "beanbase_markers TEXT"}) {
        const QString name = QString::fromLatin1(added).section(QLatin1Char(' '), 0, 0);
        if (!columns.contains(name)
            && !q.exec(QStringLiteral("ALTER TABLE coffee_bags ADD COLUMN %1").arg(QLatin1String(added))))
            return fail(QStringLiteral("add coffee_bags.%1").arg(name));
    }

    if (columns.contains(QStringLiteral("roaster_name"))) {
        if (!q.exec(QStringLiteral("SELECT id, %1 FROM coffee_bags WHERE current_values_id IS NULL")
                        .arg(moved.join(QStringLiteral(", ")))))
            return fail(QStringLiteral("read bag values"));
        struct Legacy { qint64 id; CoffeeBag values; };
        QVector<Legacy> legacy;
        while (q.next()) {
            Legacy row{q.value(0).toLongLong(), {}};
            int i = 1;
            for (const BagCol& c : kCols)
                if (isValueCol(c))
                    c.read(row.values, q.value(i++));
            legacy.append(row);
        }
        if (q.lastError().isValid())
            return fail(QStringLiteral("scan bag values"));
        q.finish();
        for (Legacy& row : legacy) {
            QString markers;
            splitMarkers(row.values.beanBaseData, &row.values.beanBaseData, &markers);
            const qint64 valuesId = insertValuesRow(db, row.id, row.values, QString());
            if (valuesId <= 0) {
                if (error)
                    *error = QStringLiteral("bag %1 values not inserted").arg(row.id);
                return false;
            }
            q.prepare(QStringLiteral("UPDATE coffee_bags SET current_values_id = ?, beanbase_markers = ? WHERE id = ?"));
            q.addBindValue(valuesId);
            q.addBindValue(nullIfEmpty(markers));
            q.addBindValue(row.id);
            if (!q.exec())
                return fail(QStringLiteral("link bag %1 values").arg(row.id));
        }
        for (const QString& column : moved) {
            if (columns.contains(column)
                && !q.exec(QStringLiteral("ALTER TABLE coffee_bags DROP COLUMN %1").arg(column)))
                return fail(QStringLiteral("drop coffee_bags.%1").arg(column));
        }
    }

    // After the drops: the view's b.* must not name a moved column twice.
    if (!q.exec(QStringLiteral("CREATE VIEW IF NOT EXISTS bags_current AS SELECT b.*, v.%1, v.bean_notes "
                               "FROM coffee_bags b LEFT JOIN bean_values v ON v.id = b.current_values_id")
                    .arg(moved.join(QStringLiteral(", v.")))))
        return fail(QStringLiteral("create bags_current"));
    return true;
}
