#pragma once

#include <QVariantMap>

class QJsonObject;

namespace RecipePromotion {

// The recipe fields a shot (ShotProjection::toVariantMap) gives, all but the name.
// `selectedSteam` stands in for a shot older than steam snapshots.
QVariantMap fieldsFromShot(const QVariantMap& shot, const QJsonObject& selectedSteam);

} // namespace RecipePromotion
