// MCP tool for dialing in: what the advisor reads about a shot, and the next shot's dose, grind, yield
// and temperature, which go through the service behind the Brew Settings dialog.

#include "mcpshotloader.h"
#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../ai/aimanager.h"
#include "../ai/dialing_blocks.h"
#include "../ai/shotsummarizer.h"
#include "../controllers/profilemanager.h"
#include "../core/settings.h"
#include "../core/yieldspec.h"
#include "../machine/machinestate.h"
#include "../profile/profile.h"
#include "../profile/temperatureranges.h"
#include "rep_machinecontrolservice_source.h"

#include <QJsonArray>

namespace {

const char* const kCrossProfileNote =
    "\n\n## Cross-profile reference omitted\n\n"
    "Only THIS profile's KB entry is included here, to keep the\n"
    "per-call payload small. For cross-profile grind ordering (UGS\n"
    "tables), profile-family guidance, and the full dial-in system\n"
    "prompt, call dialing action=context ONCE with\n"
    "`includeFullKnowledge: true` at the start of the conversation.\n"
    "That content is stable, so one fetch is enough — it stays in\n"
    "context for the rest of the conversation and does not need\n"
    "re-requesting on later turns.\n\n"
    "Until you have pulled it: you have full step data ONLY for\n"
    "the current shot's profile (`result.profile.steps`). DO NOT\n"
    "quote specific numeric setpoints (temperatures, pressures,\n"
    "durations) for any OTHER profile from memory — that is\n"
    "hallucination. Describe cross-profile differences\n"
    "qualitatively and let the user pull a reference shot on the\n"
    "other profile to see its actual numbers.\n";

// One profile's entry is about 1 KB; the whole prompt, tables and catalog are about 18 KB and never
// change, so a client asks for those once (#987, #1164).
QString knowledgeFor(const ShotProjection& shot, bool everything)
{
    if (everything)
        return ShotSummarizer::shotAnalysisSystemPrompt(shot);
    const QString knowledge = ShotSummarizer::profileKnowledgeSection(shot);
    const QString beverage = shot.beverageType.toLower();
    if (beverage == "filter" || beverage == "pourover")
        return knowledge;
    return (knowledge + QString::fromUtf8(kCrossProfileNote)).trimmed();
}

// Identity, intent and steps are the SHOT's profile, by whose title the model names the shot; the
// loaded* values are the profile on the machine now, which is what the user can act on.
QJsonObject profileBlock(const ShotProjection& shot, const ProfileManager& profiles)
{
    QJsonObject o{{"title", shot.profileName},
                  {"loadedProfileFilename", profiles.currentProfileName()},
                  {"loadedTargetWeightG", profiles.profileTargetWeight()},
                  {"loadedTargetTemperatureC", profiles.profileTargetTemperature()}};
    if (!shot.profileNotes.isEmpty())
        o["intent"] = shot.profileNotes;
    // The stop-at-weight note goes by the shot's own target, as the step text does (#1158).
    const QString steps = shot.profileJson.isEmpty() ? QString()
        : DialingBlocks::withStopAtWeightNote(Profile::describeFramesFromJson(shot.profileJson), shot.targetWeightG);
    if (!steps.isEmpty())
        o["steps"] = steps;
    if (profiles.profileHasRecommendedDose())
        o["loadedRecommendedDoseG"] = profiles.profileRecommendedDose();
    return o;
}

void answerContext(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    const int historyLimit = args["historyLimit"].toInt(5);
    mcpWithStoredShot(services.shotHistory, args["shotId"].toInteger(), respond,
        [=](QSqlDatabase& db, const ShotProjection& shot) {
            // Grinder calibration has its own action (#1164), and an MCP client already holds its own
            // conversation, so no recent advice is passed.
            return DialingBlocks::buildAdvisorContextBlocks(db, shot, shot.id, {}, historyLimit,
                                                            DialingBlocks::GrinderCalibration::Omit);
        },
        [=](const ShotProjection& shot, const DialingBlocks::AdvisorContextBlocks& blocks) {
            QJsonObject o{{"currentDateTime", mcpLocalTime(QDateTime::currentDateTime())},
                          {"shotId", shot.id},
                          {"tastingFeedback", QJsonObject{
                              {"hasEnjoymentScore", shot.enjoyment0to100 > 0},
                              {"hasNotes", !shot.espressoNotes.trimmed().isEmpty()},
                              {"hasRefractometer", shot.drinkTdsPct > 0}}},
                          {"currentBean", DialingBlocks::buildCurrentBeanBlock(
                              DialingBlocks::beanInputsFromProjection(shot))},
                          {"profile", profileBlock(shot, *services.profileManager)}};
            if (!blocks.dialInSessions.isEmpty())
                o["dialInSessions"] = blocks.dialInSessions;
            const QString analysis = services.aiManager->buildShotAnalysisProseForShot(QVariant::fromValue(shot));
            if (!analysis.isEmpty())
                o["shotAnalysis"] = analysis;
            if (const QString knowledge = knowledgeFor(shot, args["includeFullKnowledge"].toBool()); !knowledge.isEmpty())
                o["profileKnowledge"] = knowledge;
            for (const auto& [name, block] : {std::pair{"noDialInHistory", blocks.noDialInHistory},
                                              std::pair{"bestRecentShot", blocks.bestRecentShot},
                                              std::pair{"grinderContext", blocks.grinderContext},
                                              std::pair{"sawPrediction", DialingBlocks::buildSawPredictionBlock(
                                                  services.settings, services.profileManager, shot)}})
                if (!block.isEmpty())
                    o[QLatin1String(name)] = block;
            respond(o);
        });
}

void answerGrinderCalibration(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    mcpWithStoredShot(services.shotHistory, args["shotId"].toInteger(), respond,
        [](QSqlDatabase& db, const ShotProjection& shot) {
            return DialingBlocks::buildGrinderCalibrationBlock(db, shot.grinderModel, AdviceScope(shot.equipmentId),
                                                               shot.beverageType, shot.id);
        },
        [=](const ShotProjection& shot, const QJsonObject& calibration) {
            QJsonObject o{{"shotId", shot.id}};
            if (calibration.isEmpty()) {
                // Also what a failed query gives, so the reason names the outcome and no cause.
                o["available"] = false;
                o["reason"] = "No cross-profile grinder calibration could be produced for this shot. Advise "
                              "qualitatively (finer / coarser) rather than quoting a specific number. If the user has "
                              "not yet pulled dialed-in shots on this equipment package, a reference shot on the "
                              "target profile is what would produce one — but do not assert that as the reason, "
                              "because this answer does not distinguish it from a lookup that could not complete.";
            } else {
                o["grinderCalibration"] = calibration;
                // No `available: false` here: beside a filled block, it made some models drop the guidance.
                if (calibration["confidence"].toString() == "directional")
                    o["reason"] = "No numeric cross-profile calibration for the current coffee — not enough "
                                  "same-roast-batch dial-in data. Use the per-profile finer/coarser `direction` only, "
                                  "and tell the user to pull a reference shot on the target profile. Do not quote or "
                                  "compute a grinder number.";
            }
            respond(o);
        });
}

// The override, or the profile's own while there is none.
double nextShotTemperatureC(const QVariantMap& snapshot)
{
    return snapshot.value(snapshot.value("hasTemperatureOverride").toBool() ? "temperatureC" : "profileTemperatureC").toDouble();
}

// What Brew Settings shows: the values in effect, and what Clear would go back to.
QJsonObject nextShotJson(const QVariantMap& snapshot)
{
    const QVariantMap dialog = snapshot.value("brewDialog").toMap();
    const double doseG = snapshot.value("doseG").toDouble();
    const auto addYield = [doseG](QJsonObject& o, const QString& mode, double value) {
        if (mode == YieldSpec::modeRatio()) {
            o["yieldRatio"] = value;
            if (doseG > 0)
                o["stopAtG"] = value * doseG;
        } else {
            o["stopAtG"] = value;
        }
    };
    QJsonObject o{{"doseG", doseG},
                  {"grinderSetting", snapshot.value("grindSetting").toString()},
                  {"temperatureC", nextShotTemperatureC(snapshot)},
                  {"profileTitle", snapshot.value("profileTitle").toString()}};
    if (const int rpm = snapshot.value("grindRpm").toInt(); rpm > 0)
        o["rpm"] = rpm;
    const QString mode = snapshot.value("yieldMode").toString();
    addYield(o, mode, snapshot.value(YieldSpec::isSet(mode) ? "yieldValue" : "profileTargetWeightG").toDouble());
    QJsonObject saved{{"temperatureC", dialog.value("activeBaselineTemperatureC").toDouble()},
                      {"yieldFrom", dialog.value("activeBaselineYieldSource").toString()}};
    addYield(saved, dialog.value("activeBaselineYieldMode").toString(), dialog.value("activeBaselineYieldValue").toDouble());
    o["savedValues"] = saved;
    return o;
}

// Reads what Brew Settings holds now, lets `change` edit it, and presses OK.
void editNextShot(const McpServices& services, const McpRespond& respond,
                  const std::function<QString(const QVariantMap& snapshot, QVariantMap& fields)>& change)
{
    mcpMachineControl(services.machineControl, {}, "brew-settings-snapshot", {}, respond, [=](const QVariantMap& current) {
        const QVariantMap snapshot = current.value("snapshot").toMap();
        QVariantMap fields{{"expectedRevision", current.value("revision")}, {"grindRpm", -1},
                           {"temperatureC", nextShotTemperatureC(snapshot)}};
        for (const char* key : {"doseG", "grindSetting", "yieldMode", "yieldValue"})
            fields.insert(QLatin1String(key), snapshot.value(QLatin1String(key)));
        if (const QString error = change(snapshot, fields); !error.isEmpty()) {
            respond({{"error", error}});
            return;
        }
        mcpMachineControl(services.machineControl, services.machineState->controlContextId(), "brew-settings-apply",
                          fields, respond, [=](const QVariantMap& result) {
            QJsonObject o = nextShotJson(result.value("snapshot").toMap());
            o["success"] = true;
            if (services.profileManager->isShotLatched())
                o["note"] = mcpShotInProgressNote();
            respond(o);
        });
    });
}

QString changeValues(const QJsonObject& args, QVariantMap& fields)
{
    if (args.contains("yieldG") && args.contains("yieldRatio"))
        return QStringLiteral("Send yieldG or yieldRatio, not both");
    for (const auto& [argument, field] : {std::pair{"doseG", "doseG"}, std::pair{"grinderSetting", "grindSetting"},
                                          std::pair{"rpm", "grindRpm"}, std::pair{"temperatureC", "temperatureC"}})
        if (args.contains(QLatin1String(argument)))
            fields.insert(QLatin1String(field), args[QLatin1String(argument)].toVariant());
    for (const auto& [key, mode] : {std::pair{"yieldG", YieldSpec::modeAbsolute()},
                                    std::pair{"yieldRatio", YieldSpec::modeRatio()}}) {
        if (!args.contains(QLatin1String(key)))
            continue;
        const double value = args[QLatin1String(key)].toDouble();
        fields.insert("yieldMode", value > 0 ? mode : YieldSpec::modeNone());
        fields.insert("yieldValue", value);
    }
    return {};
}

QString restoreSavedValues(const QVariantMap& snapshot, QVariantMap& fields)
{
    const QVariantMap dialog = snapshot.value("brewDialog").toMap();
    if (snapshot.value("activeRecipeId").toLongLong() >= 0
        && dialog.value("activeRecipe").toMap().value("name").toString().isEmpty())
        return QStringLiteral("The active recipe is still loading; try again in a moment");
    const bool fromProfile = dialog.value("activeBaselineYieldSource").toString() == "profile";
    fields.insert("yieldMode", fromProfile ? YieldSpec::modeNone() : dialog.value("activeBaselineYieldMode").toString());
    fields.insert("yieldValue", dialog.value("activeBaselineYieldValue"));
    fields.insert("temperatureC", dialog.value("activeBaselineTemperatureC"));
    return {};
}

}  // namespace

