// MCP tool for profiles: thin calls to the services behind the profile list and the profile editors.

#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../controllers/profilemanager.h"
#include "../profile/profileeditmodel.h"
#include "../profile/temperatureranges.h"
#include "rep_profileservice_source.h"
#include "rep_visualizerprofileimportservice_source.h"

#include <QJsonArray>

namespace {

// `editors` is a letter for each editor that shows the field: D-Flow, A-Flow, Pressure, Flow and
// advanced (X). `param` names it among a parameter editor's values, `field` in the profile itself.
struct Field {
    const char* argument;
    const char* editors;
    const char* param;
    const char* field;
    QJsonObject schema;
};

const QVector<Field>& fields()
{
    const QJsonObject number{{"type", "number"}}, text{{"type", "string"}};
    // 0 = no heating, as the steam and leak test profiles have.
    const QJsonObject temperature{{"type", "number"}, {"minimum", 0}, {"maximum", BrewTemperature::kMaxC}};
    static const QVector<Field> all{
        {"targetWeightG", "DAPFX", "targetWeight", "target_weight", number},
        {"targetVolumeMl", "DAPFX", "targetVolume", "target_volume", {{"type", "number"}, {"description", "0 = off"}}},
        {"notes", "DAPFX", nullptr, "profile_notes", text},
        {"author", "DAPFX", nullptr, "author", text},
        {"beverageType", "DAPFX", nullptr, "beverage_type", text},
        {"fillTemperatureC", "DA", "fillTemperature", nullptr, temperature},
        {"infusePressureBar", "DA", "infusePressure", nullptr, {{"type", "number"}, {"description", "Soak pressure"}}},
        {"infuseTimeSec", "DA", "infuseTime", nullptr, {{"type", "number"}, {"description", "Soak time; 0 = no soak"}}},
        {"infuseWeightG", "DA", "infuseWeight", nullptr, {{"type", "number"}, {"description", "Weight that ends the soak; 0 = off"}}},
        {"infuseVolumeMl", "DA", "infuseVolume", nullptr, {{"type", "number"}, {"description", "Volume that ends the soak"}}},
        {"pourTemperatureC", "DA", "pourTemperature", nullptr, temperature},
        {"pourPressureBar", "DA", "pourPressure", nullptr, {{"type", "number"}, {"description", "Pressure limit of the pour"}}},
        {"pourFlowMlPerSec", "DA", "pourFlow", nullptr, number},
        {"rampTimeSec", "A", "rampTime", nullptr, number},
        {"rampDownEnabled", "A", "rampDownEnabled", nullptr, {{"type", "boolean"}, {"description", "Split the pressure ramp into up and decline"}}},
        {"flowExtractionUp", "A", "flowExtractionUp", nullptr, {{"type", "boolean"}, {"description", "Flow rises during the extraction"}}},
        {"secondFillEnabled", "A", "secondFillEnabled", nullptr, {{"type", "boolean"}, {"description", "A second fill and pause before the ramp"}}},
        {"preinfusionTimeSec", "PF", "preinfusionTime", nullptr, number},
        {"preinfusionFlowMlPerSec", "PF", "preinfusionFlowRate", nullptr, number},
        {"preinfusionStopPressureBar", "PF", "preinfusionStopPressure", nullptr, number},
        {"espressoPressureBar", "P", "espressoPressure", nullptr, number},
        {"pressureEndBar", "P", "pressureEnd", nullptr, {{"type", "number"}, {"description", "Pressure at the end of the decline"}}},
        {"holdFlowMlPerSec", "F", "holdFlow", nullptr, number},
        {"flowEndMlPerSec", "F", "flowEnd", nullptr, {{"type", "number"}, {"description", "Flow at the end of the decline"}}},
        {"holdTimeSec", "PF", "holdTime", nullptr, number},
        {"declineTimeSec", "PF", "simpleDeclineTime", nullptr, number},
        {"limiterValue", "PF", "limiterValue", nullptr, {{"type", "number"}, {"description", "Pressure profile: flow limit, mL/s. Flow profile: pressure limit, bar"}}},
        {"limiterRange", "PF", "limiterRange", nullptr, number},
        {"tempStepsEnabled", "PF", "tempStepsEnabled", nullptr, {{"type", "boolean"}, {"description", "false = tempStartC for the whole shot"}}},
        {"tempStartC", "PF", "tempStart", nullptr, temperature},
        {"tempPreinfuseC", "PF", "tempPreinfuse", nullptr, temperature},
        {"tempHoldC", "PF", "tempHold", nullptr, temperature},
        {"tempDeclineC", "PF", "tempDecline", nullptr, temperature},
        {"tankTemperatureC", "X", nullptr, "tank_desired_water_temperature", number},
        {"flowLimiterRangeMlPerSec", "X", nullptr, "maximum_flow_range_advanced", number},
        {"pressureLimiterRangeBar", "X", nullptr, "maximum_pressure_range_advanced", number},
        {"preinfuseFrameCount", "X", nullptr, "preinfuse_frame_count", {{"type", "integer"}, {"description", "Leading steps that count as preinfusion"}}},
        {"steps", "X", nullptr, "steps", {{"type", "array"}, {"description", "Every step, replacing them all; edit the full ones from get"}}},
    };
    return all;
}

QChar editorLetter(const QString& editorType)
{
    static const QHash<QString, QChar> kLetters{{"dflow", 'D'}, {"aflow", 'A'}, {"pressure", 'P'}, {"flow", 'F'}};
    return kLetters.value(editorType, 'X');
}

bool shownBy(const Field& field, const QString& editorType)
{
    return QLatin1String(field.editors).contains(editorLetter(editorType));
}

QString failureText(const QString& reason)
{
    static const QHash<QString, QString> kTexts{
        {"machineBusy", "The machine is running; edit the profile when it is idle"},
        {"profileNotFound", "There is no profile with that filename"},
        {"readOnly", "Built-in profiles cannot be changed; save it under a new title"},
        {"builtInFilename", "A built-in profile has that title; choose another"},
        {"alreadyExists", "Another profile has that title; choose another"},
        {"duplicateFailed", "Another profile has that title; choose another"},
        {"renameFailed", "Not renamed: a built-in profile cannot be, nor can a title be empty"},
        {"deleteFailed", "A built-in profile cannot be deleted; a changed copy of it, if there was one, was removed"},
        {"profileInUse", "That profile is in use; activate another before deleting it"},
        {"loadFailed", "The profile could not be loaded; use get to see which one is active"},
        {"importFailed", "Visualizer has no such shot, or its profile could not be read"},
        {"invalidShareCode", "A share code has four characters"},
        {"invalidShotId", "That is not a Visualizer shot id"}};
    return kTexts.value(reason, QStringLiteral("The profile request was not accepted (%1)").arg(reason));
}

QString stepsError(const QJsonArray& steps)
{
    if (steps.isEmpty() || steps.size() > Profile::MAX_FRAMES)
        return QStringLiteral("steps must hold every step, 1 to %1 of them").arg(Profile::MAX_FRAMES);
    static const QStringList kTexts{"name", "pump", "sensor", "transition"};
    static const QStringList kNumbers{"temperature", "pressure", "flow", "seconds", "volume"};
    static const QStringList kExits{"exit_pressure_over", "exit_pressure_under", "exit_flow_over", "exit_flow_under",
                                    "exit_weight"};
    static const QStringList kOptionalNumbers = kExits + QStringList{"max_flow_or_pressure", "max_flow_or_pressure_range"};
    for (qsizetype i = 0; i < steps.size(); ++i) {
        const QJsonObject step = steps.at(i).toObject();
        const QString exit = QStringLiteral("exit_") + step["exit_type"].toString();
        QString wrong;
        for (const QString& key : kTexts)
            if (!step[key].isString() || (key != "name" && step[key].toString().isEmpty())) wrong = key;
        for (const QString& key : kNumbers)
            if (!step[key].isDouble()) wrong = key;
        for (const QString& key : kOptionalNumbers)
            if (step.contains(key) && !step[key].isDouble()) wrong = key;
        const double temperatureC = step["temperature"].toDouble();
        if (temperatureC < 0 || temperatureC > BrewTemperature::kMaxC) wrong = "temperature";
        if (step.contains("exit_if") && !step["exit_if"].isBool()) wrong = "exit_if";
        if (step["exit_if"].toBool() && (!kExits.contains(exit) || !step.contains(exit))) wrong = "exit_type";
        if (!wrong.isEmpty())
            return QStringLiteral("steps[%1].%2 is missing or not valid; send complete steps from get").arg(i).arg(wrong);
    }
    return {};
}

// The profile as its editor shows it.
QJsonObject profileJson(const QVariantMap& detail, bool withSteps)
{
    const Profile profile = ProfileEditModel::fromVariantMap(detail);
    const QString editorType = profile.editorType();
    const QVariantMap params = ProfileEditModel::paramsForProfile(profile);
    QJsonObject o{{"filename", detail.value("_sourceFilename").toString()}, {"title", profile.title()}, {"editorType", editorType},
                  {"readOnly", detail.value("read_only").toInt() == 1},
                  {"firstStepTemperatureC", profile.espressoTemperature()},
                  {"recommendedDoseG", profile.hasRecommendedDose() ? QJsonValue(profile.recommendedDose()) : QJsonValue()}};
    for (const Field& field : fields()) {
        if (!shownBy(field, editorType) || qstrcmp(field.argument, "steps") == 0)
            continue;
        const bool param = field.param && editorLetter(editorType) != 'X';
        o[QLatin1String(field.argument)] = QJsonValue::fromVariant(
            param ? params.value(QLatin1String(field.param)) : detail.value(QLatin1String(field.field)));
    }
    if (withSteps)
        o["steps"] = QJsonValue::fromVariant(detail.value("steps"));
    if (params.contains("warning"))
        o["warning"] = params.value("warning").toString();
    return o;
}

// Applies an edit's arguments, or says why it changes nothing.
QString applyEdit(Profile& profile, const QJsonObject& args)
{
    const QString editorType = profile.editorType();
    QVariantMap params, values;
    QStringList unknown = args.keys(), editable{"firstStepTemperatureC", "recommendedDoseG"};
    unknown.removeOne("action");
    for (const Field& field : fields()) {
        const QLatin1String argument(field.argument);
        if (!shownBy(field, editorType))
            continue;
        editable.append(argument);
        if (!unknown.removeOne(argument))
            continue;
        if (field.param && editorLetter(editorType) != 'X')
            params.insert(QLatin1String(field.param), args[argument].toVariant());
        else
            values.insert(QLatin1String(field.field), args[argument].toVariant());
    }
    if (unknown.removeOne("firstStepTemperatureC"))
        values.insert("espresso_temperature", args["firstStepTemperatureC"].toDouble());
    if (unknown.removeOne("recommendedDoseG")) {
        const double doseG = args["recommendedDoseG"].toDouble();
        values.insert("has_recommended_dose", doseG > 0);
        if (doseG > 0) values.insert("recommended_dose", doseG);
    }
    if (!unknown.isEmpty())
        return QStringLiteral("Nothing was changed: a %1 profile has no %2. It has %3.")
            .arg(editorType, unknown.join(", "), editable.join(", "));
    if (params.isEmpty() && values.isEmpty())
        return QStringLiteral("There is nothing to change; send at least one field.");
    if (args.contains("steps"))
        if (const QString error = stepsError(args["steps"].toArray()); !error.isEmpty())
            return error;
    if (!params.isEmpty()) {
        QVariantMap all = ProfileEditModel::paramsForProfile(profile);
        // A later step's temperature turns the steps on, as it does in the editor.
        for (const char* key : {"tempPreinfuse", "tempHold", "tempDecline"})
            if (params.contains(QLatin1String(key))) all["tempStepsEnabled"] = true;
        all.insert(params);
        if (ProfileEditModel::applyParams(profile, all))
            return QStringLiteral("This profile's steps do not follow the %1 layout, so its editor cannot change them.")
                .arg(editorType);
    }
    if (!values.isEmpty())
        ProfileEditModel::applyFields(profile, values);
    return {};
}

void profileRequest(const McpServices& services, const QString& operation, const QString& filename,
                    const QVariantMap& values, const McpRespond& respond,
                    const std::function<void(const QVariantMap&)>& done)
{
    ProfileStateSource* profiles = services.profiles;
    mcpCallService(profiles, &ProfileStateSource::operationCompleted,
        [=](const QString& requestId) {
            profiles->execute(requestId, operation, filename, values, profiles->catalogRevision());
        },
        [=](const QString&, const QString&, bool success, const QString& reason, const QVariantMap& result) {
            if (success) done(result);
            else respond({{"error", failureText(reason)}});
        });
}

// `filename` empty: the active profile, with its unsaved edits.
void withDetail(const McpServices& services, const QString& filename, const McpRespond& respond,
                const std::function<void(const QVariantMap&)>& done)
{
    ProfileStateSource* profiles = services.profiles;
    mcpCallService(profiles, &ProfileStateSource::profileDetailResult,
        [=](const QString& requestId) { profiles->requestProfileDetail(requestId, filename); },
        [=](const QString&, const QVariantMap& detail, const QString& reason) {
            if (reason.isEmpty()) done(detail);
            else respond({{"error", failureText(reason)}});
        });
}

QString machineNote(const ProfileManager& profiles)
{
    if (profiles.isShotLatched())
        return mcpShotInProgressNote();
    return profiles.uploadState() == ProfileManager::UploadState::Sent
        ? QStringLiteral("It is on the machine.") : QStringLiteral("The machine gets it when it is connected and idle.");
}

// `saveAsTitle` empty: over its own file.
void saveDraft(const McpServices& services, const QVariantMap& draft, const QString& revision,
               const QString& saveAsTitle, const McpRespond& respond)
{
    profileRequest(services, "saveDraft", {}, {{"draft", draft}, {"sourceRevision", revision},
                                               {"saveAsTitle", saveAsTitle}, {"overwriteRevision", QString()}},
                   respond, [=](const QVariantMap& result) {
        QJsonObject o = profileJson(result.value("detail").toMap(), false);
        o["success"] = true;
        o["message"] = QStringLiteral("Saved and active. ") + machineNote(*services.profileManager);
        respond(o);
    });
}

bool isFavorite(const McpServices& services, const QString& filename)
{
    const QVariantList favorites = services.profiles->favoriteProfiles();
    return std::any_of(favorites.cbegin(), favorites.cend(), [&](const QVariant& favorite) {
        return favorite.toMap().value("filename").toString() == filename;
    });
}

// A profile as list shows it.
QJsonObject profileRow(const McpServices& services, const QVariantMap& row)
{
    const QString filename = row.value("name").toString(), title = row.value("title").toString();
    const qsizetype slash = title.indexOf('/');
    return {{"filename", filename}, {"title", title}, {"editorType", row.value("editorType").toString()},
            {"readOnly", row.value("readOnly").toBool()}, {"favorite", isFavorite(services, filename)},
            {"autoLoad", filename == services.profiles->autoLoadProfileFilename()},
            {"category", slash > 0 ? QJsonValue(title.left(slash).trimmed()) : QJsonValue()}};
}

void answerRow(const McpServices& services, const QString& filename, const McpRespond& respond)
{
    for (const QVariant& value : services.profiles->allProfilesList())
        if (const QVariantMap row = value.toMap(); row.value("name").toString() == filename) {
            respond(profileRow(services, row));
            return;
        }
    respond({{"error", failureText("profileNotFound")}});
}

QJsonObject listProfiles(const McpServices& services, const QJsonObject& args)
{
    const QString contains = args["nameContains"].toString(), editorType = args["editorType"].toString();
    QStringList excluded;
    for (const QJsonValue& category : args["excludeCategories"].toArray())
        excluded.append(category.toString().toLower());
    QJsonArray rows;
    for (const QVariant& value : services.profiles->allProfilesList()) {
        const QJsonObject row = profileRow(services, value.toMap());
        if ((!editorType.isEmpty() && row["editorType"].toString() != editorType)
            || (!row["title"].toString().contains(contains, Qt::CaseInsensitive)
                && !row["filename"].toString().contains(contains, Qt::CaseInsensitive))
            || excluded.contains(row["category"].toString().toLower())
            || (args.contains("readOnly") && row["readOnly"] != args["readOnly"])
            || (args["favoritesOnly"].toBool() && !row["favorite"].toBool()))
            continue;
        rows.append(row);
    }
    return {{"profiles", rows}, {"count", rows.size()}, {"activeFilename", services.profiles->baseProfileName()}};
}

void importProfile(const McpServices& services, const QJsonObject& args, const McpRespond& respond)
{
    VisualizerProfileImportStateSource* importer = services.profileImport;
    const QString shareCode = args["shareCode"].toString(), title = args["title"].toString().trimmed();
    if (shareCode.isEmpty() == args["visualizerShotId"].toString().isEmpty()) {
        respond({{"error", "Send either shareCode or visualizerShotId"}});
        return;
    }
    QVariantMap arguments = shareCode.isEmpty() ? QVariantMap{{"shotId", args["visualizerShotId"].toString()}}
                                                : QVariantMap{{"shareCode", shareCode}};
    if (!title.isEmpty()) arguments.insert("name", title);
    auto duplicate = std::make_shared<QMetaObject::Connection>();
    auto refused = std::make_shared<bool>(false);
    mcpCallService(importer, &VisualizerProfileImportStateSource::operationCompleted,
        [=](const QString& requestId) {
            *duplicate = QObject::connect(importer, &VisualizerProfileImportStateSource::duplicateFound, importer,
                [=](const QString& id, const QString&) {
                    if (id != requestId) return;
                    *refused = true;
                    importer->execute(id, "cancelPending", {});
                });
            importer->execute(requestId, shareCode.isEmpty() ? "importFromShotId" : "importFromShareCode", arguments);
        },
        [=](const QString&, bool success, const QVariantMap& result, const QString& reason) {
            QObject::disconnect(*duplicate);
            if (success)
                respond({{"success", true}, {"title", result.value("title").toString()}});
            else
                respond({{"error", *refused ? QStringLiteral("You already have a profile with that title; send a new "
                                                             "title to import it under") : failureText(reason)}});
        });
}

} // namespace

