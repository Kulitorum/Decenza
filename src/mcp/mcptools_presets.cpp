// MCP tool for the steam pitcher, water vessel and flush presets: thin calls to the services the
// Steam, Hot Water and Flush pages use.

#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../core/settings_brew.h"
#include "../core/steamcalculations.h"
#include "../machine/machinestate.h"
#include "../network/steameditrequest.h"
#include "../profile/temperatureranges.h"
#include "rep_machinecontrolservice_source.h"
#include "rep_recipecontextservice_source.h"
#include "rep_steamservice_source.h"

#include <QJsonArray>
#include <cmath>

namespace {

// `stored` = argument × scale. A steam pitcher is edited one value at a time, by `steamOperation`.
struct Field {
    const char* argument;
    const char* stored;
    double scale = 1.0;
    const char* steamOperation = nullptr;
    const char* steamField = nullptr;
};

struct Kind {
    QString name;
    QString domain;  // RecipeContext's; empty for steam pitchers, which SteamService keeps
    QString selectOperation;
    QVector<Field> fields;
    QString limits;
};

const QVector<Kind>& kinds()
{
    static const QVector<Kind> all{
        {"steam_pitcher", {}, "select-steam-pitcher",
         {{"name", "name", 1, "rename-preset", "newName"},
          {"durationSec", "duration", 1, "set-preset-duration", "durationSec"},
          {"flowMlPerSec", "flow", 100, "set-preset-flow", "flow"},
          {"temperatureC", "temperature", 1, "set-preset-temperature", "temperatureC"},
          {"secPerGramMilk", "secondsPerGram", 1, "set-preset-seconds-per-gram", "value"},
          {"pitcherWeightG", "pitcherWeightG", 1, "set-pitcher-weight", "weightG"}},
         QStringLiteral("a name no other pitcher has, 1-%1 s, 0.4-2.5 mL/s in steps of 0.05, %2-%3 °C, "
                        "0-%4 s per gram of milk and an empty weight of 0-1000 g")
             .arg(SteamCalculations::MaximumSteamSeconds).arg(SteamTemperature::kMinC)
             .arg(SteamTemperature::kMaxC).arg(SteamCalculations::kMaxSecondsPerGram)},
        {"water_vessel", "waterVessel", "select-water-vessel",
         {{"name", "name"}, {"volumeMl", "volume"}, {"mode", "mode"},
          {"flowMlPerSec", "flowRate", 10}, {"temperatureC", "temperature"}},
         QStringLiteral("a name no other vessel has, 10-500 mL by weight or 10-255 by volume, 0.5-10 mL/s "
                        "and %1-%2 °C").arg(HotWaterTemperature::kMinC).arg(HotWaterTemperature::kMaxC)},
        {"flush", "flush", "select-flush-preset",
         {{"name", "name"}, {"durationSec", "seconds"}, {"flowMlPerSec", "flow"}},
         QStringLiteral("a name, 1-45 s and 2-10 mL/s")}};
    return all;
}

const Kind& kindOf(const QJsonObject& args)
{
    for (const Kind& kind : kinds())
        if (kind.name == args["kind"].toString())
            return kind;
    return kinds().first();  // the schema's enum has refused anything else
}

QVariantList presetsOf(const McpServices& services, const Kind& kind)
{
    return kind.domain.isEmpty() ? services.steam->steamPitcherPresets()
                                 : services.recipeContext->preferences().value(kind.domain + "Presets").toList();
}

int selectedIndex(const McpServices& services, const Kind& kind)
{
    if (kind.domain.isEmpty())
        return services.steam->selectedSteamPitcherDisplayIndex();
    return services.recipeContext->preferences()
        .value(kind.domain == "flush" ? "selectedFlushPreset" : "selectedWaterVessel").toInt();
}

QJsonObject toJson(const Kind& kind, const QVariantMap& preset)
{
    if (SettingsBrew::isHeaterOffPitcher(preset))
        return {{"name", SettingsBrew::heaterOffEnglishLabel()}, {"builtin", true}};
    QJsonObject o;
    for (const Field& field : kind.fields) {
        const QVariant value = preset.value(QLatin1String(field.stored));
        if (value.typeId() == QMetaType::QString)
            o[QLatin1String(field.argument)] = value.toString();
        else if (value.isValid())
            o[QLatin1String(field.argument)] = value.toDouble() / field.scale;
    }
    return o;
}

// The arguments as the services store them; an argument this kind does not have is an error.
QVariantMap storedFields(const Kind& kind, const QJsonObject& args, QString& error)
{
    QVariantMap stored;
    QStringList unknown = args.keys();
    for (const char* common : {"kind", "action", "index", "toIndex"})
        unknown.removeOne(QLatin1String(common));
    for (const Field& field : kind.fields) {
        const QJsonValue value = args[QLatin1String(field.argument)];
        if (unknown.removeOne(QLatin1String(field.argument)))
            stored.insert(QLatin1String(field.stored),
                          value.isString() ? QVariant(value.toString().trimmed())
                          : field.scale == 1.0 ? value.toVariant()
                                               : QVariant(int(std::lround(value.toDouble() * field.scale))));
    }
    if (!unknown.isEmpty())
        error = QStringLiteral("A %1 preset has no %2").arg(kind.name, unknown.join(QStringLiteral(", ")));
    return stored;
}

void answerPreset(const McpServices& services, const Kind& kind, int index, const McpRespond& respond)
{
    respond({{"success", true}, {"index", index},
             {"preset", toJson(kind, presetsOf(services, kind).value(index).toMap())},
             {"selectedIndex", selectedIndex(services, kind)}});
}

void selectPreset(const McpServices& services, const Kind& kind, int index, const McpRespond& respond)
{
    const QVariantMap preset = presetsOf(services, kind).value(index).toMap();
    mcpMachineControl(services.machineControl, services.machineState->controlContextId(), kind.selectOperation,
                      {{"index", index}, {"expectedPreset", preset}}, respond, [=](const QVariantMap&) {
        respond({{"success", true}, {"selectedIndex", index}, {"preset", toJson(kind, preset)}});
    });
}

// One Steam page edit, or why it was refused.
QString editPitcher(SteamStateSource* steam, const QString& operation, const QVariantMap& fields)
{
    const QVariantMap reply = steam->execute("steam-editor", {{"editorOperation", operation}, {"fields", fields}},
                                             steam->controlContextId() + ':' + steam->editorRevision());
    return reply.value("success").toBool() ? QString() : reply.value("message").toString();
}

// Every value is checked before the first is written, and the name goes first, as the one that can
// clash. `add` sends the name with the new pitcher instead.
QString editPitcherValues(const McpServices& services, const Kind& kind, int index, QString name,
                          const QVariantMap& stored, bool write)
{
    for (const Field& field : kind.fields) {
        if (!stored.contains(QLatin1String(field.stored)))
            continue;
        const QVariant value = stored.value(QLatin1String(field.stored));
        const QVariantMap fields{{"index", index}, {"expectedName", name}, {QLatin1String(field.steamField), value}};
        if (!SteamEditRequest::validateFields(field.steamOperation, QJsonObject::fromVariantMap(fields)).valid)
            return QStringLiteral("%1 is not a value a steam pitcher can have.").arg(QLatin1String(field.argument));
        if (!write)
            continue;
        if (const QString error = editPitcher(services.steam, field.steamOperation, fields); !error.isEmpty())
            return error;
        if (qstrcmp(field.stored, "name") == 0)
            name = value.toString();
    }
    return {};
}

void editPresets(const McpServices& services, const Kind& kind, const QString& operation,
                 const QVariantMap& fields, const McpRespond& respond, const std::function<void()>& done)
{
    RecipeContextStateSource* context = services.recipeContext;
    mcpCallService(context, &RecipeContextStateSource::presetEditCompleted,
        [=](const QString& requestId) {
            context->executePresetEdit(requestId, kind.domain, operation, fields, context->revision());
        },
        [=](const QString&, const QString&, bool success, quint64, const QVariantMap&, const QString&) {
            if (success)
                done();
            else
                respond({{"error", QStringLiteral("The %1 preset was not changed. It takes %2.")
                                       .arg(kind.name, kind.limits)}});
        });
}

void addPreset(const McpServices& services, const Kind& kind, QVariantMap stored, const McpRespond& respond)
{
    const int index = int(presetsOf(services, kind).size()) - (kind.domain.isEmpty() ? 1 : 0);
    if (kind.domain.isEmpty()) {
        const QString name = stored.take("name").toString();
        QString error = editPitcherValues(services, kind, index, name, stored, false);
        if (error.isEmpty())
            error = editPitcher(services.steam, "create-preset", {{"name", name}});
        if (error.isEmpty())
            error = editPitcherValues(services, kind, index, name, stored, true);
        if (error.isEmpty())
            selectPreset(services, kind, index, respond);
        else
            respond({{"error", QStringLiteral("%1 It takes %2.").arg(error, kind.limits)}});
        return;
    }
    const QVariantMap defaults = kind.domain == "flush"
        ? QVariantMap{{"flow", 6.0}, {"seconds", 5.0}}
        : QVariantMap{{"volume", 200}, {"mode", "weight"}, {"flowRate", 40},
                      {"temperature", services.recipeContext->preferences().value("waterTemperature")}};
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
        if (!stored.contains(it.key()))
            stored.insert(it.key(), it.value());
    editPresets(services, kind, "add", stored, respond, [=] { selectPreset(services, kind, index, respond); });
}

void updatePreset(const McpServices& services, const Kind& kind, int index, const QVariantMap& preset,
                  const QVariantMap& stored, const McpRespond& respond)
{
    const QString name = preset.value("name").toString();
    if (kind.domain.isEmpty()) {
        QString error = editPitcherValues(services, kind, index, name, stored, false);
        if (error.isEmpty())
            error = editPitcherValues(services, kind, index, name, stored, true);
        if (error.isEmpty())
            answerPreset(services, kind, index, respond);
        else
            respond({{"error", QStringLiteral("%1 It takes %2.").arg(error, kind.limits)}});
        return;
    }
    QVariantMap fields{{"index", index}, {"expectedName", name}};
    for (const Field& field : kind.fields) {
        const QLatin1String key(field.stored);
        fields.insert(key, stored.value(key, preset.value(key)));
    }
    // Committing also puts the values in use, as the pages do for the selected preset.
    editPresets(services, kind, index == selectedIndex(services, kind) ? "commit" : "update", fields, respond,
                [=] { answerPreset(services, kind, index, respond); });
}

using PresetHandler = std::function<void(const Kind&, int index, const QVariantMap& preset,
                                         const QVariantMap& stored, const QJsonObject& args, const McpRespond&)>;

// An action on one stored preset. "Heater off" holds no values, so it can only be selected.
McpToolAction presetAction(const McpServices& services, const QString& action, const QString& category,
                           const PresetHandler& run)
{
    return McpRegistryHelpers::asyncAction(action, category, [=](const QJsonObject& args, McpRespond respond) {
        const Kind& kind = kindOf(args);
        const QVariantList presets = presetsOf(services, kind);
        const int index = args["index"].toInt();
        QString error;
        const QVariantMap stored = storedFields(kind, args, error);
        const QVariantMap preset = presets.value(index).toMap();
        if (preset.isEmpty())
            error = QStringLiteral("index out of range");
        else if (SettingsBrew::isHeaterOffPitcher(preset) && action != "select")
            error = QStringLiteral("The built-in \"Heater off\" entry can only be selected");
        if (error.isEmpty())
            run(kind, index, preset, stored, args, respond);
        else
            respond({{"error", error}});
    });
}

} // namespace

