#include "recipepromotion.h"

#include "core/diagnosticlogging.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace RecipePromotion {

QVariantMap fieldsFromShot(const QVariantMap& shot, const QJsonObject& selectedSteam)
{
    QVariantMap fields{
        {"profileTitle", shot.value("profileName").toString()},
        {"profileJson", shot.value("profileJson").toString()},
        {"bagId", qMax<qint64>(shot.value("bagId").toLongLong(), 0)},
        {"equipmentId", qMax<qint64>(shot.value("equipmentId").toLongLong(), 0)},
        {"doseG", shot.value("doseWeightG").toDouble()},
        {"grindPinned", shot.value("grinderSetting").toString()},
        {"rpmPinned", shot.value("rpm").toLongLong()},
        // No current-settings stand-in: that would turn a shot pulled while an
        // Americano recipe is active into an Americano.
        {"hotWaterJson", shot.value("hotWaterJson").toString()},
        {"createdFromShotId", shot.value("id").toLongLong()},
    };

    QString steam = shot.value("steamJson").toString();
    if (steam.isEmpty() && !selectedSteam.isEmpty())
        steam = QString::fromUtf8(QJsonDocument(selectedSteam).toJson(QJsonDocument::Compact));
    fields.insert("steamJson", steam);

    // The shot's own anchor, never a ratio worked out from target / dose: the dose is
    // editable after the shot. An imported shot has only its target.
    const QString yieldMode = shot.value("yieldMode").toString();
    const double targetG = shot.value("targetWeightG").toDouble();
    if (yieldMode == QLatin1String("ratio") || yieldMode == QLatin1String("absolute")) {
        fields.insert("yieldMode", yieldMode);
        fields.insert("yieldValue", shot.value("yieldAnchorValue").toDouble());
    } else {
        fields.insert("yieldMode", targetG > 0 ? QStringLiteral("absolute") : QStringLiteral("none"));
        fields.insert("yieldValue", targetG);
    }

    // The shot records an absolute temperature, set against its own copy of the profile;
    // a recipe stores the difference.
    double offsetC = 0;
    if (const double shotC = shot.value("temperatureOverrideC").toDouble(); shotC > 0) {
        // Stored as text in some profiles and as a number in others.
        const double profileC = QJsonDocument::fromJson(shot.value("profileJson").toString().toUtf8())
                                    .object().value("espresso_temperature").toVariant().toDouble();
        if (profileC <= 0)
            DIAG_WARN(RECIPES, "RecipePromotion") << "shot" << shot.value("id").toLongLong()
                << "has a temperature but its profile has none - dropping it from the recipe";
        else if (qAbs(shotC - profileC) >= 0.05)
            offsetC = shotC - profileC;
    }
    fields.insert("tempOffsetC", offsetC);
    return fields;
}

} // namespace RecipePromotion
