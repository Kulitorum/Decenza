#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QVector>

// The steam and hot-water blocks of a recipe or shot. A stored block keeps its preset's field
// names and units, so it round-trips through the preset; the tools use the preset tool's.
namespace McpDrinkBlocks {

struct Field {
    const char* stored;
    const char* shown;
    double scale = 1.0;
};
using Fields = QVector<Field>;

inline const Fields kSteam{{"flow", "flowMlPerSec", 100}, {"secondsPerGram", "secPerGramMilk"}};
inline const Fields kHotWater{{"volume", "volumeMl"}, {"flowRate", "flowMlPerSec", 10}};

inline QString toStored(QJsonObject block, const Fields& fields)
{
    for (const Field& field : fields)
        if (const QJsonValue value = block.take(QLatin1String(field.shown)); value.isDouble())
            block[QLatin1String(field.stored)] = field.scale == 1.0 ? value : QJsonValue(qRound(value.toDouble() * field.scale));
    return QString::fromUtf8(QJsonDocument(block).toJson(QJsonDocument::Compact));
}

inline QJsonObject toShown(const QString& stored, const Fields& fields)
{
    QJsonObject block = QJsonDocument::fromJson(stored.toUtf8()).object();
    for (const Field& field : fields)
        if (const QJsonValue value = block.take(QLatin1String(field.stored)); value.isDouble())
            block[QLatin1String(field.shown)] = value.toDouble() / field.scale;
    if (block["temperatureC"].toDouble() <= 0)
        block.remove("temperatureC");  // 0 is unset
    return block;
}

// Adds each block that is not empty.
inline void addTo(QJsonObject& o, const QString& steamJson, const QString& hotWaterJson)
{
    if (const QJsonObject steam = toShown(steamJson, kSteam); !steam.isEmpty())
        o["steam"] = steam;
    if (const QJsonObject water = toShown(hotWaterJson, kHotWater); !water.isEmpty())
        o["hotWater"] = water;
}

} // namespace McpDrinkBlocks
