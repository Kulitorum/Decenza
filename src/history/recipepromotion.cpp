#include "core/diagnosticlogging.h"
#include "recipepromotion.h"

#include "shothistory_types.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QDebug>

namespace RecipePromotion {

QVariantMap fieldsFromShotRecord(const ShotRecord& record, const QString& name,
                                  std::optional<bool> hasMilkOverride,
                                  const QString& fallbackSteamJson) {
    QString steamJson = !record.steamJson.isEmpty() ? record.steamJson : fallbackSteamJson;
    if (hasMilkOverride.has_value() && !*hasMilkOverride) {
        // A shot's ambient steam snapshot is not an espresso ingredient.
        steamJson.clear();
    } else if (hasMilkOverride.has_value() && !steamJson.isEmpty()) {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(steamJson.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            DIAG_WARN(RECIPES, "RecipePromotion") << "fieldsFromShotRecord: malformed steamJson for shot"
                       << record.summary.id << "-" << parseError.errorString()
                       << "- other steam fields (e.g. milkWeightG) will be dropped";
        }
        QJsonObject steam = doc.object();
        steam["hasMilk"] = *hasMilkOverride;
        steamJson = QString::fromUtf8(QJsonDocument(steam).toJson(QJsonDocument::Compact));
    } else if (hasMilkOverride.has_value() && steamJson.isEmpty()) {
        steamJson = QString::fromUtf8(QJsonDocument(
            QJsonObject{{"hasMilk", *hasMilkOverride}}).toJson(QJsonDocument::Compact));
    } else if (!hasMilkOverride.has_value() && !steamJson.isEmpty()) {
        const auto steam = QJsonDocument::fromJson(steamJson.toUtf8()).object();
        if (!steam.value(QStringLiteral("hasMilk")).toBool())
            steamJson.clear();
    }

    QVariantMap fields;
    fields.insert("name", name);
    fields.insert("profileTitle", record.summary.profileName);
    fields.insert("profileJson", record.profileJson);
    fields.insert("bagId", record.bagId > 0 ? record.bagId : 0);
    fields.insert("equipmentId", record.equipmentId);
    fields.insert("doseG", record.summary.doseWeight);
    // Promotion COPIES the shot's yield anchor — mode and value — never
    // reconstructing a ratio from target ÷ dose (add-yield-ratio-anchor).
    // dose_weight is post-shot editable; a corrected dose would mint a ratio
    // nobody chose.
    if (record.yieldMode == QLatin1String("ratio")
        || record.yieldMode == QLatin1String("absolute")) {
        fields.insert("yieldValue", record.yieldAnchorValue);
        fields.insert("yieldMode", record.yieldMode);
    } else if (record.targetWeight > 0) {
        // No recorded anchor (external import).
        fields.insert("yieldValue", record.targetWeight);
        fields.insert("yieldMode", QStringLiteral("absolute"));
    } else {
        fields.insert("yieldMode", QStringLiteral("none"));
    }
    // The shot's temperature override is a frozen ABSOLUTE; the recipe stores
    // a SIGNED OFFSET against its profile (recipe-relative-temp-offset).
    // Convert against the shot's own profile snapshot, which is what the
    // override was relative to.
    double tempOffsetC = 0;
    if (record.temperatureOverride > 0 && !record.profileJson.isEmpty()) {
        const QJsonObject profile =
            QJsonDocument::fromJson(record.profileJson.toUtf8()).object();
        double profileTemp = profile.value(QStringLiteral("espresso_temperature"))
                                 .toString().toDouble();
        if (profileTemp <= 0)
            profileTemp = profile.value(QStringLiteral("espresso_temperature")).toDouble();
        if (profileTemp > 0) {
            tempOffsetC = record.temperatureOverride - profileTemp;
            if (qAbs(tempOffsetC) < 0.05)
                tempOffsetC = 0;
        } else {
            DIAG_WARN(RECIPES, "RecipePromotion") << "shot" << record.summary.id
                       << "has a temperature override but its profile snapshot has no"
                          " espresso_temperature - dropping the temperature pin";
        }
    }
    fields.insert("tempOffsetC", tempOffsetC);
    fields.insert("grindPinned", record.grinderSetting);
    fields.insert("rpmPinned", record.rpm);
    fields.insert("steamJson", steamJson);
    // Hot water carries verbatim from the shot snapshot only — NO
    // current-settings fallback, which would turn a shot pulled while an
    // Americano recipe is active into an Americano.
    fields.insert("hotWaterJson", record.hotWaterJson);
    fields.insert("createdFromShotId", record.summary.id);
    return fields;
}

} // namespace RecipePromotion
