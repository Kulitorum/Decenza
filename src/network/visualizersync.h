#pragma once

#include "beanbase_blob.h"
#include "roastdate.h"
#include "tastecvamap.h"
#include "visualizernotes.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QAnyStringView>
#include <QDateTime>
#include <QLatin1StringView>
#include <QMap>
#include <QRegularExpression>
#include <QVariantMap>
#include <QUuid>

#include <cmath>
#include <functional>
#include <optional>

// Two-way sync of shots and coffee bags with visualizer.coffee. Pure: no I/O,
// so the rules that decide what is written to either side are unit-tested
// directly (tst_visualizershotparse, tst_coffeebags).
namespace VisualizerSync {

// One bit per field Decenza can send in a shot PATCH. A local edit that changes
// a field's column sets its bit in shots.visualizer_dirty; an automatic update
// sends only the dirty fields, so it cannot overwrite an edit made on
// visualizer.coffee to anything else.
enum Field : quint32 {
    BeanBrand     = 1u << 0,
    BeanType      = 1u << 1,
    RoastDate     = 1u << 2,
    RoastLevel    = 1u << 3,
    GrinderModel  = 1u << 4,
    GrinderSetting = 1u << 5,  // grinder_setting with the rpm suffix
    DoseWeight    = 1u << 6,
    FinalWeight   = 1u << 7,
    DrinkTds      = 1u << 8,
    DrinkEy       = 1u << 9,
    Enjoyment     = 1u << 10,
    EspressoNotes = 1u << 11,
    Barista       = 1u << 12,
    Taste         = 1u << 13,  // acidity/bitterness/mouthfeel
    CanonicalBean = 1u << 14,
    ProfileTitle  = 1u << 15,  // no local edit path; sent only in a full update
    CoffeeBag     = 1u << 16,  // the shot was re-pointed: its coffee_bag_id follows its bag
};
constexpr quint32 kBeanFields = BeanBrand | BeanType | RoastDate | RoastLevel | CanonicalBean | CoffeeBag;

// IDs are also URL path components. Never interpret an absent, malformed or
// null ID as a request to detach the local bag.
inline QString remoteId(const QJsonValue& value)
{
    const QString id = value.toString();
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id ? id : QString();
}

// Captured before the GET. The DB worker verifies the link again at commit.
struct ShotLink {
    QString visualizerId;
    qint64 shotId = 0;
    qint64 valuesId = 0;
    QString fromBag;
    QString toBag;
    qint64 dirtySeq = -1;
    bool confirmed = false;
    // Comparison only. These derived labels never supply a bean field.
    QString remoteBrand = {};
    QString remoteType = {};
};

// What a full update sends. Not CoffeeBag: a link change goes only after a re-point.
constexpr quint32 kAllFields = (ProfileTitle << 1) - 1;

// The fields a shot update sends: all of them for the Upload button (the user
// asked for Visualizer to match the shot) or when the edit state could not be
// read; otherwise only those edited here (0 = nothing to send).
inline quint32 fieldsToSend(bool fullUpdate, bool dirtyKnown, quint32 dirty)
{
    return (fullUpdate || !dirtyKnown) ? kAllFields | (dirty & CoffeeBag) : dirty;
}

// Visualizer finds a user's roaster and coffee bag by name lower-cased and
// squished, and the bag by roast date (roaster.rb:20, coffee_bag.rb:29,49,
// parsers/base.rb:103-104).
inline QString visualizerNameKey(const QString& name)
{
    return name.simplified().toLower();
}

// Visualizer reads de1app's "--" as no date (date_parseable.rb: Date.parse fails, nil).
inline bool sameRoastDay(const QString& a, const QString& b)
{
    return RoastDate::dayKey(a) == RoastDate::dayKey(b);
}

inline bool sameVisualizerBag(const QString& roasterA, const QString& nameA, const QString& roastDateA,
                              const QString& roasterB, const QString& nameB, const QString& roastDateB)
{
    return visualizerNameKey(roasterA) == visualizerNameKey(roasterB)
        && visualizerNameKey(nameA) == visualizerNameKey(nameB)
        && sameRoastDay(roastDateA, roastDateB);
}

// A shots column, the metadata key updateShotMetadataStatic takes for it, the
// field it feeds, and whether unset is 0 (numeric) or "" (text) — NULL is unset
// in both, so a form re-saving an empty field does not mark it edited.
struct Column {
    const char* column;
    const char* key;
    quint32 field;
    bool numeric;
};
inline constexpr Column kColumns[] = {
    {"bean_brand",      "beanBrand",      BeanBrand,      false},
    {"bean_type",       "beanType",       BeanType,       false},
    {"roast_date",      "roastDate",      RoastDate,      false},
    {"roast_level",     "roastLevel",     RoastLevel,     false},
    {"equipment_id",    "equipmentId",    GrinderModel,   true},
    {"grinder_setting", "grinderSetting", GrinderSetting, false},
    {"rpm",             "rpm",            GrinderSetting, true},
    {"dose_weight",     "doseWeight",     DoseWeight,     true},
    {"final_weight",    "finalWeight",    FinalWeight,    true},
    {"drink_tds",       "drinkTds",       DrinkTds,       true},
    {"drink_ey",        "drinkEy",        DrinkEy,        true},
    {"enjoyment",       "enjoyment",      Enjoyment,      true},
    {"espresso_notes",  "espressoNotes",  EspressoNotes,  false},
    {"barista",         "barista",        Barista,        false},
    {"taste_balance",   "tasteBalance",   Taste,          false},
    {"taste_body",      "tasteBody",      Taste,          false},
    {"beanbase_json",   "beanBaseJson",   CanonicalBean,  false},
};

inline const Column* columnNamed(QAnyStringView column)
{
    for (const Column& c : kColumns)
        if (QAnyStringView::equal(column, QLatin1StringView(c.column)))
            return &c;
    return nullptr;
}

inline const Column* columnForKey(QAnyStringView key)
{
    for (const Column& c : kColumns)
        if (QAnyStringView::equal(key, QLatin1StringView(c.key)))
            return &c;
    return nullptr;
}

// Visualizer has no rpm field, so the rpm rides on the grind setting using the
// community convention ("2.4 1400rpm") that the grinder parser already tolerates.
inline QString grinderSettingWithRpm(const QString& setting, qint64 rpm)
{
    if (rpm <= 0)
        return setting;
    return setting.isEmpty() ? QStringLiteral("%1rpm").arg(rpm)
                             : QStringLiteral("%1 %2rpm").arg(setting).arg(rpm);
}

inline double jsonNumber(const QJsonValue& v)
{
    // bean_weight, drink_weight, drink_tds and drink_ey are strings in the API.
    return v.isString() ? v.toString().toDouble() : v.toDouble();
}

// The values a Visualizer shot (GET /api/shots/:id) holds for the fields Decenza
// pulls, as updateShotMetadataStatic keys: the dial-in and the result. A null or
// empty remote value is absent: pulling never clears a local value, since a
// field Visualizer lacks was often never sent there (CVA scores need Premium;
// barista never reached it before the my_name fix).
// Not pulled: the bean (brand, type, roast date and level), which Visualizer
// rewrites from the shot's coffee bag or canonical record — the roast date in the
// account's own date format (Shot#refresh_coffee_bag_fields) — and which Journal
// changes by relinking the bag; grinder identity and the canonical link, which
// are an equipment package and a Bean Base snapshot here.
inline QVariantMap remoteShotValues(const QJsonObject& remote)
{
    QVariantMap values;
    auto setNumber = [&](const char* apiKey, const char* key) {
        const double d = jsonNumber(remote.value(QLatin1StringView(apiKey)));
        if (d > 0)
            values.insert(QLatin1StringView(key), d);
    };
    const QString barista = remote.value(QStringLiteral("barista")).toString().trimmed();
    if (!barista.isEmpty())
        values.insert(QStringLiteral("barista"), barista);

    const QString grind = remote.value(QStringLiteral("grinder_setting")).toString().trimmed();
    if (!grind.isEmpty()) {
        static const QRegularExpression rpmSuffix(QStringLiteral("^(.*?)\\s*(\\d+)\\s*rpm$"),
                                                  QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = rpmSuffix.match(grind);
        const QString setting = m.hasMatch() ? m.captured(1).trimmed() : grind;
        if (!setting.isEmpty())
            values.insert(QStringLiteral("grinderSetting"), setting);
        if (m.hasMatch())
            values.insert(QStringLiteral("rpm"), m.captured(2).toLongLong());
    }

    setNumber("bean_weight", "doseWeight");
    setNumber("drink_weight", "finalWeight");
    setNumber("drink_tds", "drinkTds");
    setNumber("drink_ey", "drinkEy");
    const int enjoyment = qRound(jsonNumber(remote.value(QStringLiteral("espresso_enjoyment"))));
    if (enjoyment > 0)
        values.insert(QStringLiteral("enjoyment"), enjoyment);

    const QString notes = VisualizerNotes::htmlToPlain(remote.value(QStringLiteral("espresso_notes")).toString());
    if (!notes.trimmed().isEmpty())
        values.insert(QStringLiteral("espressoNotes"), notes);

    const QString balance = cvaToTasteBalance(remote.value(QStringLiteral("acidity")).toInt(),
                                              remote.value(QStringLiteral("bitterness")).toInt());
    if (!balance.isEmpty())
        values.insert(QStringLiteral("tasteBalance"), balance);
    const QString body = cvaToTasteBody(remote.value(QStringLiteral("mouthfeel")).toInt());
    if (!body.isEmpty())
        values.insert(QStringLiteral("tasteBody"), body);
    return values;
}

// The local metadata writes a pull makes: each remote value that differs from
// the local one, unless the local field is dirty (edited here and not yet sent,
// so the local edit wins and goes out on the next update).
inline QVariantMap shotPullChanges(const QVariantMap& remote, const QVariantMap& local, quint32 dirty)
{
    QVariantMap changes;
    for (auto it = remote.cbegin(); it != remote.cend(); ++it) {
        const Column* column = columnForKey(it.key());
        Q_ASSERT_X(column, "shotPullChanges", "remoteShotValues produced a key kColumns lacks");
        if (!column || (dirty & column->field))
            continue;
        const QVariant& r = it.value();
        const QVariant l = local.value(it.key());
        bool same;
        if (it.key() == QLatin1StringView("espressoNotes"))
            same = VisualizerNotes::sameNotes(r.toString(), l.toString());
        else if (r.typeId() == QMetaType::Double)
            same = std::abs(r.toDouble() - l.toDouble()) < 1e-6;
        else if (r.typeId() == QMetaType::Int || r.typeId() == QMetaType::LongLong)
            same = r.toLongLong() == l.toLongLong();
        else
            same = r.toString() == l.toString().trimmed();
        if (!same)
            changes.insert(it.key(), r);
    }
    return changes;
}

// --- Coffee bags ---------------------------------------------------------

// Visualizer bag attribute → key in the local bag's beanBaseData blob.
struct BagBlobField {
    const char* apiKey;
    const char* blobKey;
};
inline constexpr BagBlobField kBagBlobFields[] = {
    {"country", "origin"},           {"region", "region"},
    {"farm", "farm"},                {"farmer", "producer"},
    {"variety", "variety"},          {"processing", "process"},
    {"harvest_time", "harvest"},     {"quality_score", "qualityScore"},
    {"place_of_purchase", "placeOfPurchase"},
    {"tasting_notes", "tastingNotes"}, {"elevation", "elevation"},
    {"url", "link"},
};

// What a pull writes to a bag: CoffeeBag fields, and the remote values to
// record in visualizer_seen (merged into it, never written over it).
struct BagPull {
    enum class Result { Applied, Renamed, Conflict, Failed };
    Result result = Result::Applied;
    QVariantMap fields;
    QVariantMap seen;
    bool isEmpty() const { return fields.isEmpty() && seen.isEmpty(); }
    void add(const BagPull& other)
    {
        fields.insert(other.fields);
        seen.insert(other.seen);
    }
};

inline QVariantMap bagSeen(const QVariantMap& bag)
{
    return QJsonDocument::fromJson(bag.value(QStringLiteral("visualizerSeen")).toString().toUtf8())
        .object().toVariantMap();
}

// Bags sync both ways off visualizer_seen: each attribute's value as Visualizer
// was last known to hold it ("archived_at" included). A side "changed" a field
// when its value differs from that, so neither side's stale copy overwrites the
// other's edit. Absent from seen = never seen.

// Pull, archive: a change there (archived or restored since last seen) finishes
// or restocks the bag here. A bag never seen records the state without acting:
// a bag archived there and in use here is a difference that predates sync, not
// an archive to act on.
inline BagPull bagArchivePullChanges(const QString& remoteArchivedAt, const QVariantMap& bag)
{
    BagPull pull;
    const QVariantMap seen = bagSeen(bag);
    const QString key = QStringLiteral("archived_at");
    if (seen.contains(key) && seen.value(key).toString() == remoteArchivedAt)
        return pull;
    pull.seen.insert(key, remoteArchivedAt);
    if (!seen.contains(key))
        return pull;
    const bool inInventory = bag.value(QStringLiteral("inInventory")).toBool();
    if (!remoteArchivedAt.isEmpty() && inInventory)
        pull.fields.insert(QStringLiteral("inInventory"), false);
    else if (remoteArchivedAt.isEmpty() && !inInventory)
        pull.fields.insert(QStringLiteral("inInventory"), true);
    return pull;
}

// Push, archive: the archived_at a bag PATCH carries when the bag's inventory
// state here disagrees with Visualizer's last known one (never seen reads as
// active) — finished here: `now`; back in inventory here: null. False when they
// agree, so an edit to anything else never moves an archive it has not seen.
inline bool bagArchiveForPush(const QVariantMap& bag, const QDateTime& now, QJsonValue* out)
{
    const bool archivedThere = !bagSeen(bag).value(QStringLiteral("archived_at")).toString().isEmpty();
    const bool finishedHere = !bag.value(QStringLiteral("inInventory"), true).toBool();
    if (archivedThere == finishedHere)
        return false;
    *out = finishedHere ? QJsonValue(now.toUTC().toString(Qt::ISODate)) : QJsonValue(QJsonValue::Null);
    return true;
}

// The bag attributes synced both ways, as plain text keyed by API name ("" =
// unset). Notes are plain here; each route converts them (visualizernotes.h).
// A rename is a bag edit. The canonical link is push-only. The roast
// date is its ISO day: Visualizer casts a legacy display string to nil, which
// clears it on every linked shot (coffee_bag.rb:27).
inline QMap<QString, QString> bagLocalValues(const QVariantMap& bag)
{
    QMap<QString, QString> v;
    auto text = [&](const char* key) { return bag.value(QLatin1StringView(key)).toString().trimmed(); };
    v.insert(QStringLiteral("name"), text("coffeeName"));
    v.insert(QStringLiteral("roast_date"), RoastDate::dayKey(text("roastDate")));
    v.insert(QStringLiteral("roast_level"), text("roastLevel"));
    v.insert(QStringLiteral("frozen_date"), text("frozenDate"));
    v.insert(QStringLiteral("defrosted_date"), text("defrostDate"));
    v.insert(QStringLiteral("notes"), bag.value(QStringLiteral("notes")).toString());
    v.insert(QStringLiteral("canonical_coffee_bag_id"), text("beanBaseId"));
    const QJsonObject blob = QJsonDocument::fromJson(bag.value(QStringLiteral("beanBaseData")).toString().toUtf8()).object();
    for (const BagBlobField& f : kBagBlobFields)
        v.insert(QString::fromLatin1(f.apiKey), blob.value(QLatin1StringView(f.blobKey)).toVariant().toString().trimmed());
    return v;
}

// Only the keys the server sent: a key missing from a response is unknown, not
// a value cleared there.
inline QMap<QString, QString> bagRemoteValues(const QJsonObject& remote)
{
    QMap<QString, QString> v;
    for (auto it = remote.constBegin(); it != remote.constEnd(); ++it)
        v.insert(it.key(), it.value().toVariant().toString().trimmed());
    if (remote.contains(QStringLiteral("notes")))
        v.insert(QStringLiteral("notes"), VisualizerNotes::htmlToPlain(remote.value(QStringLiteral("notes")).toString()));
    return v;
}

inline bool sameBagValue(const QString& key, const QString& a, const QString& b)
{
    return key == QLatin1StringView("notes") ? VisualizerNotes::sameNotes(a, b) : a == b;
}

// Push, fields: the PATCH body for the fields changed here since Visualizer was
// last seen — a clear goes as null, except name (a bag keeps one; the server
// 422s) and the canonical link (an unlink here stays local: the server bag's
// link is the user's to change there). A field never seen is sent only when set
// here. `sent` gets the plain values sent, to record as seen once accepted.
inline QJsonObject bagPushBody(const QVariantMap& bag, QVariantMap* sent)
{
    const QMap<QString, QString> local = bagLocalValues(bag);
    const QVariantMap seen = bagSeen(bag);
    QJsonObject body;
    for (auto it = local.cbegin(); it != local.cend(); ++it) {
        const QString& key = it.key();
        const QString& value = it.value();
        if (seen.contains(key) ? sameBagValue(key, value, seen.value(key).toString()) : value.isEmpty())
            continue;
        if (value.isEmpty() && (key == QLatin1StringView("name") || key == QLatin1StringView("canonical_coffee_bag_id")))
            continue;
        if (value.isEmpty())
            body.insert(key, QJsonValue(QJsonValue::Null));
        else
            body.insert(key, key == QLatin1StringView("notes") ? VisualizerNotes::plainToHtml(value) : value);
        sent->insert(key, value);
    }
    return body;
}

// Pull, fields: the local writes for the fields changed on Visualizer since last
// seen. A field changed on both sides keeps the local edit, which the next push
// sends; a field never seen only fills a local blank. `bag` must be the row as
// it stands at write time (CoffeeBagStorage::requestApplyVisualizerPull).
inline BagPull bagFieldPullChanges(const QJsonObject& remoteBag, const QVariantMap& bag)
{
    static const QList<QPair<QString, QString>> kPulled = {
        {QStringLiteral("roast_date"), QStringLiteral("roastDate")},
        {QStringLiteral("roast_level"), QStringLiteral("roastLevel")},
        {QStringLiteral("frozen_date"), QStringLiteral("frozenDate")},
        {QStringLiteral("defrosted_date"), QStringLiteral("defrostDate")},
        {QStringLiteral("notes"), QStringLiteral("notes")},
    };
    const QMap<QString, QString> remote = bagRemoteValues(remoteBag);
    const QMap<QString, QString> local = bagLocalValues(bag);
    const QVariantMap seen = bagSeen(bag);
    BagPull pull;
    const QString blob = bag.value(QStringLiteral("beanBaseData")).toString();
    QVariantMap edits;

    auto consider = [&](const QString& apiKey, const std::function<void(const QString&)>& apply) {
        if (!remote.contains(apiKey))
            return;
        const QString r = remote.value(apiKey);
        const QString l = local.value(apiKey);
        if (seen.contains(apiKey)) {
            const QString s = seen.value(apiKey).toString();
            if (sameBagValue(apiKey, r, s))
                return;                       // unchanged there
            pull.seen.insert(apiKey, r);
            if (sameBagValue(apiKey, l, s) && !sameBagValue(apiKey, l, r))
                apply(r);                     // changed there only
        } else {
            pull.seen.insert(apiKey, r);
            if (l.isEmpty() && !r.isEmpty())
                apply(r);
        }
    };
    // A missing or blank name cannot identify a coffee. The storage rename
    // guard also detaches a canonical link that names a different coffee.
    if (!remoteBag.value("name").toString().trimmed().isEmpty())
        consider(QStringLiteral("name"), [&pull](const QString& name) {
            pull.fields.insert(QStringLiteral("coffeeName"), name);
        });
    for (const auto& field : kPulled) {
        const QString localKey = field.second;
        consider(field.first, [&pull, localKey](const QString& r) { pull.fields.insert(localKey, r); });
    }
    if (!BeanBaseBlob::isCorruptBlob(blob)) {
        for (const BagBlobField& f : kBagBlobFields)
            consider(QString::fromLatin1(f.apiKey), [&](const QString& r) {
                edits.insert(QString::fromLatin1(f.blobKey), r);
            });
        if (!edits.isEmpty())
            pull.fields.insert(QStringLiteral("beanBaseData"), BeanBaseBlob::mergeBeanDetails(blob, edits));
    }
    return pull;
}

// Unknown archive state is distinct from an explicit null (active).
inline std::optional<QString> archivedAt(const QJsonObject& bag)
{
    const auto value = bag.value("archived_at");
    if (value.isNull()) return QString();
    if (QDateTime::fromString(value.toString(), Qt::ISODate).isValid()) return value.toString();
    return std::nullopt;
}

inline bool roasterEdited(const QVariantMap& bag, const QVariantMap& seen)
{
    return seen.contains("roasterName")
        ? visualizerNameKey(seen.value("roasterName").toString()) != visualizerNameKey(bag.value("roasterName").toString())
        : bag.value("visualizerSyncPending").toBool();
}

inline BagPull linkedBagPull(const QJsonObject& detail, const QVariantMap& current,
                             const QString& roasterId, const QString& brand, bool withArchive)
{
    auto pull = bagFieldPullChanges(detail, current);
    const auto seen = bagSeen(current);
    const bool newId = current.value("visualizerRoasterId") != roasterId;
    const bool rename = pull.fields.contains("coffeeName");
    const bool localEdit = roasterEdited(current, seen);
    // A roaster can be renamed without changing its ID. Resolve both names
    // together while preserving local display spelling for equivalent names.
    const bool newBrand = visualizerNameKey(brand) != visualizerNameKey(current.value("roasterName").toString());
    if (localEdit && (newId || rename || (newBrand && seen.contains("roasterName")
        && visualizerNameKey(brand) != visualizerNameKey(seen.value("roasterName").toString()))))
        return {BagPull::Result::Conflict, {}, {}};
    if (!localEdit) {
        if ((newId || newBrand) && !rename && current.value("coffeeName") != detail.value("name").toString())
            return {BagPull::Result::Conflict, {}, {}};
        if (newId) pull.fields.insert("visualizerRoasterId", roasterId);
        if (newBrand) pull.fields.insert("roasterName", brand);
        if (seen.value("roasterName") != brand) pull.seen.insert("roasterName", brand);
    }
    if (withArchive) {
        if (const auto at = archivedAt(detail))
            pull.add(bagArchivePullChanges(*at, current));
    }
    return pull;
}

// Account bag detail carries only roaster_id. Resolve its name from the
// account's roaster, never from the formatted or stale fields on a shot.
inline QVariantMap importedBag(const QJsonObject& detail, const QJsonObject& roaster)
{
    const QString id = remoteId(detail.value("id"));
    const QString roasterId = remoteId(detail.value("roaster_id"));
    const QString brand = roaster.value("name").toString().trimmed();
    const auto archive = archivedAt(detail);
    if (id.isEmpty() || roasterId.isEmpty() || remoteId(roaster.value("id")) != roasterId
        || brand.isEmpty() || detail.value("name").toString().trimmed().isEmpty()
        || !archive)
        return {};
    BagPull pull = bagFieldPullChanges(detail, {});
    pull.seen.insert(QStringLiteral("archived_at"), *archive);
    pull.fields.insert(QStringLiteral("inInventory"), archive->isEmpty());
    pull.seen.insert(QStringLiteral("roasterName"), brand);
    pull.fields.insert(QStringLiteral("roasterName"), brand);
    pull.fields.insert(QStringLiteral("visualizerBagId"), id);
    pull.fields.insert(QStringLiteral("visualizerRoasterId"), roasterId);
    pull.fields.insert(QStringLiteral("visualizerSeen"), QString::fromUtf8(
        QJsonDocument(QJsonObject::fromVariantMap(pull.seen)).toJson(QJsonDocument::Compact)));
    return pull.fields;
}

} // namespace VisualizerSync
