#include "core/diagnosticlogging.h"
#include "unifiedbeansearchmodel.h"
#include "bagjoin.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>
#include <QSqlError>
#include <QSqlDatabase>

namespace {

bool matchesQuery(const QVariantMap& row, const QString& query)
{
    if (query.isEmpty())
        return true;
    return row.value("roasterName").toString().contains(query, Qt::CaseInsensitive)
        || row.value("coffeeName").toString().contains(query, Qt::CaseInsensitive);
}

// A blob whose only key is "link" is BagCard's backfill artifact for a bag
// that was created without descriptive data (see the entryJson comment in
// mergeLanes) — it carries nothing the fresh canonical entry doesn't (entries
// include "link"), so it must not shadow the entry the way a real legacy blob
// (CDN image URL, tasting tags) legitimately does.
bool blobIsEffectivelyEmpty(const QString& blob)
{
    if (blob.trimmed().isEmpty())
        return true;
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (obj.isEmpty())
        return true;  // unparseable or {}
    const QStringList keys = obj.keys();
    return keys.size() == 1 && keys.first() == QLatin1String("link");
}

// One-line differentiator for canonical rows. Bean Base holds near-duplicate
// submissions of the same roaster+name under distinct canonical ids, so
// roaster+name alone renders identical rows; roast level, origin and tasting
// notes are the fields that actually vary between them.
QString canonicalDetail(const QVariantMap& entry)
{
    QStringList parts;
    for (const char* key : {"degree", "origin", "tastingNotes"}) {
        const QString v = entry.value(QLatin1String(key)).toString().trimmed();
        if (!v.isEmpty())
            parts << v;
    }
    return parts.join(QStringLiteral(" · "));
}

} // namespace

