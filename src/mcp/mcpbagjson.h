#pragma once

#include <QJsonObject>

struct CoffeeBag;
class Settings;

// A coffee bag as MCP sends it, wherever it appears: the bag tool, and (as a
// selection of these keys) a recipe's linked bag.
namespace McpBagJson {

QJsonObject bagToJson(const CoffeeBag& bag, Settings* settings);

} // namespace McpBagJson
