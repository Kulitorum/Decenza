#pragma once

#include <QMetaType>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <cmath>
#include <limits>
#include <utility>
#include "wateramount.h"

// Portable recipe-editor field schema shared by native storage and the QtRO
// facade. Keep presentation-only and inventory aggregates out of this list.
namespace RecipeEditFields {

inline bool hotWaterActive(const QString& hotWaterJson)
{
    if (hotWaterJson.isEmpty())
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(hotWaterJson.toUtf8());
    return doc.isObject() && doc.object().value(QStringLiteral("hasWater")).toBool();
}

// True when an active block names a vessel other than the live one. A block
// that is off, or on with no vessel picked yet, owns no choice and never diverges.
inline bool waterVesselDiverged(const QJsonObject& hotWater, const QString& liveVesselName)
{
    const QString vessel = hotWater.value(QStringLiteral("vesselName")).toString();
    return hotWater.value(QStringLiteral("hasWater")).toBool() && !vessel.trimmed().isEmpty()
        && vessel.compare(liveVesselName, Qt::CaseInsensitive) != 0;
}

inline bool milkActive(const QString& steamJson)
{
    if (steamJson.isEmpty())
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(steamJson.toUtf8());
    return doc.isObject() && doc.object().value(QStringLiteral("hasMilk")).toBool();
}

// Whether a recipe brews as one two-step drink, and which step leads
// (recipe-drink-sequence): a profile, active hot water and no milk; the block
// order picks the steps. Read from the blocks, never drinkType, so the label
// (drinkType) and the machine cannot disagree.
enum class DrinkSequence { None, WaterAfter, WaterBefore };

inline DrinkSequence drinkSequence(const QString& profileTitle, const QString& steamJson,
                                   const QString& hotWaterJson)
{
    if (profileTitle.trimmed().isEmpty() || !hotWaterActive(hotWaterJson) || milkActive(steamJson))
        return DrinkSequence::None;
    return QJsonDocument::fromJson(hotWaterJson.toUtf8()).object()
                   .value(QStringLiteral("order")).toString() == QLatin1String("before")
        ? DrinkSequence::WaterBefore
        : DrinkSequence::WaterAfter;
}

// The same, from a recipe's raw fields (Recipe::toVariantMap, the active-recipe cache).
inline DrinkSequence drinkSequence(const QVariantMap& recipe)
{
    return drinkSequence(recipe.value(QStringLiteral("profileTitle")).toString(),
                         recipe.value(QStringLiteral("steamJson")).toString(),
                         recipe.value(QStringLiteral("hotWaterJson")).toString());
}

// The drink a recipe's profile and blocks make. The embedded profile's beverage type wins over
// `installedBeverageType`, its installed profile's.
inline QString drinkType(const QVariantMap& recipe, const QString& installedBeverageType)
{
    const QString title = recipe.value(QStringLiteral("profileTitle")).toString();
    const QString steam = recipe.value(QStringLiteral("steamJson")).toString();
    const QString hotWater = recipe.value(QStringLiteral("hotWaterJson")).toString();
    const QString embedded = QJsonDocument::fromJson(recipe.value(QStringLiteral("profileJson")).toString().toUtf8())
                                 .object().value(QStringLiteral("beverage_type")).toString();
    const QString beverage = (embedded.isEmpty() ? installedBeverageType : embedded).trimmed().toLower();
    const bool water = hotWaterActive(hotWater);

    if (title.trimmed().isEmpty() && water)
        return QStringLiteral("tea_hotwater");
    if (beverage == QLatin1String("tea_portafilter"))
        return QStringLiteral("tea");
    if (milkActive(steam))
        return water ? QStringLiteral("latte_hotwater") : QStringLiteral("latte");
    if (water)
        return drinkSequence(title, steam, hotWater) == DrinkSequence::WaterBefore
            ? QStringLiteral("long_black") : QStringLiteral("americano");
    if (beverage == QLatin1String("filter") || beverage == QLatin1String("pourover"))
        return QStringLiteral("filter");
    return QStringLiteral("espresso");
}

inline QString waterError(const QString& profileTitle, const QString& hotWaterJson)
{
    return WaterAmount::definitionError(QJsonDocument::fromJson(hotWaterJson.toUtf8()).object(),
                                        !profileTitle.trimmed().isEmpty());
}

inline bool saveValidationPasses(const QString& name, const QString& profileTitle,
                                 const QString& hotWaterJson)
{
    return !name.trimmed().isEmpty()
        && (!profileTitle.trimmed().isEmpty() || hotWaterActive(hotWaterJson))
        && waterError(profileTitle, hotWaterJson).isEmpty();
}

inline const QStringList& keys()
{
    static const QStringList value{
        QStringLiteral("name"), QStringLiteral("profileTitle"),
        QStringLiteral("profileJson"), QStringLiteral("drinkType"),
        QStringLiteral("bagId"),
        QStringLiteral("equipmentId"), QStringLiteral("doseG"),
        QStringLiteral("yieldValue"), QStringLiteral("yieldMode"),
        QStringLiteral("tempOffsetC"), QStringLiteral("grindPinned"),
        QStringLiteral("rpmPinned"), QStringLiteral("steamJson"),
        QStringLiteral("hotWaterJson"), QStringLiteral("archived")
    };
    return value;
}

// Bean keys a recipe no longer accepts (recipes-link-bag-only): its bean is
// its bag. Writers that send one get an error naming it, not a silent drop.
inline const QStringList& retiredBeanKeys()
{
    static const QStringList value{QStringLiteral("beanBaseId"), QStringLiteral("roasterName"),
                                   QStringLiteral("coffeeName")};
    return value;
}

inline QString retiredBeanKeyError(const QVariantMap& fields)
{
    QStringList present;
    for (const QString& key : retiredBeanKeys()) {
        if (fields.contains(key))
            present.append(QLatin1Char('\'') + key + QLatin1Char('\''));
    }
    if (present.isEmpty())
        return {};
    return QStringLiteral("%1 %2: a recipe's bean is its bag. "
                          "Pass bagId (list or create a bag first).")
        .arg(present.join(QStringLiteral(", ")),
             present.size() == 1 ? QStringLiteral("is no longer a recipe field")
                                 : QStringLiteral("are no longer recipe fields"));
}

inline bool integerValue(const QVariant& value, qint64* out)
{
    const int type = value.metaType().id();
    if (type == QMetaType::LongLong || type == QMetaType::Int
        || type == QMetaType::Short || type == QMetaType::Char) {
        *out = value.toLongLong();
        return true;
    }
    if (type == QMetaType::ULongLong || type == QMetaType::UInt
        || type == QMetaType::UShort || type == QMetaType::UChar) {
        const qulonglong number = value.toULongLong();
        if (number > static_cast<qulonglong>(std::numeric_limits<qint64>::max()))
            return false;
        *out = static_cast<qint64>(number);
        return true;
    }
    // JSON and QML JavaScript numbers are doubles. Accept only exact safe
    // integers; silently rounding an id would guard a different row.
    if (type == QMetaType::Double || type == QMetaType::Float) {
        const double number = value.toDouble();
        constexpr double safeInteger = 9007199254740991.0;
        if (!std::isfinite(number) || std::trunc(number) != number
            || std::abs(number) > safeInteger)
            return false;
        *out = static_cast<qint64>(number);
        return true;
    }
    return false;
}

inline bool doubleValue(const QVariant& value, double* out)
{
    const int type = value.metaType().id();
    if (type != QMetaType::Double && type != QMetaType::Float
        && type != QMetaType::LongLong && type != QMetaType::Int
        && type != QMetaType::Short && type != QMetaType::Char
        && type != QMetaType::ULongLong && type != QMetaType::UInt
        && type != QMetaType::UShort && type != QMetaType::UChar)
        return false;
    *out = value.toDouble();
    return std::isfinite(*out);
}

inline bool projectSnapshot(const QVariantMap& raw, QVariantMap* snapshot)
{
    if (!snapshot)
        return false;
    QVariantMap normalized;
    for (const QString& key : keys()) {
        const auto it = raw.constFind(key);
        if (it == raw.cend())
            return false;
        if (key == QLatin1String("bagId") || key == QLatin1String("equipmentId")
            || key == QLatin1String("rpmPinned")) {
            qint64 value = 0;
            if (!integerValue(it.value(), &value))
                return false;
            normalized.insert(key, QVariant::fromValue(value));
        } else if (key == QLatin1String("doseG") || key == QLatin1String("yieldValue")
                   || key == QLatin1String("tempOffsetC")) {
            double value = 0.0;
            if (!doubleValue(it.value(), &value))
                return false;
            normalized.insert(key, value);
        } else if (key == QLatin1String("archived")) {
            if (it->metaType().id() != QMetaType::Bool)
                return false;
            normalized.insert(key, it.value());
        } else {
            if (it->metaType().id() != QMetaType::QString)
                return false;
            normalized.insert(key, it.value());
        }
    }
    *snapshot = std::move(normalized);
    return true;
}

// Storage writes require the complete editable-row snapshot. The projection
// helper also accepts inventory maps with extra read-only fields for clients.
inline bool hasExactSnapshot(const QVariantMap& raw, QVariantMap* snapshot)
{
    return raw.size() == keys().size() && projectSnapshot(raw, snapshot);
}

} // namespace RecipeEditFields