void registerProfileTools(McpToolRegistry* registry, const McpServices& services)
{
    QJsonObject properties{
        {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename from list, without .json"}}},
        {"title", QJsonObject{{"type", "string"}, {"description", "New title. A D-Flow or A-Flow profile needs \"D-Flow / \" or \"A-Flow / \" in front to keep its editor; create adds it"}}},
        {"includeSteps", QJsonObject{{"type", "boolean"}, {"description", "get: also the machine steps of a D-Flow, A-Flow, pressure or flow profile"}}},
        {"editorType", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"pressure", "flow", "dflow", "aflow", "advanced"}},
            {"description", "create: its editor. list: only this kind"}}},
        {"nameContains", QJsonObject{{"type", "string"}, {"description", "list: part of the title or filename"}}},
        {"excludeCategories", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
            {"description", "list: title prefixes to leave out, e.g. [\"Tea\", \"Cleaning\", \"Pour over basket\"]"}}},
        {"readOnly", QJsonObject{{"type", "boolean"}, {"description", "list: true = only built-in profiles, false = only the user's"}}},
        {"favoritesOnly", QJsonObject{{"type", "boolean"}, {"description", "list"}}},
        {"favorite", QJsonObject{{"type", "boolean"}, {"description", "favorite: true adds it to the favorites, false takes it off"}}},
        {"shareCode", QJsonObject{{"type", "string"}, {"description", "import: a Visualizer share code, four characters"}}},
        {"visualizerShotId", QJsonObject{{"type", "string"}, {"description", "import: a Visualizer shot id"}}},
        {"firstStepTemperatureC", QJsonObject{{"type", "number"}, {"minimum", BrewTemperature::kMinC}, {"maximum", BrewTemperature::kMaxC},
            {"description", "edit: the first step's temperature; the other steps shift with it"}}},
        {"recommendedDoseG", QJsonObject{{"type", "number"}, {"minimum", 0}, {"maximum", 100}, {"description", "edit: 0 = none"}}}};
    for (const Field& field : fields())
        properties.insert(QLatin1String(field.argument), field.schema);

    const QVector<McpToolAction> profileActions{
        McpRegistryHelpers::syncAction("list", "read",
                                       [services](const QJsonObject& args) { return listProfiles(services, args); }),
        McpRegistryHelpers::asyncAction("get", "read", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            withDetail(services, filename, respond, [=](const QVariantMap& detail) {
                QJsonObject o = profileJson(detail, args["includeSteps"].toBool()
                                                        || detail.value("editorType").toString() == "advanced");
                o["active"] = filename.isEmpty() || filename == services.profiles->baseProfileName();
                if (filename.isEmpty()) o["unsavedChanges"] = services.profiles->profileModified();
                respond(o);
            });
        }),
        McpRegistryHelpers::asyncAction("edit", "settings", [services](const QJsonObject& args, McpRespond respond) {
            withDetail(services, {}, respond, [=](const QVariantMap& detail) {
                Profile profile = ProfileEditModel::fromVariantMap(detail);
                if (const QString error = applyEdit(profile, args); !error.isEmpty()) {
                    respond({{"error", error}});
                    return;
                }
                profileRequest(services, "tryDraft", {}, {{"draft", ProfileEditModel::toVariantMap(profile)},
                                                          {"sourceRevision", detail.value("_sourceRevision").toString()}},
                               respond, [=](const QVariantMap& result) {
                    QJsonObject o = profileJson(result.value("detail").toMap(), false);
                    o["success"] = true;
                    o["message"] = machineNote(*services.profileManager) + " Not saved yet: use save to keep it.";
                    respond(o);
                });
            });
        }).confirm(QStringLiteral("Change the active profile")),
        McpRegistryHelpers::asyncAction("save", "settings", [services](const QJsonObject& args, McpRespond respond) {
            withDetail(services, {}, respond, [=](const QVariantMap& detail) {
                saveDraft(services, detail, detail.value("_sourceRevision").toString(),
                          args["title"].toString().trimmed(), respond);
            });
        }).confirm(QStringLiteral("Save the active profile")),
        McpRegistryHelpers::asyncAction("create", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString editorType = args["editorType"].toString();
            QString title = args["title"].toString().trimmed();
            // The prefix is what makes a profile open in these editors.
            for (const auto& [type, prefix] : {std::pair{"dflow", "D-Flow"}, std::pair{"aflow", "A-Flow"}})
                if (editorType == QLatin1String(type) && !title.startsWith(QLatin1String(prefix)))
                    title = QStringLiteral("%1 / %2").arg(QLatin1String(prefix), title);
            saveDraft(services, ProfileEditModel::toVariantMap(ProfileEditModel::newEditorProfile(editorType, title)),
                      {}, title, respond);
        }).needs({"editorType", "title"}).confirm(QStringLiteral("Create a profile")),
        McpRegistryHelpers::asyncAction("duplicate", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString title = args["title"].toString().trimmed();
            profileRequest(services, "duplicate", args["filename"].toString(), {{"title", title}}, respond, [=](const QVariantMap&) {
                answerRow(services, services.profileManager->titleToFilename(title), respond);
            });
        }).needs({"filename", "title"}),
        McpRegistryHelpers::asyncAction("rename", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            profileRequest(services, "rename", filename, {{"title", args["title"].toString().trimmed()}}, respond,
                           [=](const QVariantMap&) { answerRow(services, filename, respond); });
        }).needs({"filename", "title"}).confirm(QStringLiteral("Rename a profile")),
        McpRegistryHelpers::asyncAction("favorite", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            if (isFavorite(services, filename) == args["favorite"].toBool())
                answerRow(services, filename, respond);
            else
                profileRequest(services, "toggleFavorite", filename, {}, respond,
                               [=](const QVariantMap&) { answerRow(services, filename, respond); });
        }).needs({"filename", "favorite"}),
        McpRegistryHelpers::asyncAction("delete", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            profileRequest(services, "delete", filename, {}, respond, [=](const QVariantMap&) {
                respond({{"success", true}, {"filename", filename}});
            });
        }).needs({"filename"}).confirm(QStringLiteral("Delete a profile")),
        McpRegistryHelpers::asyncAction("activate", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            profileRequest(services, "load", filename, {}, respond, [=](const QVariantMap&) {
                respond({{"success", true}, {"filename", filename}, {"message", machineNote(*services.profileManager)}});
            });
        }).needs({"filename"}).confirm(QStringLiteral("Change the active profile")),
        McpRegistryHelpers::asyncAction("auto_load", "settings", [services](const QJsonObject& args, McpRespond respond) {
            const QString filename = args["filename"].toString();
            // needs() would refuse the "" that picks none.
            if (!args.contains("filename") || (!filename.isEmpty() && !isFavorite(services, filename))) {
                respond({{"error", "auto_load needs the filename of a favorite, or \"\" for none; nothing was changed."}});
                return;
            }
            profileRequest(services, "setAutoLoad", {}, {{"filename", filename}}, respond, [=](const QVariantMap&) {
                respond({{"success", true}, {"autoLoadFilename", filename}});
            });
        }),
        McpRegistryHelpers::asyncAction("import", "settings", [services](const QJsonObject& args, McpRespond respond) {
            importProfile(services, args, respond);
        }).confirm(QStringLiteral("Import a profile from Visualizer")),
    };

    registry->registerActionTool(
        "profile",
        "The espresso profiles. get shows the active profile as its editor does, or another by filename. edit "
        "changes the active profile on the machine with the fields its editorType has, and save keeps the edit; "
        "save with a title makes a copy. Built-in profiles are read-only: save a copy. Only activate a profile "
        "when the user asks to switch. auto_load picks a favorite the app returns to on start, wake and "
        "inactivity, in place of any auto-load recipe; filename \"\" picks none.",
        QJsonObject{{"type", "object"}, {"properties", properties}},
        profileActions,
        McpTierCore);
}
