#pragma once

#include <QJsonObject>
#include <QVariantMap>

struct CoffeeBag;

// A coffee bag as MCP sends it, wherever it appears: the bag tool, and (as a
// selection of these keys) a recipe's linked bag.
namespace McpBagJson {

QJsonObject bagToJson(const CoffeeBag& bag, qint64 activeBagId);

// Adds yieldG or yieldRatio to a bag's or recipe's fields as the stored value and its mode, so
// either replaces the other; 0 clears. Returns why not, when `args` carries both.
QString addYield(const QJsonObject& args, QVariantMap* fields);

} // namespace McpBagJson