QVariantList UnifiedBeanSearchModel::queryHistoryStatic(QSqlDatabase& db, const QString& filter,
                                                        int limit, const QString& kind)
{
    QVariantList rows;
    QSqlQuery query(db);
    // SQLite guarantees bare columns accompany the MAX() row, so the grinder/
    // dose values come from each coffee's most recent shot.
    // Grinder identity resolves through each shot's equipment_id pointer (the
    // per-shot grinder_brand/model/burrs columns are dropped in migration 23,
    // add-equipment-packages task 4.1); the JOINed grinder item rides along the
    // MAX(timestamp) row the same way the bare shot columns do. burrs is in the
    // item's attrs JSON blob; grinder_setting stays on the shot.
    // Tea mode (add-recipe-wizard-tea): shots don't record the bag kind, so
    // the tea re-buy lane keeps only identities that belong to a KNOWN tea
    // bag (by bag_id or roaster+coffee identity, in inventory or not).
    using BagJoin::Field;
    const QString brand = BagJoin::col(Field::Roaster);
    const QString type = BagJoin::col(Field::Coffee);
    query.prepare(QStringLiteral(
        "SELECT %1, %2, %3, %4, %5, "
        "       eg.brand AS grinder_brand, eg.model AS grinder_model, "
        "       json_extract(eg.attrs, '$.burrs') AS grinder_burrs, grinder_setting, "
        "       dose_weight, yield_override, MAX(timestamp) AS last_ts, "
        "       s.yield_mode, yield_anchor_value, rpm "
        "FROM shots s %6 "
        "LEFT JOIN equipment_items eg ON eg.package_id = s.equipment_id AND eg.kind = 'grinder' "
        "WHERE (COALESCE(%1,'') <> '' OR COALESCE(%2,'') <> '') "
        "  AND (:filter = '' OR %1 LIKE :like OR %2 LIKE :like) "
        "  AND (COALESCE(:kind,'') = '' OR EXISTS (SELECT 1 FROM bags_current cb "
        "       WHERE COALESCE(cb.kind,'coffee') = :kind AND (cb.id = %7 OR (%8)))) "
        "GROUP BY COALESCE(%3, %9) "
        "ORDER BY last_ts DESC LIMIT :limit")
        .arg(brand, type, BagJoin::col(Field::BeanBaseId), BagJoin::col(Field::BeanBaseJson),
             BagJoin::col(Field::RoastLevel), BagJoin::joins(), BagJoin::col(Field::BagId),
             BagJoin::identityMatchSql(QStringLiteral("cb.roaster_name"), QStringLiteral("cb.coffee_name")),
             BagJoin::identityKeySql()));
    query.bindValue(":filter", filter);
    query.bindValue(":like", QStringLiteral("%%%1%%").arg(filter));
    query.bindValue(":kind", kind);
    query.bindValue(":limit", limit);
    if (!query.exec()) {
        DIAG_WARN(BEANBASE, "UnifiedBeanSearchModel") << "history query failed:" << query.lastError().text();
        return rows;
    }

    // Post-merge linked + unlinked groups of the same coffee (shots before/
    // after canonical linking): keep the linked row, newest timestamp wins
    // for ordering.
    QHash<QString, qsizetype> indexByName;
    while (query.next()) {
        QVariantMap row;
        row["roasterName"] = query.value(0).toString();
        row["coffeeName"] = query.value(1).toString();
        row["beanBaseId"] = query.value(2).toString();
        row["beanBaseData"] = query.value(3).toString();
        row["roastLevel"] = query.value(4).toString();
        row["grinderBrand"] = query.value(5).toString();
        row["grinderModel"] = query.value(6).toString();
        row["grinderBurrs"] = query.value(7).toString();
        row["grinderSetting"] = query.value(8).toString();
        row["rpm"] = query.value(14).toLongLong();  // RPM half of the dial-in seed (index 14 = trailing rpm col)
        row["doseWeightG"] = query.value(9).toDouble();
        row["lastUsedEpoch"] = query.value(11).toLongLong();
        // Yield spec seed for a bag created from history (add-yield-ratio-
        // anchor): the shot's own anchor when recorded — a 1:2 shot seeds a
        // 1:2 bag. A NULL mode (row imported before its backfill) reads by
        // the legacy relabel: absolute when a target was recorded, else none.
        {
            QString mode = query.value(12).toString();
            double value = query.value(13).toDouble();
            const double targetG = query.value(10).toDouble();
            if (mode != QLatin1String("absolute") && mode != QLatin1String("ratio")) {
                mode = targetG > 0 ? QStringLiteral("absolute") : QStringLiteral("none");
                value = targetG;
            }
            if (value <= 0)
                mode = QStringLiteral("none");
            row["yieldValue"] = value;
            row["yieldMode"] = mode;
        }

        const QString key = BagJoin::identityKey(row["roasterName"].toString(), row["coffeeName"].toString());
        const auto existing = indexByName.constFind(key);
        if (existing != indexByName.constEnd()) {
            QVariantMap kept = rows[existing.value()].toMap();
            // Prefer the linked variant's identity; keep the newest epoch.
            if (kept.value("beanBaseId").toString().isEmpty()
                && !row.value("beanBaseId").toString().isEmpty()) {
                row["lastUsedEpoch"] = qMax(row["lastUsedEpoch"].toLongLong(),
                                            kept["lastUsedEpoch"].toLongLong());
                rows[existing.value()] = row;
            }
            continue;
        }
        indexByName.insert(key, rows.size());
        rows.append(row);
    }
    return rows;
}

