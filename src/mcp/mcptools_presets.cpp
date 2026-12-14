#include "core/machinecontrolpresets.h"
// SettingsBrew keeps steam flow in hundredths of mL/s and water flow rate in
// tenths; the conversions live here so the MCP surface uses mL/s.

#include "mcptoolregistry.h"
#include "../core/settings.h"
#include "../core/settings_brew.h"
#include "../core/steamcalculations.h"
#include "../core/settings_hardware.h"
#include "../controllers/maincontroller.h"
#include "../machine/machinestate.h"
#include "../ble/scaledevice.h"

#include <QJsonObject>
#include <QJsonArray>
#include <QVariantMap>
#include <cmath>

namespace {

constexpr double kSteamFlowScale = 100.0;  // steam preset "flow" is hundredths of mL/s
constexpr double kWaterFlowScale = 10.0;   // water preset "flowRate" is tenths of mL/s

QJsonObject steamPitcherToJson(const QVariantMap& m, double globalTempC)
{
    QJsonObject o;
    const bool disabled = SettingsBrew::isHeaterOffPitcher(m);
    if (disabled) {
        // The built-in "Heater off" entry carries no STORED name (the views
        // translate the label), so name it here. English on purpose: this is a
        // protocol surface, not UI text.
        o["name"] = SettingsBrew::heaterOffEnglishLabel();
        o["builtin"] = true;
        o["disabled"] = true;
        return o;
    }
    o["name"] = m.value("name").toString();
    o["durationSec"] = m.value("duration").toInt();
    o["flowMlPerSec"] = m.value("flow").toDouble() / kSteamFlowScale;
    o["temperatureC"] = m.contains("temperature") ? m.value("temperature").toDouble() : globalTempC;
    if (m.contains("pitcherWeightG")) o["pitcherWeightG"] = m.value("pitcherWeightG").toDouble();
    if (m.contains("calibMilkG")) o["calibMilkG"] = m.value("calibMilkG").toDouble();
    o["secPerGramMilk"] = SteamCalculations::presetSecondsPerGram(m);
    return o;
}

QJsonObject waterVesselToJson(const QVariantMap& m, double globalTempC)
{
    QJsonObject o;
    o["name"] = m.value("name").toString();
    o["volumeMl"] = m.value("volume").toInt();
    o["mode"] = m.contains("mode") ? m.value("mode").toString() : QStringLiteral("weight");
    o["flowMlPerSec"] = (m.contains("flowRate") ? m.value("flowRate").toDouble() : 40.0) / kWaterFlowScale;
    o["temperatureC"] = m.contains("temperature") ? m.value("temperature").toDouble() : globalTempC;
    return o;
}

bool indexInRange(int index, qsizetype count)
{
    return index >= 0 && index < static_cast<int>(count);
}

// A missing `index` is NOT index 0: toInt() returns 0 for an absent key, so
// {"action":"delete"} would delete the first preset, breaking every recipe that
// snapshots it by name. The tool schema cannot
// require a per-verb argument without allOf/if-then.
bool missingIndex(const QJsonObject& args, const QString& action, QJsonObject& result)
{
    if (args.contains("index")) return false;
    result["error"] = QStringLiteral("index is required for action=%1 (get it from action=list)")
                          .arg(action);
    return true;
}

bool rateOutOfRange(const QJsonObject& args, QJsonObject& result)
{
    if (!args.contains("secPerGramMilk")) return false;
    const double rate = args.value("secPerGramMilk").toDouble(-1.0);
    if (rate >= 0.0 && rate <= SteamCalculations::kMaxSecondsPerGram) return false;
    result["error"] = QStringLiteral("secPerGramMilk must be a number from 0 to %1")
                          .arg(SteamCalculations::kMaxSecondsPerGram);
    return true;
}

} // namespace

