// TODO: Move disk I/O (saveProfile, saveProfileAs, deleteProfile) to a background
// thread; these tools are still registered synchronous.

#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../controllers/profilemanager.h"
#include "../core/settings.h"
#include "../core/settings_app.h"
#include "../profile/profile.h"
#include "../profile/profileparams.h"

#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <utility>

static QString advancedStepsError(const QJsonValue& value)
{
    const QJsonArray steps = value.toArray();
    if (steps.isEmpty() || steps.size() > Profile::MAX_FRAMES)
        return QStringLiteral("Supply a complete 'steps' array with 1 to %1 frames.").arg(Profile::MAX_FRAMES);

    for (qsizetype i = 0; i < steps.size(); ++i) {
        const QJsonObject step = steps.at(i).toObject();
        const auto invalid = [i](const QString& key) {
            return QStringLiteral("Missing or invalid steps[%1].%2. Send complete frames from profiles_get_params.")
                .arg(i).arg(key);
        };
        if (!step.value("name").isString())
            return invalid("name");
        for (const auto key : {"pump", "sensor", "transition"}) {
            if (step.value(key).toString().isEmpty())
                return invalid(key);
        }
        for (const auto key : {"temperature", "pressure", "flow", "seconds", "volume"}) {
            if (!step.value(key).isDouble())
                return invalid(key);
        }
        if (step.contains("exit_if") && !step.value("exit_if").isBool())
            return invalid("exit_if");
        static const QStringList exits{"exit_pressure_over", "exit_pressure_under",
                                       "exit_flow_over", "exit_flow_under", "exit_weight"};
        if (step.value("exit_if").toBool()) {
            const QString key = QStringLiteral("exit_") + step.value("exit_type").toString();
            if (!exits.contains(key))
                return invalid("exit_type");
            if (!step.contains(key))
                return invalid(key);
        }
        static const QStringList optionalNumbers = exits + QStringList{
            "max_flow_or_pressure", "max_flow_or_pressure_range"};
        for (const QString& key : optionalNumbers) {
            if (step.contains(key) && !step.value(key).isDouble())
                return invalid(key);
        }
    }
    return {};
}

// What ProfileManager::uploadProfile() reads. `notes` alone: it wins over profile_notes.
static const QSet<QString>& advancedEditKeys()
{
    static const QSet<QString> keys{
        "title", "beverage_type", "author", "notes", "espresso_temperature", "target_weight",
        "target_volume", "tank_desired_water_temperature", "maximum_flow_range_advanced",
        "maximum_pressure_range_advanced", "preinfuse_frame_count", "steps"};
    return keys;
}

// Where an edit just uploaded has got to.
static QString uploadNote(const ProfileManager& profiles)
{
    if (profiles.isShotLatched())
        return mcpShotInProgressNote();
    switch (profiles.uploadState()) {
    case ProfileManager::UploadState::Sent:
        return QStringLiteral("Uploaded to machine.");
    case ProfileManager::UploadState::WaitingForMachine:
        return QStringLiteral("The machine is busy; the profile uploads when it is idle again.");
    case ProfileManager::UploadState::NotConnected:
        break;
    }
    return QStringLiteral("The machine is not connected; the profile uploads when it is.");
}