QVariantList UnifiedBeanSearchModel::mergeLanes(const QVariantList& inventoryBags,
                                                const QVariantList& canonicalResults,
                                                const QVariantList& historyEntries,
                                                const QString& query)
{
    QVariantList tier0, tier1, historyOnly, canonicalOnly;

    // Identity indexes of inventory bags for absorption.
    QHash<QString, int> invByCanonicalId;  // beanBaseId -> tier0 index
    QHash<QString, int> invByName;         // BagJoin::identityKey -> tier0 index
    for (const QVariant& v : inventoryBags) {
        QVariantMap bag = v.toMap();
        if (!matchesQuery(bag, query))
            continue;
        bag["tier"] = static_cast<int>(Tier::Inventory);
        bag["sources"] = QStringLiteral("inventory");
        // Mirror the bag's "id" into "bagId" for inventory rows (every other lane
        // sets bagId == -1). Single source of truth for the bag-id invariant and
        // QML's bagId checks.
        bag["bagId"] = bag.value("id", -1);
        const int idx = static_cast<int>(tier0.size());
        const QString canonicalId = bag.value("beanBaseId").toString();
        if (!canonicalId.isEmpty())
            invByCanonicalId.insert(canonicalId, idx);
        invByName.insert(BagJoin::identityKey(bag.value("roasterName").toString(),
                                              bag.value("coffeeName").toString()), idx);
        tier0.append(bag);
    }

    // History indexes for canonical merging (Tier 1).
    QHash<QString, qsizetype> histByCanonicalId;
    QHash<QString, qsizetype> histByName;
    QVector<bool> histConsumed(historyEntries.size(), false);
    for (qsizetype i = 0; i < historyEntries.size(); i++) {
        const QVariantMap h = historyEntries[i].toMap();
        const QString canonicalId = h.value("beanBaseId").toString();
        if (!canonicalId.isEmpty())
            histByCanonicalId.insert(canonicalId, i);
        histByName.insert(BagJoin::identityKey(h.value("roasterName").toString(),
                                               h.value("coffeeName").toString()), i);
    }

    for (const QVariant& v : canonicalResults) {
        const QVariantMap entry = v.toMap();
        const QString canonicalId = entry.value("id").toString();
        const QString roaster = entry.value("roasterName").toString();
        const QString coffee = entry.value("roastName").toString();
        const QString nameKey = BagJoin::identityKey(roaster, coffee);

        // Absorbed into an inventory bag — never offer to re-create it.
        if (invByCanonicalId.contains(canonicalId) || invByName.contains(nameKey)) {
            const int idx = invByCanonicalId.value(canonicalId, invByName.value(nameKey, -1));
            if (idx >= 0) {
                QVariantMap bag = tier0[idx].toMap();
                bag["sources"] = QStringLiteral("inventory");  // label stays "In inventory"
                tier0[idx] = bag;
            }
            continue;
        }

        QVariantMap row;
        row["roasterName"] = roaster;
        row["coffeeName"] = coffee;
        row["beanBaseId"] = canonicalId;
        row["bagId"] = -1;
        row["detail"] = canonicalDetail(entry);
        // The full entry, serialized the same way a BeanBaseSearchBar pick
        // stores it (JSON.stringify(entry)): a bag created from this row must
        // carry the descriptive blob, not just the canonical id — an id with
        // an empty blob renders an empty details popup (BagCard's link
        // backfill then persists `{"link":…}` as the whole blob).
        const QString entryJson = QString::fromUtf8(
            QJsonDocument(QJsonObject::fromVariantMap(entry)).toJson(QJsonDocument::Compact));

        // Same coffee in history -> single Tier 1 entry, both source labels:
        // grinder/dose from history, canonical identity from Bean Base.
        qsizetype histIdx = histByCanonicalId.value(canonicalId, -1);
        if (histIdx < 0)
            histIdx = histByName.value(nameKey, -1);
        if (histIdx >= 0 && !histConsumed[histIdx]) {
            const QVariantMap h = historyEntries[histIdx].toMap();
            histConsumed[histIdx] = true;
            row["grinderBrand"] = h.value("grinderBrand");
            row["grinderModel"] = h.value("grinderModel");
            row["grinderBurrs"] = h.value("grinderBurrs");
            row["grinderSetting"] = h.value("grinderSetting");
            row["rpm"] = h.value("rpm");  // carry the RPM half through the merge
            row["doseWeightG"] = h.value("doseWeightG");
            row["yieldValue"] = h.value("yieldValue");
            row["yieldMode"] = h.value("yieldMode");
            row["roastLevel"] = h.value("roastLevel");
            // History's blob may carry legacy-only fields (CDN image URL,
            // tasting tags), so keep it when it has real content; the fresh
            // entry covers snapshots that predate the blob AND snapshots
            // holding only BagCard's `{"link":…}` backfill artifact.
            const QString histBlob = h.value("beanBaseData").toString();
            row["beanBaseData"] = blobIsEffectivelyEmpty(histBlob) ? entryJson : histBlob;
            row["lastUsedEpoch"] = h.value("lastUsedEpoch");
            row["tier"] = static_cast<int>(Tier::HistoryCanonical);
            row["sources"] = QStringLiteral("beanbase+history");
            tier1.append(row);
        } else {
            row["beanBaseData"] = entryJson;
            row["tier"] = static_cast<int>(Tier::CanonicalOnly);
            row["sources"] = QStringLiteral("beanbase");
            canonicalOnly.append(row);
        }
    }

    // Remaining history entries: absorbed by inventory, else HistoryLinked / HistoryFreeText.
    for (qsizetype i = 0; i < historyEntries.size(); i++) {
        if (histConsumed[i])
            continue;
        QVariantMap h = historyEntries[i].toMap();
        if (!matchesQuery(h, query))
            continue;
        const QString canonicalId = h.value("beanBaseId").toString();
        const QString nameKey = BagJoin::identityKey(h.value("roasterName").toString(),
                                                     h.value("coffeeName").toString());
        if ((!canonicalId.isEmpty() && invByCanonicalId.contains(canonicalId))
            || invByName.contains(nameKey))
            continue;  // absorbed into the bag's Tier 0 row
        h["bagId"] = -1;
        h["tier"] = static_cast<int>(canonicalId.isEmpty() ? Tier::HistoryFreeText
                                                            : Tier::HistoryLinked);
        h["sources"] = QStringLiteral("history");
        historyOnly.append(h);
    }

    // Within-tier ordering: MRU for everything history-backed; canonical-only
    // keeps the API's relevance order. Linked history before free-text.
    auto byEpochDesc = [](const QVariant& a, const QVariant& b) {
        return a.toMap().value("lastUsedEpoch").toLongLong()
             > b.toMap().value("lastUsedEpoch").toLongLong();
    };
    std::stable_sort(tier0.begin(), tier0.end(), byEpochDesc);
    std::stable_sort(tier1.begin(), tier1.end(), byEpochDesc);
    std::stable_sort(historyOnly.begin(), historyOnly.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap ma = a.toMap(), mb = b.toMap();
        const auto ta = static_cast<Tier>(ma.value("tier").toInt());
        const auto tb = static_cast<Tier>(mb.value("tier").toInt());
        if (ta != tb)
            return ta < tb;  // HistoryLinked before HistoryFreeText
        return ma.value("lastUsedEpoch").toLongLong() > mb.value("lastUsedEpoch").toLongLong();
    });

    const QVariantList merged = tier0 + tier1 + historyOnly + canonicalOnly;
