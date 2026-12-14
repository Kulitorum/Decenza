#pragma once

#include <QString>
#include <QVariantMap>
#include <optional>

struct ShotRecord;

// Turns a ShotRecord into the fields RecipeStorage::requestCreateRecipe expects.
namespace RecipePromotion {

// hasMilkOverride: unset = leave the shot's steam snapshot's hasMilk as-is;
// set = stamp it onto the (possibly-fallback) steam block. fallbackSteamJson
// is used verbatim when the shot predates steam snapshots (record.steamJson
// empty) — typically MainController::currentSteamSpecJson().
QVariantMap fieldsFromShotRecord(const ShotRecord& record, const QString& name,
                                  std::optional<bool> hasMilkOverride,
                                  const QString& fallbackSteamJson);

} // namespace RecipePromotion
