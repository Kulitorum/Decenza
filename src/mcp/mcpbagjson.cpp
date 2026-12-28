#include "mcpbagjson.h"

#include "../core/yieldspec.h"
#include "../history/coffeebagstorage.h"

#include <QJsonDocument>

namespace McpBagJson {

QJsonObject bagToJson(const CoffeeBag& bag, qint64 activeBagId)
{
    QJsonObject obj;
    obj["bagId"] = bag.id;
    obj["roasterName"] = bag.roasterName;
    obj["coffeeName"] = bag.coffeeName;
    if (!bag.beanBaseId.isEmpty()) obj["beanBaseId"] = bag.beanBaseId;
    // kind is creation-time identity ("coffee" | "tea"; empty rows read
    // as coffee), never editable via action=update.
    obj["kind"] = bag.isTea() ? QStringLiteral("tea") : QStringLiteral("coffee");
    if (bag.isTea()) {
        // Absent keys = the vendor stated nothing.
        const TeaBrewingData tea = CoffeeBag::teaBrewingFromBlob(bag.beanBaseData);
        if (!tea.teaType.isEmpty()) obj["teaType"] = tea.teaType;
        if (tea.brewTempC > 0) obj["brewTemperatureC"] = tea.brewTempC;
        if (tea.leafGramsPer100Ml > 0) obj["leafGramsPer100Ml"] = tea.leafGramsPer100Ml;
        if (!tea.steepTime.isEmpty()) obj["steepTime"] = tea.steepTime;
    }
    if (!bag.roastDate.isEmpty()) obj["roastDate"] = bag.roastDate;
    if (!bag.roastLevel.isEmpty()) obj["roastLevel"] = bag.roastLevel;
    if (!bag.frozenDate.isEmpty()) obj["frozenDate"] = bag.frozenDate;
    if (!bag.defrostDate.isEmpty()) obj["defrostDate"] = bag.defrostDate;
    if (!bag.storageHint.isEmpty()) obj["storageHint"] = bag.storageHint;
    if (!bag.openedDate.isEmpty()) obj["openedDate"] = bag.openedDate;
    if (!bag.notes.isEmpty()) obj["notes"] = bag.notes;
    obj["inInventory"] = bag.inInventory;
    if (bag.doseWeightG > 0) obj["doseWeightG"] = bag.doseWeightG;
    // Yield spec (add-yield-ratio-anchor): sparse, mutually exclusive
    // keys — grams for an absolute anchor, a dose multiplier for a
    // ratio; mode "none" emits neither.
    if (bag.yieldMode == QLatin1String("absolute") && bag.yieldValue > 0)
        obj["yieldG"] = bag.yieldValue;
    else if (bag.yieldMode == QLatin1String("ratio") && bag.yieldValue > 0)
        obj["yieldRatio"] = bag.yieldValue;
    if (!bag.beanBaseData.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(bag.beanBaseData.toUtf8());
        if (doc.isObject())
            obj["beanBase"] = doc.object();
    }
    obj["isActive"] = bag.id == activeBagId;
    return obj;
}

QString addYield(const QJsonObject& args, QVariantMap* fields)
{
    const bool ratio = args.contains("yieldRatio");
    if (!ratio && !args.contains("yieldG"))
        return {};
    if (ratio && args.contains("yieldG"))
        return QStringLiteral("Send yieldG or yieldRatio, not both: only one of them is kept");
    const double value = args[ratio ? "yieldRatio" : "yieldG"].toDouble();
    const QString mode = value <= 0 ? YieldSpec::modeNone() : ratio ? YieldSpec::modeRatio() : YieldSpec::modeAbsolute();
    fields->insert("yieldValue", YieldSpec::clampValue(mode, value));
    fields->insert("yieldMode", mode);
    return {};
}

} // namespace McpBagJson