void registerPresetsTools(McpToolRegistry* registry, Settings* settings, MainController* mainController)
{
    // The same selectSteamPitcher() the idle pill row, Steam widget, Steam page
    // and recipe activation call, never a copy of it.
    auto applySteamPitcher = [mainController](int index) {
        if (mainController)
            mainController->selectSteamPitcher(index);
    };

    // Likewise for a hot water vessel.
    auto applyWaterVessel = [settings, mainController](int index) {
        if (!settings) return;
        if (mainController) {
            (void)mainController->selectWaterVessel(index);
        } else {
            (void)MachineControlPresets::selectWaterVessel(settings->brew(), settings->hardware(), index, {});
        }
    };

    // ---------------------------------------------------------------------
    // Steam pitcher presets. No confirmation: these are small, re-creatable
    // presets.
    // ---------------------------------------------------------------------

    const QVector<McpToolAction> pitcherActions{
        McpRegistryHelpers::syncAction("list", "read",
        [settings](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            const double globalTemp = settings->brew()->steamTemperature();
            QJsonArray presets;
            const QVariantList list = settings->brew()->steamPitcherPresets();
            for (const QVariant& v : list)
                presets.append(steamPitcherToJson(v.toMap(), globalTemp));
            result["presets"] = presets;
            // A POSITION in the array just returned, not the stored value: the
            // built-in "Heater off" is stored as a positionless sentinel (-1).
            result["selectedIndex"] = settings->brew()->selectedSteamPitcherDisplayIndex();
            result["heaterOffSelected"] = settings->brew()->isHeaterOffPitcher(
                settings->brew()->selectedSteamPitcher());
            result["count"] = static_cast<int>(list.size());
            return result;
        }),
        McpRegistryHelpers::syncAction("add", "settings",
        [settings, applySteamPitcher](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            const QString name = args.value("name").toString().trimmed();
            if (name.isEmpty()) { result["error"] = "name is required"; return result; }
            // Presets are addressed by name downstream (recipes snapshot the
            // pitcher by name), so a duplicate is refused here with a message
            // rather than silently dropped by the setter, which returns void.
            if (settings->brew()->steamPitcherNameTaken(name)) {
                result["error"] = "a steam pitcher named \"" + name + "\" already exists";
                return result;
            }
            // Refused rather than silently creating a normal pitcher the caller
            // would believe is a heater switch.
            if (args.value("disabled").toBool()) {
                result["error"] = "heater-off pitchers cannot be created — every machine has a "
                                  "built-in \"Heater off\" entry in the pitcher list; select that instead";
                return result;
            }
            const int duration = args.contains("durationSec") ? args.value("durationSec").toInt() : 30;
            const int flow = args.contains("flowMlPerSec")
                ? static_cast<int>(std::lround(args.value("flowMlPerSec").toDouble() * kSteamFlowScale)) : 150;
            const double temp = args.contains("temperatureC")
                ? args.value("temperatureC").toDouble() : settings->brew()->steamTemperature();
            if (rateOutOfRange(args, result)) return result;
            const double rate = args.contains("secPerGramMilk")
                ? args.value("secPerGramMilk").toDouble()
                : settings->brew()->steamRateForNewPitcher();
            // Checked: selecting count-1 after a refused add would pick the
            // PREVIOUS pitcher and report success.
            if (settings->brew()->tryAddSteamPitcherPreset(name, duration, flow, temp, rate)
                != SettingsBrew::PresetMutationResult::Applied) {
                result["error"] = "the pitcher could not be added — the stored preset list could not be read";
                return result;
            }
            const int newIndex = settings->brew()->steamPitcherCount() - 1;
            settings->brew()->setSelectedSteamCup(newIndex);   // see `select`
            applySteamPitcher(newIndex);
            result["success"] = true;
            result["selectedIndex"] = newIndex;
            return result;
        }),
        McpRegistryHelpers::syncAction("update", "settings",
        [settings, applySteamPitcher](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("update"), result)) return result;
            const int index = args.value("index").toInt();
            // The built-in is refused before the range check, which covers only
            // the real presets.
            if (settings->brew()->isHeaterOffPitcher(index)) {
                result["error"] = "the built-in \"Heater off\" entry cannot be edited — it carries no "
                                  "settings to change; select a real pitcher to steam with";
                return result;
            }
            if (!indexInRange(index, settings->brew()->steamPitcherCount())) {
                result["error"] = "index out of range"; return result;
            }
            // Nothing in range can be disabled: the constructor migration removed
            // stored ones, `add` refuses them, and import drops them.
            const QVariantMap existing = settings->brew()->getSteamPitcherPreset(index);
            const QString name = args.contains("name") ? args.value("name").toString() : existing.value("name").toString();
            const int duration = args.contains("durationSec") ? args.value("durationSec").toInt() : existing.value("duration").toInt();
            const int flow = args.contains("flowMlPerSec")
                ? static_cast<int>(std::lround(args.value("flowMlPerSec").toDouble() * kSteamFlowScale))
                : existing.value("flow").toInt();
            const double temp = args.contains("temperatureC")
                ? args.value("temperatureC").toDouble()
                : (existing.contains("temperature") ? existing.value("temperature").toDouble()
                                                     : settings->brew()->steamTemperature());
            if (settings->brew()->steamPitcherNameTaken(name, index)) {
                result["error"] = "a steam pitcher named \"" + name + "\" already exists";
                return result;
            }
            if (rateOutOfRange(args, result)) return result;
            settings->brew()->updateSteamPitcherPreset(index, name, duration, flow, temp);
            if (args.contains("secPerGramMilk")) {
                const auto saved = settings->brew()->trySetSteamPitcherSecondsPerGram(
                    index, name, args.value("secPerGramMilk").toDouble());
                if (saved != SettingsBrew::PresetMutationResult::Applied
                    && saved != SettingsBrew::PresetMutationResult::NoChange) {
                    result["error"] = "the steam rate could not be saved";
                    return result;
                }
            }
            // Re-apply so the live settings and the machine reflect the edit.
            if (index == settings->brew()->selectedSteamPitcher()) applySteamPitcher(index);
            result["success"] = true;
            return result;
        }),
        McpRegistryHelpers::syncAction("delete", "settings",
        [settings](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("delete"), result)) return result;
            const int index = args.value("index").toInt();
            if (!indexInRange(index, settings->brew()->steamPitcherCount())) {
                result["error"] = "index out of range"; return result;
            }
            settings->brew()->removeSteamPitcherPreset(index);
            result["success"] = true;
            return result;
        }),
        // Switching the active pitcher is control, not settings — same call the
        // Steam page makes when the user taps a pitcher.
        McpRegistryHelpers::syncAction("select", "control",
        [settings, applySteamPitcher](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("select"), result)) return result;
            const int index = args.value("index").toInt();
            // SELECT accepts the built-in "Heater off" entry, at the position
            // `list` shows it (one past the last real preset) or as the sentinel.
            const bool builtInHeaterOff = settings->brew()->isHeaterOffPitcher(index);
            if (!builtInHeaterOff && !indexInRange(index, settings->brew()->steamPitcherCount())) {
                result["error"] = "index out of range"; return result;
            }
            // Stored here as well as inside the shared select (idempotent), so
            // selectedIndex stays true with no controller. The setter owns the
            // sentinel normalisation; reading the stored value back carries it.
            settings->brew()->setSelectedSteamCup(index);
            applySteamPitcher(settings->brew()->selectedSteamPitcher());
            result["success"] = true;
            // The same index space `list` reports.
            result["selectedIndex"] = settings->brew()->selectedSteamPitcherDisplayIndex();
            result["heaterOffSelected"] = builtInHeaterOff;
            return result;
        }),
    };

    registry->registerActionTool(
        "steam_pitcher",
        "Steam pitcher presets: list, add, update, delete, select. A preset carries name, "
        "durationSec, flowMlPerSec, temperatureC and secPerGramMilk; `select` makes one active and sends it to "
        "the machine. Indexes come from `list` and shift after a delete. Field meanings, the "
        "\"Heater off\" entry, and pitcherWeightG/calibMilkG: get_agent_file topic \"steam_pitcher\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"index", QJsonObject{{"type", "integer"}, {"description", "Preset index from `list` (update, delete, select)"}}},
            {"name", QJsonObject{{"type", "string"}, {"description", "Display name (required for add)"}}},
            {"durationSec", QJsonObject{{"type", "integer"}, {"description", "Steam duration in seconds (add default 30)"}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Steam flow rate in mL/s (add default 1.5)"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"description", "Steam temperature in °C (add defaults to the global steam temperature)"}}},
            {"secPerGramMilk", QJsonObject{{"type", "number"}, {"description", "Weight-timed steam rate, seconds per gram of milk, 0-2; 0 = uncalibrated (add defaults to the selected pitcher's)"}}},
            {"disabled", QJsonObject{{"type", "boolean"}, {"description", "Not supported: select the built-in \"Heater off\" entry instead"}}}
        }}},
        pitcherActions);

    // ---------------------------------------------------------------------
    // Hot water vessel presets — same five verbs, same shape
    // ---------------------------------------------------------------------

    const QVector<McpToolAction> vesselActions{
        McpRegistryHelpers::syncAction("list", "read",
        [settings](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            const double globalTemp = settings->brew()->waterTemperature();
            QJsonArray presets;
            const QVariantList list = settings->brew()->waterVesselPresets();
            for (const QVariant& v : list)
                presets.append(waterVesselToJson(v.toMap(), globalTemp));
            result["presets"] = presets;
            result["selectedIndex"] = settings->brew()->selectedWaterVessel();
            result["count"] = static_cast<int>(list.size());
            return result;
        }),
        McpRegistryHelpers::syncAction("add", "settings",
        [settings, applyWaterVessel](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            const QString name = args.value("name").toString().trimmed();
            if (name.isEmpty()) { result["error"] = "name is required"; return result; }
            if (settings->brew()->waterVesselNameTaken(name)) {
                result["error"] = "a water vessel named \"" + name + "\" already exists";
                return result;
            }
            const int volume = args.contains("volumeMl") ? args.value("volumeMl").toInt() : 200;
            const QString mode = args.contains("mode") ? args.value("mode").toString() : QStringLiteral("weight");
            const int flowRate = args.contains("flowMlPerSec")
                ? static_cast<int>(std::lround(args.value("flowMlPerSec").toDouble() * kWaterFlowScale)) : 40;
            const double temp = args.contains("temperatureC")
                ? args.value("temperatureC").toDouble() : settings->brew()->waterTemperature();
            settings->brew()->addWaterVesselPreset(name, volume, mode, flowRate, temp);
            const int newIndex = static_cast<int>(settings->brew()->waterVesselPresets().size()) - 1;
            settings->brew()->setSelectedWaterCup(newIndex);
            applyWaterVessel(newIndex);
            result["success"] = true;
            result["selectedIndex"] = newIndex;
            return result;
        }),
        McpRegistryHelpers::syncAction("update", "settings",
        [settings, applyWaterVessel, mainController](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("update"), result)) return result;
            const int index = args.value("index").toInt();
            const QVariantList list = settings->brew()->waterVesselPresets();
            if (!indexInRange(index, list.size())) { result["error"] = "index out of range"; return result; }
            const QVariantMap existing = settings->brew()->getWaterVesselPreset(index);
            // Recipes snapshot the vessel BY NAME, so a blank name is rejected.
            const QString name = args.contains("name") ? args.value("name").toString().trimmed()
                                                       : existing.value("name").toString();
            if (name.isEmpty()) { result["error"] = "name cannot be empty"; return result; }
            const int volume = args.contains("volumeMl") ? args.value("volumeMl").toInt() : existing.value("volume").toInt();
            const QString mode = args.contains("mode") ? args.value("mode").toString()
                : (existing.contains("mode") ? existing.value("mode").toString() : QStringLiteral("weight"));
            const int flowRate = args.contains("flowMlPerSec")
                ? static_cast<int>(std::lround(args.value("flowMlPerSec").toDouble() * kWaterFlowScale))
                : (existing.contains("flowRate") ? existing.value("flowRate").toInt() : 40);
            const double temp = args.contains("temperatureC")
                ? args.value("temperatureC").toDouble()
                : (existing.contains("temperature") ? existing.value("temperature").toDouble()
                                                     : settings->brew()->waterTemperature());
            if (settings->brew()->waterVesselNameTaken(name, index)) {
                result["error"] = "a water vessel named \"" + name + "\" already exists";
                return result;
            }
            settings->brew()->updateWaterVesselPreset(index, name, volume, mode, flowRate, temp);
            // Re-apply so the live settings and the machine reflect the edit.
            if (index == settings->brew()->selectedWaterVessel()) {
                if (mainController) mainController->applySelectedWaterVessel();
                else applyWaterVessel(index);
            }
            result["success"] = true;
            return result;
        }),
        McpRegistryHelpers::syncAction("delete", "settings",
        [settings](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("delete"), result)) return result;
            const int index = args.value("index").toInt();
            if (!indexInRange(index, settings->brew()->waterVesselPresets().size())) {
                result["error"] = "index out of range"; return result;
            }
            settings->brew()->removeWaterVesselPreset(index);
            result["success"] = true;
            return result;
        }),
        McpRegistryHelpers::syncAction("select", "control",
        [settings, applyWaterVessel](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!settings) { result["error"] = "Settings unavailable"; return result; }
            if (missingIndex(args, QStringLiteral("select"), result)) return result;
            const int index = args.value("index").toInt();
            if (!indexInRange(index, settings->brew()->waterVesselPresets().size())) {
                result["error"] = "index out of range"; return result;
            }
            settings->brew()->setSelectedWaterCup(index);
            applyWaterVessel(index);
            result["success"] = true;
            result["selectedIndex"] = index;
            return result;
        }),
    };

    registry->registerActionTool(
        "water_vessel",
        "Hot water vessel presets: list, add, update, delete, select. A preset carries name, "
        "volumeMl, mode (\"weight\" or \"volume\"), flowMlPerSec and temperatureC; `select` makes "
        "one active and sends it to the machine. Indexes come from `list` and shift after a "
        "delete. Field meanings: get_agent_file topic \"water_vessel\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"index", QJsonObject{{"type", "integer"}, {"description", "Preset index from `list` (update, delete, select)"}}},
            {"name", QJsonObject{{"type", "string"}, {"description", "Display name (required for add)"}}},
            {"volumeMl", QJsonObject{{"type", "integer"}, {"description", "Target volume in mL (add default 200)"}}},
            {"mode", QJsonObject{{"type", "string"}, {"description", "\"weight\" or \"volume\" (add default weight)"}}},
            {"flowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Hot water flow rate in mL/s (add default 4.0)"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"description", "Hot water temperature in °C (add defaults to the global hot water temperature)"}}}
        }}},
        vesselActions);
}