#ifndef QT_NO_DEBUG
    // A positive bagId must only ever ride on a Tier::Inventory row: inventory
    // rows mirror the bag's id into "bagId" above, every other lane sets it to
    // -1 by construction.
    for (const QVariant& v : merged) {
        const QVariantMap m = v.toMap();
        const auto tier = static_cast<Tier>(m.value("tier").toInt());
        const qint64 bagId = m.value("bagId", -1).toLongLong();
        Q_ASSERT(bagIdInvariantHolds(tier, bagId));
    }
#endif
    return merged;
}

QVariantList UnifiedBeanSearchModel::inventoryForKind(const QVariantList& inventory,
                                                     const QString& kind)
{
    if (kind != QLatin1String("tea"))
        return inventory;
    QVariantList filtered;
    for (const QVariant& value : inventory) {
        if (value.toMap().value(QStringLiteral("kind")).toString() == QLatin1String("tea"))
            filtered.append(value);
    }
    return filtered;
}

QString UnifiedBeanSearchModel::rowLink(const QVariantMap& row)
{
    const QString blob = row.value(QStringLiteral("beanBaseData")).toString();
    if (blob.isEmpty())
        return {};
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    return obj.value(QStringLiteral("link")).toString().trimmed();
}

// Ordering rank for a link state. "unknown" ranks with "live" on purpose: a
// row whose probe has not answered must not sink before anything is known
// about it, and a row that later proves worse only ever moves down.
int UnifiedBeanSearchModel::linkStateRank(const QString& state)
{
    if (state == QLatin1String("archived"))
        return 1;
    if (state == QLatin1String("none"))
        return 2;
    return 0;  // "live" and "unknown"
}

QVariantList UnifiedBeanSearchModel::orderByLinkState(const QVariantList& rows,
                                                      const QHash<QString, QString>& stateByUrl)
{
    // Stable, so the tier-and-recency order mergeLanes produced survives
    // untouched wherever link state does not separate two rows.
    QVariantList out = rows;
    std::stable_sort(out.begin(), out.end(), [&stateByUrl](const QVariant& a, const QVariant& b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const int tierA = ma.value(QStringLiteral("tier")).toInt();
        const int tierB = mb.value(QStringLiteral("tier")).toInt();
        if (tierA != tierB)
            return tierA < tierB;  // link state orders WITHIN a tier, never across
        const QString linkA = rowLink(ma);
        const QString linkB = rowLink(mb);
        const QString stateA = linkA.isEmpty() ? QStringLiteral("none")
                                               : stateByUrl.value(linkA, QStringLiteral("unknown"));
        const QString stateB = linkB.isEmpty() ? QStringLiteral("none")
                                               : stateByUrl.value(linkB, QStringLiteral("unknown"));
        return linkStateRank(stateA) < linkStateRank(stateB);
    });
    return out;
}