void registerProfileTools(McpToolRegistry* registry, ProfileManager* profileManager)
{
    registry->registerTool(
        "profiles_list",
        "List available profiles with optional filters. Returns filename, title, editorType, "
        "readOnly, and category (parsed from the title's slash prefix — Tea, Cleaning, "
        "Pour over basket, Test, Visualizer, or null for espresso profiles).",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"editorType", QJsonObject{
                    {"type", "string"},
                    {"enum", QJsonArray{"pressure", "flow", "dflow", "aflow", "advanced"}},
                    {"description", "Filter by editor type."}
                }},
                {"nameContains", QJsonObject{
                    {"type", "string"},
                    {"description", "Substring match against title or filename (case-insensitive)."}
                }},
                {"excludeCategories", QJsonObject{
                    {"type", "array"},
                    {"items", QJsonObject{{"type", "string"}}},
                    {"description", "Title-prefix categories to skip, e.g. [\"Tea\", \"Cleaning\", \"Pour over basket\", \"Test\", \"Visualizer\"]."}
                }},
                {"readOnly", QJsonObject{
                    {"type", "boolean"},
                    {"description", "true: only built-in (read-only) profiles. false: only user-writable."}
                }}
            }}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            const QString editorTypeFilter = args.value("editorType").toString();
            const QString nameContains = args.value("nameContains").toString().toLower();
            const QJsonArray excludeArr = args.value("excludeCategories").toArray();
            // Case-insensitive: LLMs don't reliably reproduce capitalization.
            QSet<QString> excludeCategoriesLower;
            for (const auto& v : excludeArr) excludeCategoriesLower.insert(v.toString().toLower());
            const bool hasReadOnlyFilter = args.contains("readOnly");
            const bool readOnlyFilter = args.value("readOnly").toBool();

            auto categoryOf = [](const QString& title) -> QString {
                const qsizetype slash = title.indexOf('/');
                // Built-in titles put spaces around the slash ("D-Flow / default").
                return slash > 0 ? title.left(slash).trimmed() : QString();
            };

            QJsonArray profiles;
            QJsonArray links;
            const QVariantList all = profileManager->allProfilesList();
            for (const QVariant& v : all) {
                QVariantMap pm = v.toMap();
                const QString filename = pm["name"].toString();
                const QString title = pm["title"].toString();
                const QString editorType = pm["editorType"].toString();
                const bool readOnly = pm["readOnly"].toBool();
                const QString category = categoryOf(title);

                if (!editorTypeFilter.isEmpty() && editorType != editorTypeFilter) continue;
                if (!nameContains.isEmpty() &&
                    !title.toLower().contains(nameContains) &&
                    !filename.toLower().contains(nameContains)) continue;
                if (!excludeCategoriesLower.isEmpty() && excludeCategoriesLower.contains(category.toLower())) continue;
                if (hasReadOnlyFilter && readOnly != readOnlyFilter) continue;

                QJsonObject p;
                p["filename"] = filename;
                p["title"] = title;
                p["editorType"] = editorType;
                p["readOnly"] = readOnly;
                p["category"] = category.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(category);
                profiles.append(p);

                QJsonObject link;
                link["uri"] = QStringLiteral("decenza://profiles/") + filename;
                link["title"] = title;
                link["mimeType"] = "application/json";
                links.append(link);
            }
            result["profiles"] = profiles;
            result["count"] = profiles.size();
            result["_resourceLinks"] = links;
            return result;
        },
        "read", McpTierCore);

    registry->registerTool(
        "profiles_get_active",
        "Get the currently active profile name and details",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [profileManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            const QString filename = profileManager->baseProfileName();
            result["filename"] = filename;
            result["modified"] = profileManager->isProfileModified();
            result["readOnly"] = profileManager->isCurrentProfileReadOnly();

            QVariantMap profile = profileManager->getCurrentProfile();
            QString profileTitle;
            if (!profile.isEmpty()) {
                profileTitle = profile["title"].toString();
                result["title"] = profileTitle;
                result["editorType"] = profileManager->currentEditorType();
                result["targetWeightG"] = profileManager->profileTargetWeight();
                result["targetTemperatureC"] = profileManager->profileTargetTemperature();
                if (profileManager->profileHasRecommendedDose())
                    result["recommendedDoseG"] = profileManager->profileRecommendedDose();
            }

            if (!filename.isEmpty()) {
                QJsonObject link;
                link["uri"] = QStringLiteral("decenza://profiles/") + filename;
                link["title"] = profileTitle.isEmpty() ? filename : profileTitle;
                link["mimeType"] = "application/json";
                result["_resourceLinks"] = QJsonArray{ link };
            }
            return result;
        },
        "read", McpTierCore);

    registry->registerTool(
        "profiles_get_detail",
        "Get full profile JSON by filename",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename (without .json extension)"}}}
            }},
            {"required", QJsonArray{"filename"}}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            QString filename = args["filename"].toString();
            if (filename.isEmpty()) {
                result["error"] = "filename is required";
                return result;
            }

            QVariantMap profile = profileManager->getProfileByFilename(filename);
            if (profile.isEmpty()) {
                result["error"] = "Profile not found: " + filename;
                return result;
            }

            result = QJsonObject::fromVariantMap(profile);

            QJsonObject link;
            link["uri"] = QStringLiteral("decenza://profiles/") + filename;
            link["title"] = profile["title"].toString().isEmpty()
                ? filename : profile["title"].toString();
            link["mimeType"] = "application/json";
            result["_resourceLinks"] = QJsonArray{ link };
            return result;
        },
        "read", McpTierCore);

    registry->registerTool(
        "profiles_get_params",
        "Get the current profile's editable parameters as shown in the app's editor. "
        "The fields returned depend on editorType: "
        "dflow/aflow: fill, infuse and pour phase params. "
        "pressure/flow: simple profile params (preinfusion, hold, decline, per-step temps). "
        "advanced: full profile data with individual frame/step details (same as the advanced editor).",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [profileManager](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            result["filename"] = profileManager->baseProfileName();
            QVariantMap profile = profileManager->getCurrentProfile();
            if (!profile.isEmpty())
                result["title"] = profile["title"].toString();

            QString editorType = profileManager->currentEditorType();
            result["editorType"] = editorType;

            // Always PAIRED: every profile holds a dose whether one was set or not
            // (the read default is 18 g), so a bare figure would claim a
            // recommendation that is off. The single reported spelling on every
            // editor type (dose-source-precedence).
            result["recommendedDoseG"] = profileManager->profileRecommendedDose();
            result["hasRecommendedDose"] = profileManager->profileHasRecommendedDose();

            if (editorType == "advanced") {
                // Same data ProfileEditorPage reads.
                QJsonObject profileJson = QJsonObject::fromVariantMap(profile);
                for (auto it = profileJson.begin(); it != profileJson.end(); ++it) {
                    // The snake_case dose pair duplicates the camelCase pair above,
                    // and sending it back no longer does anything.
                    if (it.key() == "title"                       // already set above
                        || it.key() == "recommended_dose"
                        || it.key() == "has_recommended_dose")
                        continue;
                    result[it.key()] = it.value();
                }
            } else {
                // Only the fields each editor displays.
                QVariantMap paramsMap = profileManager->getOrConvertProfileParams();
                ProfileParams params = ProfileParams::fromVariantMap(paramsMap);
                QJsonObject paramsJson = params.toJson();

                QStringList common = {"targetWeight", "targetVolume", "editorType"};
                for (const QString& key : common) {
                    if (paramsJson.contains(key))
                        result[key] = paramsJson[key];
                }

                if (editorType == "dflow" || editorType == "aflow") {
                    // const char*, not const QString&:
                    // a QString reference over a braced list constructs a temporary
                    // per element (GCC -Wrange-loop-construct; clang is silent).
                    // fillPressure / fillFlow / fillTimeout / infuseEnabled are
                    // deliberately absent: neither plugin exposes them, and writing
                    // them rewrote frame fields the plugins preserve. See
                    // ProfileParams.
                    for (const char* key : {"fillTemperature",
                                                "infusePressure", "infuseTime", "infuseWeight", "infuseVolume",
                                                "pourTemperature", "pourPressure", "pourFlow"}) {
                        if (paramsJson.contains(key))
                            result[key] = paramsJson[key];
                    }
                    if (editorType == "aflow") {
                        for (const char* key : {"rampTime", "rampDownEnabled", "flowExtractionUp", "secondFillEnabled"}) {
                            if (paramsJson.contains(key))
                                result[key] = paramsJson[key];
                        }
                    }
                } else {
                    for (const char* key : {"preinfusionTime", "preinfusionFlowRate", "preinfusionStopPressure",
                                                "holdTime", "simpleDeclineTime",
                                                "tempStart", "tempPreinfuse", "tempHold", "tempDecline"}) {
                        if (paramsJson.contains(key))
                            result[key] = paramsJson[key];
                    }
                    if (editorType == "pressure") {
                        for (const char* key : {"espressoPressure", "pressureEnd", "limiterValue", "limiterRange"}) {
                            if (paramsJson.contains(key))
                                result[key] = paramsJson[key];
                        }
                    } else {
                        for (const char* key : {"holdFlow", "flowEnd", "limiterValue", "limiterRange"}) {
                            if (paramsJson.contains(key))
                                result[key] = paramsJson[key];
                        }
                    }
                }
            }

            // #992: unit-suffixed aliases per the MCP convention. The un-suffixed
            // names stay because they are profiles_edit_params' write keys.
            static const QPair<const char*, const char*> suffixAliases[] = {
                {"tempStart", "tempStartC"},
                {"tempPreinfuse", "tempPreinfuseC"},
                {"tempHold", "tempHoldC"},
                {"tempDecline", "tempDeclineC"},
                {"fillTemperature", "fillTemperatureC"},
                {"pourTemperature", "pourTemperatureC"},
                {"infusePressure", "infusePressureBar"},
                {"pourPressure", "pourPressureBar"},
                {"espressoPressure", "espressoPressureBar"},
                {"pressureEnd", "pressureEndBar"},
                {"preinfusionStopPressure", "preinfusionStopPressureBar"},
                {"pourFlow", "pourFlowMlPerSec"},
                {"holdFlow", "holdFlowMlPerSec"},
                {"flowEnd", "flowEndMlPerSec"},
                {"preinfusionFlowRate", "preinfusionFlowRateMlPerSec"},
                {"infuseTime", "infuseTimeSec"},
                {"preinfusionTime", "preinfusionTimeSec"},
                {"holdTime", "holdTimeSec"},
                {"simpleDeclineTime", "simpleDeclineTimeSec"},
                {"rampTime", "rampTimeSec"},
                {"infuseWeight", "infuseWeightG"},
                {"targetWeight", "targetWeightG"},
                {"infuseVolume", "infuseVolumeMl"},
                {"targetVolume", "targetVolumeMl"},
            };
            for (const auto& pair : suffixAliases) {
                const QString src = QString::fromLatin1(pair.first);
                if (result.contains(src))
                    result[QString::fromLatin1(pair.second)] = result.value(src);
            }

            return result;
        },
        "read", McpTierCore);

    registry->registerTool(
        "profiles_edit_params",
        "Edit the current profile's parameters using the same code path as the app's editor. "
        "Unspecified top-level fields keep their current values. If supplied, 'steps' replaces all frames. "
        "For dflow/aflow/pressure/flow profiles: accepts profile params, regenerates frames via uploadProfileFromParams(). "
        "For advanced profiles: accepts profile-level fields and a 'steps' array of frame objects via uploadProfile(). "
        "Call profiles_get_params first to see which fields are available for the current editor type.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"targetWeight", QJsonObject{{"type", "number"}, {"description", "Stop at weight (grams)"}}},
                {"espressoTemperature", QJsonObject{{"type", "number"}, {"description", "Any editor: save this brew temperature (Celsius) to the profile, shifting every frame"}}},
                {"targetVolume", QJsonObject{{"type", "number"}, {"description", "Stop at volume (mL, 0=disabled)"}}},
                {"dose", QJsonObject{{"type", "number"}, {"description", "Recommended dose, grams 0-100; 0 clears it. Must be a number — a string is rejected"}}},
                {"fillTemperature", QJsonObject{{"type", "number"}, {"description", "Fill water temperature (Celsius)"}}},
                {"infusePressure", QJsonObject{{"type", "number"}, {"description", "Soak pressure (bar)"}}},
                {"infuseTime", QJsonObject{{"type", "number"}, {"description", "Soak duration (seconds, 0=no soak)"}}},
                {"infuseWeight", QJsonObject{{"type", "number"}, {"description", "Weight to exit infuse (grams, 0=disabled)"}}},
                {"infuseVolume", QJsonObject{{"type", "number"}, {"description", "Max volume during infuse (mL)"}}},
                {"pourTemperature", QJsonObject{{"type", "number"}, {"description", "Pour water temperature (Celsius)"}}},
                {"pourPressure", QJsonObject{{"type", "number"}, {"description", "Pressure limit/cap (bar)"}}},
                {"pourFlow", QJsonObject{{"type", "number"}, {"description", "Extraction flow setpoint (mL/s)"}}},
                {"rampTime", QJsonObject{{"type", "number"}, {"description", "A-Flow: ramp duration (seconds)"}}},
                {"rampDownEnabled", QJsonObject{{"type", "boolean"}, {"description", "A-Flow: split pressure ramp into up+decline"}}},
                {"flowExtractionUp", QJsonObject{{"type", "boolean"}, {"description", "A-Flow: flow ramps up during extraction"}}},
                {"secondFillEnabled", QJsonObject{{"type", "boolean"}, {"description", "A-Flow: add 2nd fill+pause before pressure ramp"}}},
                {"preinfusionTime", QJsonObject{{"type", "number"}, {"description", "Preinfusion duration (seconds)"}}},
                {"preinfusionFlowRate", QJsonObject{{"type", "number"}, {"description", "Preinfusion flow rate (mL/s)"}}},
                {"preinfusionStopPressure", QJsonObject{{"type", "number"}, {"description", "Exit preinfusion at this pressure (bar)"}}},
                {"holdTime", QJsonObject{{"type", "number"}, {"description", "Hold phase duration (seconds)"}}},
                {"espressoPressure", QJsonObject{{"type", "number"}, {"description", "Pressure setpoint (bar)"}}},
                {"holdFlow", QJsonObject{{"type", "number"}, {"description", "Flow setpoint (mL/s)"}}},
                {"simpleDeclineTime", QJsonObject{{"type", "number"}, {"description", "Decline phase duration (seconds)"}}},
                {"pressureEnd", QJsonObject{{"type", "number"}, {"description", "End pressure for decline (bar)"}}},
                {"flowEnd", QJsonObject{{"type", "number"}, {"description", "End flow for decline (mL/s)"}}},
                {"limiterValue", QJsonObject{{"type", "number"}, {"description", "Flow/pressure limiter"}}},
                {"limiterRange", QJsonObject{{"type", "number"}, {"description", "Limiter P/I range"}}},
                {"tempStart", QJsonObject{{"type", "number"}, {"description", "Start temperature (Celsius)"}}},
                {"tempPreinfuse", QJsonObject{{"type", "number"}, {"description", "Preinfusion temperature (Celsius)"}}},
                {"tempHold", QJsonObject{{"type", "number"}, {"description", "Hold temperature (Celsius)"}}},
                {"tempDecline", QJsonObject{{"type", "number"}, {"description", "Decline temperature (Celsius)"}}},
                {"title", QJsonObject{{"type", "string"}, {"description", "Profile title (advanced editor only)"}}},
                {"author", QJsonObject{{"type", "string"}, {"description", "Profile author (advanced editor only)"}}},
                {"espresso_temperature", QJsonObject{{"type", "number"}, {"description", "Advanced: base espresso temperature (Celsius)"}}},
                {"target_weight", QJsonObject{{"type", "number"}, {"description", "Advanced: target weight (grams)"}}},
                {"target_volume", QJsonObject{{"type", "number"}, {"description", "Advanced: target volume (mL)"}}},
                {"notes", QJsonObject{{"type", "string"}, {"description", "Advanced: profile notes text"}}},
                // No `has_recommended_dose` / `recommended_dose`: `dose` is the
                // one spelling on every editor type (dose-source-precedence).
                {"tank_desired_water_temperature", QJsonObject{{"type", "number"}, {"description", "Advanced: tank water temperature (Celsius)"}}},
                {"maximum_flow_range_advanced", QJsonObject{{"type", "number"}, {"description", "Advanced: flow limiter range (mL/s)"}}},
                {"maximum_pressure_range_advanced", QJsonObject{{"type", "number"}, {"description", "Advanced: pressure limiter range (bar)"}}},
                {"preinfuse_frame_count", QJsonObject{{"type", "integer"}, {"description", "Advanced: number of preinfusion frames for BLE header (de1app defaults to 0)"}}},
                {"steps", QJsonObject{{"type", "array"}, {"description", "Advanced: complete replacement array. Edit the full frames returned by profiles_get_params."}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            QString editorType = profileManager->currentEditorType();

            QStringList ignoredKeys;      // not a field of this editor type
            QStringList retiredKeys;      // recognised once, now replaced by `dose`

            QJsonObject remaining = args;

            // Retired spellings, stripped explicitly: nothing validates incoming
            // keys against the schema, so the advanced branch's map loop would
            // otherwise still apply them.
            for (const QString& retired : {QStringLiteral("recommended_dose"),
                                           QStringLiteral("has_recommended_dose")}) {
                if (remaining.contains(retired)) {
                    remaining.remove(retired);
                    retiredKeys << retired;
                }
            }

            // espressoTemperature is Brew Settings' Update Profile and must come alone:
            // with other keys the params path below rebuilds Pressure/Flow frames from
            // temperature params the shift never touched, undoing it.
            if (remaining.contains(QStringLiteral("espressoTemperature"))) {
                const QJsonValue raw = remaining.value(QStringLiteral("espressoTemperature"));
                int otherKeys = 0;
                for (auto it = remaining.begin(); it != remaining.end(); ++it)
                    if (it.key() != QLatin1String("confirmed") && it.key() != QLatin1String("espressoTemperature"))
                        otherKeys++;
                if (otherKeys > 0 || !retiredKeys.isEmpty()) {
                    result["success"] = false;
                    result["error"] = QStringLiteral("Send 'espressoTemperature' on its own; nothing was changed.");
                    return result;
                }
                if (!raw.isDouble() || !ProfileManager::isBrewTemperatureInRange(raw.toDouble())) {
                    result["success"] = false;
                    result["error"] = QStringLiteral("'espressoTemperature' must be a number between %1 and %2 °C.")
                                          .arg(ProfileManager::kMinBrewTemperatureC)
                                          .arg(ProfileManager::kMaxBrewTemperatureC);
                    return result;
                }
                const bool readOnly = profileManager->isCurrentProfileReadOnly();
                const bool hasFile = !profileManager->baseProfileName().isEmpty();
                const bool saved = profileManager->applyTemperatureToProfile(raw.toDouble());
                result["editorType"] = editorType;
                result["saved"] = saved;
                if (saved || readOnly || !hasFile) {
                    result["success"] = true;
                    result["message"] = uploadNote(*profileManager) + (saved
                        ? QStringLiteral(" Profile temperature saved.")
                        : readOnly
                            ? QStringLiteral(" This profile is read-only: save a copy "
                                             "with profiles_save (filename + title) to keep it.")
                            : QStringLiteral(" Call profiles_save to persist."));
                } else {
                    result["success"] = false;
                    result["error"] = QStringLiteral("The temperature is set for the next shot, but saving the "
                                                     "profile failed.");
                }
                return result;
            }

            // Reject the entire edit before even a co-submitted dose can change the profile.
            if (editorType == "advanced" && remaining.contains("steps")) {
                const QString error = advancedStepsError(remaining.value("steps"));
                if (!error.isEmpty())
                    return QJsonObject{{"success", false}, {"error", error}};
            }

            // `dose` is handled here for BOTH paths, before anything else looks at
            // the incoming keys: it writes recommended_dose plus its enabled flag,
            // and is not a ProfileParams key, so the params path would report it
            // IGNORED. Clamped because Profile::setRecommendedDose is a bare
            // assignment.
            //
            // VALIDATED, not coerced: toDouble() answers 0 for a non-number, which
            // clears the recommendation. normalizeArguments already coerces "18";
            // what survives it ("heavy", null, an object) would silently delete
            // the dose and report success.
            bool doseApplied = false;
            if (remaining.contains(QStringLiteral("dose"))) {
                const QJsonValue raw = remaining.take(QStringLiteral("dose"));
                if (!raw.isDouble()) {
                    result["success"] = false;
                    result["error"] = QStringLiteral(
                        "'dose' must be a number in grams (0-100); 0 clears the "
                        "recommendation. Received a value that is not numeric.");
                    return result;
                }
                const double d = qBound(0.0, raw.toDouble(), 100.0);
                if (!qFuzzyCompare(1.0 + d, 1.0 + raw.toDouble())) {
                    result["adjustedFields"] = QJsonArray{QStringLiteral("dose")};
                    result["adjustedNote"] =
                        QStringLiteral("dose %1 is outside 0-100 g and was clamped to %2.")
                            .arg(raw.toDouble()).arg(d);
                }
                profileManager->setCurrentProfileRecommendedDose(d);
                doseApplied = true;
            }

            // The schema offers both spellings; uploadProfile() reads the profile's own.
            if (editorType == QLatin1String("advanced")) {
                for (const auto& [camel, snake] : {std::pair{"targetWeight", "target_weight"},
                                                   std::pair{"targetVolume", "target_volume"}}) {
                    if (remaining.contains(QLatin1String(camel)))
                        remaining.insert(QLatin1String(snake), remaining.take(QLatin1String(camel)));
                }
            }

            // Reported, or an edit the editor drops reads as one that took effect (e.g.
            // the removed fillPressure/fillFlow/fillTimeout/infuseEnabled).
            QVariantMap currentParams = editorType == QLatin1String("advanced")
                ? QVariantMap() : profileManager->getOrConvertProfileParams();
            int actionableKeys = 0;
            for (const QString& key : remaining.keys()) {
                if (key == QLatin1String("confirmed"))
                    continue;
                if (editorType == QLatin1String("advanced") ? advancedEditKeys().contains(key)
                                                            : currentParams.contains(key)) {
                    actionableKeys++;
                } else {
                    ignoredKeys << key;
                    remaining.remove(key);
                }
            }

            // Falling through would still dirty the profile and rewrite _current.json
            // for an edit that changed nothing.
            if (!doseApplied && actionableKeys == 0 && !retiredKeys.isEmpty()) {
                result["success"] = false;
                result["retiredFields"] = QJsonArray::fromStringList(retiredKeys);
                result["error"] =
                    QStringLiteral("Nothing was changed: %1 no longer set the per-profile dose. "
                                   "Use 'dose' (grams, 0-100), which sets the value and enables "
                                   "the recommendation, on every editor type.")
                        .arg(retiredKeys.join(QStringLiteral(", ")));
                return result;
            }

            if (!doseApplied && actionableKeys == 0 && !ignoredKeys.isEmpty()) {
                result["success"] = false;
                result["ignoredFields"] = QJsonArray::fromStringList(ignoredKeys);
                result["error"] =
                    QStringLiteral("Nothing was changed: %1 not recognised for this %2 profile. "
                                   "Call profiles_get_params to see its fields.")
                        .arg(ignoredKeys.join(QStringLiteral(", ")), editorType);
                return result;
            }

            if (editorType == "advanced") {
                // Same path as ProfileEditorPage.
                QVariantMap profileData = profileManager->getCurrentProfile();
                for (auto it = remaining.begin(); it != remaining.end(); ++it) {
                    if (it.key() == "confirmed") continue;
                    profileData[it.key()] = it.value().toVariant();
                }
                profileManager->uploadProfile(profileData);
                profileManager->uploadCurrentProfile();  // MCP is one-shot, upload immediately
            } else {
                // Same path as DFlowEditorPage/SimpleProfileEditorPage.
                for (auto it = remaining.begin(); it != remaining.end(); ++it) {
                    if (it.key() == "confirmed") continue;
                    currentParams[it.key()] = it.value().toVariant();
                }
                profileManager->uploadProfileFromParams(currentParams);
                profileManager->uploadCurrentProfile();  // MCP is one-shot, upload immediately
            }

            result["success"] = true;
            if (!retiredKeys.isEmpty()) {
                // These are not typos, so "unrecognised" alone would send the
                // caller hunting for one. Name the replacement instead.
                result["retiredFields"] = QJsonArray::fromStringList(retiredKeys);
                result["retiredNote"] =
                    QStringLiteral("%1 no longer set the per-profile dose. Use 'dose' "
                                   "(grams, 0-100), which sets the value and enables the "
                                   "recommendation, on every editor type.")
                        .arg(retiredKeys.join(QStringLiteral(", ")));
            }
            // Caveats ride on `message` too: most clients read only `message`
            // and `success`.
            QStringList caveats;
            if (!ignoredKeys.isEmpty())
                caveats << QStringLiteral("%1 unrecognised field(s) were IGNORED: %2")
                               .arg(ignoredKeys.size()).arg(ignoredKeys.join(QStringLiteral(", ")));
            if (!retiredKeys.isEmpty())
                caveats << QStringLiteral("%1 no longer set the per-profile dose (use 'dose')")
                               .arg(retiredKeys.join(QStringLiteral(", ")));
            QString message = QStringLiteral("Profile updated. ") + uploadNote(*profileManager);
            if (!caveats.isEmpty())
                message += QStringLiteral(" But %1.").arg(caveats.join(QStringLiteral("; ")));
            result["message"] = message + QStringLiteral(" Call profiles_save to persist.");
            if (!ignoredKeys.isEmpty())
                result["ignoredFields"] = QJsonArray::fromStringList(ignoredKeys);
            result["modified"] = true;
            result["editorType"] = editorType;
            return result;
        },
        "settings", McpTierCore);

    registry->registerTool(
        "profiles_save",
        "Save the current (modified) profile to disk. Without calling this, edits from profiles_edit_params "
        "are active on the machine but will be lost if another profile is loaded. "
        "Saves under the current filename by default, or provide a new filename/title to Save As a copy.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"filename", QJsonObject{{"type", "string"}, {"description", "New filename for Save As (without .json). Omit to save in place."}}},
                {"title", QJsonObject{{"type", "string"}, {"description", "New title for Save As. Required when filename is provided."}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            bool isSaveAs = args.contains("filename");
            if (isSaveAs) {
                QString filename = args["filename"].toString();
                QString title = args["title"].toString();
                if (filename.isEmpty()) {
                    result["error"] = "filename cannot be empty";
                    return result;
                }
                if (title.isEmpty()) {
                    result["error"] = "title is required for Save As";
                    return result;
                }
                // Leading-underscore names are reserved for internal files
                // (_current.json); ProfileStorage::listProfiles hides them, so
                // the saved profile would be invisible.
                if (filename.startsWith(QLatin1Char('_'))) {
                    result["error"] = "filename cannot start with underscore "
                        "(reserved for internal files). Use a name like '"
                        + filename.mid(1) + "' instead.";
                    return result;
                }
                if (profileManager->isBuiltInFilename(filename)) {
                    result["error"] = "Cannot save with filename '" + filename +
                        "' because it conflicts with a built-in profile. Choose a different name.";
                    return result;
                }

                // Tool handlers run on the main thread (via ShotServer), so call directly.
                bool success = profileManager->saveProfileAs(filename, title);

                if (success) {
                    result["success"] = true;
                    result["message"] = "Profile saved as: " + title;
                    result["filename"] = filename;
                } else {
                    result["error"] = "Failed to save profile as: " + filename;
                }
            } else {
                // Not currentProfileName(): it carries a * prefix when modified.
                QString currentFilename = profileManager->baseProfileName();
                if (currentFilename.isEmpty()) {
                    result["error"] = "No active profile to save";
                    return result;
                }
                if (profileManager->isCurrentProfileReadOnly()) {
                    result["error"] = "Cannot save read-only profile in place. Use filename/title params for Save As with a new name.";
                    return result;
                }

                bool success = profileManager->saveProfile(currentFilename);

                if (success) {
                    result["success"] = true;
                    result["message"] = "Profile saved: " + currentFilename;
                    result["filename"] = currentFilename;
                } else {
                    result["error"] = "Failed to save profile: " + currentFilename;
                }
            }
            return result;
        },
        "settings", McpTierCore);

    registry->registerTool(
        "profiles_delete",
        "Delete a user or downloaded profile. For built-in profiles, this removes any local overrides "
        "and reverts to the original built-in version (the profile itself cannot be deleted). "
        "After deletion, the profile list is refreshed. If the deleted profile was the active one, "
        "call profiles_set_active to switch to another.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename to delete (without .json)"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }},
            {"required", QJsonArray{"filename"}}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            QString filename = args["filename"].toString();
            if (filename.isEmpty()) {
                result["error"] = "filename is required";
                return result;
            }

            if (!profileManager->profileExists(filename)) {
                result["error"] = "Profile not found: " + filename;
                return result;
            }

            if (filename == profileManager->baseProfileName()) {
                result["error"] = "Cannot delete the currently-active profile '" + filename +
                    "'. Call profiles_set_active with a different profile first, then retry.";
                result["filename"] = filename;
                return result;
            }

            bool deleted = profileManager->deleteProfile(filename);
            if (deleted) {
                result["success"] = true;
                result["message"] = "Profile deleted: " + filename;
            } else if (profileManager->profileExists(filename)) {
                // Still exists: a built-in, whose overrides were removed.
                result["success"] = true;
                result["message"] = "Local overrides removed — profile reverted to built-in version: " + filename;
                result["reverted"] = true;
            } else {
                result["error"] = "Failed to delete profile: " + filename;
            }
            result["filename"] = filename;
            return result;
        },
        "settings", McpTierCore);

    registry->registerTool(
        "profiles_rename",
        "Rename a user or downloaded profile in place. Changes only the profile's display title and "
        "keeps the same filename, so favorites, auto-load, and the selected list stay intact. "
        "Built-in profiles are read-only and cannot be renamed — use profiles_save with a new "
        "filename/title to make an editable copy instead.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename to rename (without .json)"}}},
                {"title", QJsonObject{{"type", "string"}, {"description", "New display title for the profile"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }},
            {"required", QJsonArray{"filename", "title"}}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            QString filename = args["filename"].toString();
            QString newTitle = args["title"].toString().trimmed();
            if (filename.isEmpty()) {
                result["error"] = "filename is required";
                return result;
            }
            if (newTitle.isEmpty()) {
                result["error"] = "title is required";
                return result;
            }

            if (!profileManager->profileExists(filename)) {
                result["error"] = "Profile not found: " + filename;
                return result;
            }

            if (profileManager->isBuiltInFilename(filename)) {
                result["error"] = "Cannot rename built-in profile '" + filename +
                    "'. Built-in profiles are read-only — use profiles_save with a new "
                    "filename/title to make an editable copy instead.";
                result["filename"] = filename;
                return result;
            }

            bool success = profileManager->renameProfile(filename, newTitle);
            if (success) {
                result["success"] = true;
                result["message"] = "Profile renamed to: " + newTitle;
                result["filename"] = filename;
                result["title"] = newTitle;
            } else {
                result["error"] = "Failed to rename profile: " + filename;
            }
            return result;
        },
        "settings", McpTierCore);

    registry->registerTool(
        "profiles_create",
        "Create a new blank profile with the given editor type and title. "
        "Uses the same creation functions as the QML UI. "
        "The new profile becomes active and can be edited via profiles_edit_params.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"editorType", QJsonObject{{"type", "string"}, {"description", "Editor type: dflow, aflow, pressure, flow, or advanced"}}},
                {"title", QJsonObject{{"type", "string"}, {"description", "Profile title"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }},
            {"required", QJsonArray{"editorType", "title"}}
        },
        [profileManager](const QJsonObject& args) -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                result["error"] = "Controller not available";
                return result;
            }

            QString editorType = args["editorType"].toString();
            QString title = args["title"].toString();
            if (title.isEmpty()) {
                result["error"] = "title is required";
                return result;
            }

            // The title prefix is how the editor type is detected (DFlowEditorPage always adds it).
            if (editorType == "dflow" && !title.startsWith("D-Flow")) {
                title = "D-Flow / " + title;
            } else if (editorType == "aflow" && !title.startsWith("A-Flow")) {
                title = "A-Flow / " + title;
            }

            if (editorType == "dflow") {
                profileManager->createNewDFlowProfile(title);
            } else if (editorType == "aflow") {
                profileManager->createNewAFlowProfile(title);
            } else if (editorType == "pressure") {
                profileManager->createNewPressureProfile(title);
            } else if (editorType == "flow") {
                profileManager->createNewFlowProfile(title);
            } else if (editorType == "advanced") {
                profileManager->createNewProfile(title);
            } else {
                result["error"] = "Invalid editorType: " + editorType + ". Must be dflow, aflow, pressure, flow, or advanced.";
                return result;
            }

            result["success"] = true;
            result["message"] = "Profile created: " + title + "."
                + (profileManager->isShotLatched() ? QLatin1Char(' ') + mcpShotInProgressNote() : QString());
            result["editorType"] = editorType;
            result["filename"] = profileManager->baseProfileName();
            return result;
        },
        "settings", McpTierCore);
}