void registerPresetsTools(McpToolRegistry* registry, const McpServices& services)
{
    QJsonArray kindNames;
    for (const Kind& kind : kinds())
        kindNames.append(kind.name);

    const QVector<McpToolAction> presetActions{
        McpRegistryHelpers::syncAction("list", "read", [services](const QJsonObject& args) -> QJsonObject {
            const Kind& kind = kindOf(args);
            QJsonArray presets;
            for (const QVariant& preset : presetsOf(services, kind))
                presets.append(toJson(kind, preset.toMap()));
            return {{"presets", presets}, {"count", presets.size()}, {"selectedIndex", selectedIndex(services, kind)}};
        }).needs({"kind"}),
        McpRegistryHelpers::asyncAction("add", "settings", [services](const QJsonObject& args, McpRespond respond) {
            QString error;
            const QVariantMap stored = storedFields(kindOf(args), args, error);
            if (error.isEmpty())
                addPreset(services, kindOf(args), stored, respond);
            else
                respond({{"error", error}});
        }).needs({"kind", "name"}),
        presetAction(services, "update", "settings",
            [services](const Kind& kind, int index, const QVariantMap& preset, const QVariantMap& stored,
                       const QJsonObject&, const McpRespond& respond) {
                updatePreset(services, kind, index, preset, stored, respond);
            }).needs({"kind", "index"}),
        presetAction(services, "move", "settings",
            [services](const Kind& kind, int index, const QVariantMap& preset, const QVariantMap&,
                       const QJsonObject& args, const McpRespond& respond) {
                const int to = args["toIndex"].toInt();
                const QVariantMap fields{{"fromIndex", index}, {"expectedFromName", preset.value("name")},
                                         {"toIndex", to},
                                         {"expectedToName", presetsOf(services, kind).value(to).toMap().value("name")}};
                const auto done = [=] { answerPreset(services, kind, to, respond); };
                if (!kind.domain.isEmpty())
                    editPresets(services, kind, "move", fields, respond, done);
                else if (const QString error = editPitcher(services.steam, "move-preset", fields); error.isEmpty())
                    done();
                else
                    respond({{"error", error}});
            }).needs({"kind", "index", "toIndex"}),
        presetAction(services, "delete", "settings",
            [services](const Kind& kind, int index, const QVariantMap& preset, const QVariantMap&,
                       const QJsonObject&, const McpRespond& respond) {
                const QVariantMap fields{{"index", index}, {"expectedName", preset.value("name")}};
                const auto done = [=] {
                    respond({{"success", true}, {"selectedIndex", selectedIndex(services, kind)}});
                };
                if (!kind.domain.isEmpty())
                    editPresets(services, kind, "remove", fields, respond, done);
                else if (const QString error = editPitcher(services.steam, "delete-preset", fields); error.isEmpty())
                    done();
                else
                    respond({{"error", error}});
            }).needs({"kind", "index"}),
        presetAction(services, "select", "control",
            [services](const Kind& kind, int index, const QVariantMap&, const QVariantMap&,
                       const QJsonObject&, const McpRespond& respond) {
                selectPreset(services, kind, index, respond);
            }).needs({"kind", "index"}),
    };

    registry->registerActionTool(
        "preset",
        "The steam pitchers, hot water vessels and flush presets, chosen with kind. select makes one active "
        "and sends its values to the machine; add also selects what it added. Indexes come from list and "
        "shift after a delete or move. Selecting the last steam pitcher, \"Heater off\", turns the steam "
        "heater off. Fields and limits per kind: get_agent_file topic \"preset\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"kind", QJsonObject{{"type", "string"}, {"enum", kindNames}, {"description", "Which presets"}}},
            {"index", QJsonObject{{"type", "integer"}, {"description", "Preset index from list"}}},
            {"toIndex", QJsonObject{{"type", "integer"}, {"description", "move: where it goes"}}},
            {"name", QJsonObject{{"type", "string"}, {"description", "add/update; recipes refer to pitchers and vessels by name"}}},
            {"durationSec", QJsonObject{{"type", "number"}, {"description", "steam_pitcher, flush"}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Every kind"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"description", "steam_pitcher, water_vessel"}}},
            {"secPerGramMilk", QJsonObject{{"type", "number"}, {"description", "steam_pitcher: steam time per gram of milk; 0 = use durationSec"}}},
            {"pitcherWeightG", QJsonObject{{"type", "number"}, {"description", "steam_pitcher: empty weight, for weighing milk"}}},
            {"volumeMl", QJsonObject{{"type", "integer"}, {"description", "water_vessel"}}},
            {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"weight", "volume"}}, {"description", "water_vessel: what ends the pour"}}}
        }}},
        presetActions);
}
