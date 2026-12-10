#pragma once

#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include "history/bagid.h"

class QSqlDatabase;

// Ranking and merge rules for the Change Beans search (bean-bag-inventory):
// one ranked list merging three lanes — inventory bags, Visualizer canonical
// autocomplete, and distinct coffees from the local shot history. Stateless;
// NativeBeanSearchServiceSource owns the queries and the link probes.
//
// Ranked by the Tier enum below (lower = better). Manual entry is a static
// QML row, not a result row.
//
// Merge rules: a history/canonical result matching an inventory bag (on
// beanBaseId or case-insensitive roaster+name) is absorbed into the bag's
// Tier 0 row — the dialog never offers to re-create a coffee already in
// inventory. Within history, the same coffee linked and unlinked (shots
// before/after canonical linking) collapses to one entry.
class UnifiedBeanSearchModel {
public:
    UnifiedBeanSearchModel() = delete;

    // Search-result tier — the core ranking invariant (lower = better).
    // orderByLinkState() re-sorts by this number, so the values ARE the order.
    // Carried as the integer "tier" key of each row; ChangeBeansDialog.qml
    // compares against Inventory == 0, so that one must not move.
    enum class Tier {
        Inventory       = 0,  // In inventory — selecting applies immediately, no details form
        HistoryCanonical = 1, // History + canonical, merged (grinder/dose from history, attrs from Bean Base)
        HistoryLinked   = 2,  // History with a canonical link, unabsorbed
        HistoryFreeText = 3,  // History free text only — a coffee the user named, above Bean Base (#1993)
        CanonicalOnly   = 4,  // Bean Base autocomplete only
    };

    // A real (set) bag id is exclusive to Inventory-tier rows (every other
    // tier carries bagId == -1). Expressed in enum terms so mergeLanes and the
    // tests can assert it directly. Shares the bag-id threshold with
    // bagIdIsSet() so the two can't drift.
    static constexpr bool bagIdInvariantHolds(Tier tier, qint64 bagId) {
        return !bagIdIsSet(bagId) || tier == Tier::Inventory;
    }

    // Distinct coffees from the shot history, newest first, capped at
    // `limit`. Grouped on the Bean Base id, else BagJoin's identity key, with a C++
    // post-merge of linked+unlinked duplicates.
    static QVariantList queryHistoryStatic(QSqlDatabase& db, const QString& filter, int limit = 50,
                                           const QString& kind = QString());

    // Pure merge of the three lanes into the ranked result list. Each entry is
    // a QVariantMap with the CoffeeBag-shaped keys plus tier, sources, bagId
    // and detail.
    static QVariantList mergeLanes(const QVariantList& inventoryBags,
                                   const QVariantList& canonicalResults,
                                   const QVariantList& historyEntries,
                                   const QString& query);

    // Tea searches retain only known tea bags; the default inventory scope
    // preserves the existing unfiltered coffee/legacy behavior.
    static QVariantList inventoryForKind(const QVariantList& inventory, const QString& kind);

    // Within-tier ordering by link usefulness: live first, archived next, no
    // usable link last. Stable, so mergeLanes' tier-and-recency order survives
    // wherever link state does not separate two rows, and link state never
    // moves a row across tiers. Pure: the states come in as a map.
    static QVariantList orderByLinkState(const QVariantList& rows,
                                         const QHash<QString, QString>& stateByUrl);

    // The product URL carried in a row's beanBaseData blob; empty when it has
    // none.
    static QString rowLink(const QVariantMap& row);
    static int linkStateRank(const QString& state);
};
