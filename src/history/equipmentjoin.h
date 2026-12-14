#pragma once

#include "shotprojection.h"

#include <QList>
#include <QSqlQuery>
#include <QString>
#include <QVariantMap>

// Tracking a new component is one row in `columns()`.
//
// The consumer is `loadRecentShotsByKbIdStatic`. A query that needs only the
// package NAME (`requestAutoFavorites`) joins `equipment_packages` alone and is
// not a copy of this.
namespace EquipmentJoin {

struct Column {
    const char* expr;   // relative to the joins below
    const char* alias;
    const char* field;  // ShotProjection field name, "" when it has none
};

inline const QList<Column>& columns()
{
    static const QList<Column> cols = {
        { "eg.brand",                             "grinder_brand", "grinderBrand" },
        { "eg.model",                             "grinder_model", "grinderModel" },
        { "json_extract(eg.attrs, '$.burrs')",    "grinder_burrs", "grinderBurrs" },
        { "eb.brand",                             "basket_brand",  "basketBrand" },
        { "eb.model",                             "basket_model",  "basketModel" },
        // Puck prep has no brand — its flags ride in the item's model column as
        // a comma list ("puckScreen,rdt,shaker").
        { "epp.model",                            "puck_prep",     "puckPrep" },
        // Kept for callers that report the package, the joins being paid for.
        { "ep.name",                              "equipment_name", "" },
    };
    return cols;
}

inline QString selectList()
{
    QStringList parts;
    for (const Column& c : columns())
        parts << QStringLiteral("%1 AS %2").arg(QLatin1String(c.expr), QLatin1String(c.alias));
    return parts.join(QStringLiteral(", "));
}

inline QString joins(const QString& shotAlias = QStringLiteral("s"))
{
    return QStringLiteral(
        " LEFT JOIN equipment_items eg ON eg.package_id = %1.equipment_id AND eg.kind = 'grinder'"
        " LEFT JOIN equipment_items eb ON eb.package_id = %1.equipment_id AND eb.kind = 'basket'"
        " LEFT JOIN equipment_items epp ON epp.package_id = %1.equipment_id AND epp.kind = 'puckprep'"
        " LEFT JOIN equipment_packages ep ON ep.id = %1.equipment_id"
    ).arg(shotAlias);
}

// Keyed by ShotProjection field names so ShotProjection::fromVariantMap picks them up.
inline void readInto(const QSqlQuery& query, QVariantMap& shot)
{
    for (const Column& c : columns()) {
        if (*c.field)
            shot[QLatin1String(c.field)] = query.value(QLatin1String(c.alias)).toString();
    }
}

} // namespace EquipmentJoin