void registerDialingTools(McpToolRegistry* registry, const McpServices& services)
{
    using McpRegistryHelpers::asyncAction;
    const QVector<McpToolAction> dialingActions{
        asyncAction("context", "read", [=](const QJsonObject& args, McpRespond respond) {
            answerContext(services, args, respond);
        }),
        asyncAction("grinder_calibration", "read", [=](const QJsonObject& args, McpRespond respond) {
            answerGrinderCalibration(services, args, respond);
        }),
        asyncAction("get_next_shot", "read", [=](const QJsonObject&, McpRespond respond) {
            mcpMachineControl(services.machineControl, {}, "brew-settings-snapshot", {}, respond,
                              [=](const QVariantMap& result) { respond(nextShotJson(result.value("snapshot").toMap())); });
        }),
        asyncAction("set_next_shot", "settings", [=](const QJsonObject& args, McpRespond respond) {
            editNextShot(services, respond, [=](const QVariantMap&, QVariantMap& fields) { return changeValues(args, fields); });
        }).confirm(QStringLiteral("Change the next shot's settings")),
        asyncAction("clear_next_shot", "settings", [=](const QJsonObject&, McpRespond respond) {
            editNextShot(services, respond, restoreSavedValues);
        }).confirm(QStringLiteral("Go back to the saved yield and temperature")),
    };
    registry->registerActionTool(
        "dialing",
        "Dialing in a coffee. context is the first read: a shot, its dial-in history, profile knowledge, bean, grinder "
        "and best recent shot. grinder_calibration helps only when switching to another profile. get_next_shot "
        "and set_next_shot are the Brew Settings dialog: dose, grind, yield and temperature for the next shot, never a "
        "profile edit. clear_next_shot puts back only the saved yield and temperature. Change them only when the user "
        "asks. Reading the answers: get_agent_file topic \"dialing\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"shotId", QJsonObject{{"type", "integer"},
                {"description", "context, grinder_calibration: the newest shot when left out"}}},
            {"historyLimit", QJsonObject{{"type", "integer"}, {"minimum", 1}, {"maximum", 20},
                {"description", "context: how many earlier shots on the profile, 5 by default"}}},
            {"includeFullKnowledge", QJsonObject{{"type", "boolean"},
                {"description", "context: add the dial-in prompt, reference tables and profile catalog (~18 KB)"}}},
            {"doseG", QJsonObject{{"type", "number"}, {"minimum", 1}, {"maximum", 50}}},
            {"grinderSetting", QJsonObject{{"type", "string"}, {"description", "As the user writes it"}}},
            {"rpm", QJsonObject{{"type", "integer"}, {"minimum", 0}}},
            {"yieldG", QJsonObject{{"type", "number"}, {"minimum", 0}, {"maximum", 500},
                {"description", "Stop at this weight; 0 = the profile's own"}}},
            {"yieldRatio", QJsonObject{{"type", "number"}, {"minimum", 0}, {"maximum", YieldSpec::kMaxRatio},
                {"description", "Yield as a multiple of the dose, 2.5 for 1:2.5; replaces yieldG"}}},
            {"temperatureC", QJsonObject{{"type", "number"}, {"minimum", BrewTemperature::kMinC},
                {"maximum", BrewTemperature::kMaxC}, {"description", "The first step's; the others shift with it"}}}}}},
        dialingActions, McpTierCore);
}
