#include "profileeditmodel.h"

#include "profileanalyzer.h"
#include "profilegenerator.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
QVariantMap frameToMap(const ProfileFrame& frame)
{
    return {{QStringLiteral("name"), frame.name},
            {QStringLiteral("temperature"), frame.temperature},
            {QStringLiteral("sensor"), frame.sensor},
            {QStringLiteral("pump"), frame.pump},
            {QStringLiteral("transition"), frame.transition},
            {QStringLiteral("pressure"), frame.pressure},
            {QStringLiteral("flow"), frame.flow},
            {QStringLiteral("seconds"), frame.seconds},
            {QStringLiteral("volume"), frame.volume},
            {QStringLiteral("exit_if"), frame.exitIf},
            {QStringLiteral("exit_type"), frame.exitType},
            {QStringLiteral("exit_pressure_over"), frame.exitPressureOver},
            {QStringLiteral("exit_pressure_under"), frame.exitPressureUnder},
            {QStringLiteral("exit_flow_over"), frame.exitFlowOver},
            {QStringLiteral("exit_flow_under"), frame.exitFlowUnder},
            {QStringLiteral("exit_weight"), frame.exitWeight},
            {QStringLiteral("popup"), frame.popup},
            {QStringLiteral("max_flow_or_pressure"), frame.maxFlowOrPressure},
            {QStringLiteral("max_flow_or_pressure_range"), frame.maxFlowOrPressureRange}};
}

ProfileFrame frameFromMap(const QVariantMap& value)
{
    ProfileFrame frame;
    frame.name = value.value(QStringLiteral("name")).toString();
    frame.temperature = value.value(QStringLiteral("temperature"), 93.0).toDouble();
    frame.sensor = value.value(QStringLiteral("sensor"), QStringLiteral("coffee")).toString();
    frame.pump = value.value(QStringLiteral("pump"), QStringLiteral("pressure")).toString();
    frame.transition = value.value(QStringLiteral("transition"), QStringLiteral("fast")).toString();
    frame.pressure = value.value(QStringLiteral("pressure"), 9.0).toDouble();
    frame.flow = value.value(QStringLiteral("flow"), 2.0).toDouble();
    frame.seconds = value.value(QStringLiteral("seconds"), 30.0).toDouble();
    frame.volume = value.value(QStringLiteral("volume"), 0.0).toDouble();
    frame.exitIf = value.value(QStringLiteral("exit_if")).toBool();
    frame.exitType = value.value(QStringLiteral("exit_type")).toString();
    frame.exitPressureOver = value.value(QStringLiteral("exit_pressure_over")).toDouble();
    frame.exitPressureUnder = value.value(QStringLiteral("exit_pressure_under")).toDouble();
    frame.exitFlowOver = value.value(QStringLiteral("exit_flow_over")).toDouble();
    frame.exitFlowUnder = value.value(QStringLiteral("exit_flow_under")).toDouble();
    frame.exitWeight = value.value(QStringLiteral("exit_weight")).toDouble();
    frame.popup = value.value(QStringLiteral("popup")).toString();
    frame.maxFlowOrPressure = value.value(QStringLiteral("max_flow_or_pressure")).toDouble();
    frame.maxFlowOrPressureRange = value.value(QStringLiteral("max_flow_or_pressure_range"), 0.6).toDouble();
    return frame;
}

// The editors' map over a profile's JSON. Several map keys name one JSON key; the later
// one, which the editors write, wins.
QJsonObject withFields(QJsonObject object, const QVariantMap& values)
{
    static const QList<std::pair<QString, QString>> renamed{
        {QStringLiteral("notes"), QStringLiteral("notes")},
        {QStringLiteral("profile_notes"), QStringLiteral("notes")},
        {QStringLiteral("legacy_profile_type"), QStringLiteral("legacy_profile_type")},
        {QStringLiteral("profile_type"), QStringLiteral("legacy_profile_type")},
        {QStringLiteral("number_of_preinfuse_frames"), QStringLiteral("number_of_preinfuse_frames")},
        {QStringLiteral("preinfuse_frame_count"), QStringLiteral("number_of_preinfuse_frames")}};
    static const QStringList sameName{
        QStringLiteral("title"), QStringLiteral("author"), QStringLiteral("beverage_type"),
        QStringLiteral("target_weight"), QStringLiteral("target_volume"),
        QStringLiteral("espresso_temperature"), QStringLiteral("maximum_pressure"),
        QStringLiteral("maximum_flow"), QStringLiteral("minimum_pressure"),
        QStringLiteral("tank_temperature"), QStringLiteral("tank_desired_water_temperature"),
        QStringLiteral("maximum_flow_range_advanced"), QStringLiteral("maximum_pressure_range_advanced"),
        QStringLiteral("has_recommended_dose"), QStringLiteral("recommended_dose"),
        QStringLiteral("preinfusion_time"), QStringLiteral("preinfusion_flow_rate"),
        QStringLiteral("preinfusion_stop_pressure"), QStringLiteral("espresso_pressure"),
        QStringLiteral("espresso_hold_time"), QStringLiteral("espresso_decline_time"),
        QStringLiteral("pressure_end"), QStringLiteral("flow_profile_hold"),
        QStringLiteral("flow_profile_hold_time"), QStringLiteral("flow_profile_decline"),
        QStringLiteral("flow_profile_decline_time"), QStringLiteral("maximum_flow_range_default"),
        QStringLiteral("maximum_pressure_range_default"), QStringLiteral("temp_steps_enabled"),
        QStringLiteral("mode")};
    const auto copy = [&](const QString& from, const QString& to) {
        if (values.contains(from))
            object.insert(to, QJsonValue::fromVariant(values.value(from)));
    };
    for (const QString& name : sameName)
        copy(name, name);
    for (const auto& [from, to] : renamed)
        copy(from, to);
    if (values.contains(QStringLiteral("steps"))) {
        QJsonArray frames;
        for (const QVariant& step : values.value(QStringLiteral("steps")).toList())
            frames.append(frameFromMap(step.toMap()).toJson());
        object.insert(QStringLiteral("steps"), frames);
    }
    return object;
}
}

QVariantMap ProfileEditModel::toVariantMap(const Profile& profile)
{
    QVariantMap result;
    const QJsonObject json = profile.toJsonObject();
    for (auto it = json.constBegin(); it != json.constEnd(); ++it) {
        if (it.key() != QLatin1String("steps"))
            result.insert(it.key(), it.value().toVariant());
    }
    // The file/interop JSON format deliberately stores numeric fields as
    // strings for ecosystem compatibility. This map is the QML-facing model,
    // whose historical ProfileManager contract exposed these as numbers.
    static const QStringList numericFields{
        QStringLiteral("target_weight"), QStringLiteral("target_volume"),
        QStringLiteral("espresso_temperature"), QStringLiteral("maximum_pressure"),
        QStringLiteral("maximum_flow"), QStringLiteral("minimum_pressure"),
        QStringLiteral("tank_desired_water_temperature"), QStringLiteral("tank_temperature"),
        QStringLiteral("maximum_flow_range_advanced"), QStringLiteral("maximum_pressure_range_advanced"),
        QStringLiteral("recommended_dose"), QStringLiteral("preinfusion_time"),
        QStringLiteral("preinfusion_flow_rate"), QStringLiteral("preinfusion_stop_pressure"),
        QStringLiteral("espresso_pressure"), QStringLiteral("espresso_hold_time"),
        QStringLiteral("espresso_decline_time"), QStringLiteral("pressure_end"),
        QStringLiteral("flow_profile_hold"), QStringLiteral("flow_profile_hold_time"),
        QStringLiteral("flow_profile_decline"), QStringLiteral("flow_profile_decline_time"),
        QStringLiteral("maximum_flow_range_default"), QStringLiteral("maximum_pressure_range_default")
    };
    for (const QString& key : numericFields) {
        const QJsonValue value = json.value(key);
        if (value.isString())
            result.insert(key, profileJsonToDouble(value));
    }
    if (json.value(QStringLiteral("temperature_presets")).isArray()) {
        QVariantList presets;
        const QJsonArray values = json.value(QStringLiteral("temperature_presets")).toArray();
        presets.reserve(values.size());
        for (const QJsonValue& value : values)
            presets.append(profileJsonToDouble(value));
        result.insert(QStringLiteral("temperature_presets"), presets);
    }
    result.insert(QStringLiteral("profile_type"), profile.profileType());
    result.insert(QStringLiteral("beverage_type"), profile.beverageType());
    result.insert(QStringLiteral("editorType"), profile.editorType());
    result.insert(QStringLiteral("profile_notes"), profile.profileNotes());
    result.insert(QStringLiteral("mode"), profile.mode() == Profile::Mode::FrameBased
                      ? QStringLiteral("frame_based") : QStringLiteral("direct"));
    result.insert(QStringLiteral("maximum_flow_range_advanced"), profile.maximumFlowRangeAdvanced());
    result.insert(QStringLiteral("maximum_pressure_range_advanced"), profile.maximumPressureRangeAdvanced());
    result.insert(QStringLiteral("preinfuse_frame_count"), profile.preinfuseFrameCount());

    QVariantList steps;
    steps.reserve(profile.steps().size());
    for (qsizetype i = 0; i < profile.steps().size(); ++i) {
        QVariantMap step = frameToMap(profile.steps().at(i));
        // Derived, for display. fromVariantMap ignores it.
        step.insert(QStringLiteral("volume_can_end"), profile.stepVolumeCanEnd(i));
        steps.append(step);
    }
    result.insert(QStringLiteral("steps"), steps);
    // This source document carries ecosystem fields that the editor does not
    // expose. The draft reuses it as its lossless base when applying UI edits.
    result.insert(QStringLiteral("_profileJson"), profile.toJsonString());
    return result;
}

Profile ProfileEditModel::fromVariantMap(const QVariantMap& values, bool* ok)
{
    const QJsonDocument source = QJsonDocument::fromJson(
        values.value(QStringLiteral("_profileJson")).toString().toUtf8());
    const bool parsed = source.isObject() || values.contains(QStringLiteral("title"));
    if (ok) *ok = parsed;
    if (!parsed)
        return {};
    if (!source.isObject())
        return Profile::fromJson(QJsonDocument(withFields({}, values)));
    Profile profile = Profile::fromJson(source);
    applyFields(profile, values);
    return profile;
}

void ProfileEditModel::applyFields(Profile& profile, const QVariantMap& values)
{
    const QString stepsKey = QStringLiteral("steps");
    const QString temperatureKey = QStringLiteral("espresso_temperature");
    const QJsonObject before = profile.toJsonObject();
    const QJsonObject after = withFields(before, values);
    profile = Profile::fromJson(QJsonDocument(after));
    if (after.value(stepsKey) != before.value(stepsKey)) {
        if (!profile.steps().isEmpty())
            profile.setEspressoTemperature(profile.steps().first().temperature);
        return;
    }
    const double wasC = profileJsonToDouble(before.value(temperatureKey));
    const double nowC = profile.espressoTemperature();
    if (qAbs(nowC - wasC) > 0.001) {
        profile.setEspressoTemperature(wasC);
        profile.shiftTemperatureTo(nowC);
    }
}

bool ProfileEditModel::applyParams(Profile& profile, const QVariantMap& values,
                                   QStringList* validationIssues)
{
    ProfileParams params = ProfileParams::fromVariantMap(values);
    const QStringList issues = params.validate();
    if (validationIssues) *validationIssues = issues;
    params.clamp();
    const QString& type = profile.profileType();
    const bool simple = type == QLatin1String("settings_2a") || type == QLatin1String("settings_2b");
    if (simple) {
        const auto presets = QList<double>{params.tempStart, params.tempPreinfuse,
                                           params.tempHold, params.tempDecline};
        profile.setPreinfusionTime(params.preinfusionTime);
        profile.setPreinfusionFlowRate(params.preinfusionFlowRate);
        profile.setPreinfusionStopPressure(params.preinfusionStopPressure);
        profile.setTemperaturePresets(presets);
        const bool tempsDiffer = !qFuzzyCompare(params.tempStart, params.tempPreinfuse)
            || !qFuzzyCompare(params.tempStart, params.tempHold)
            || !qFuzzyCompare(params.tempStart, params.tempDecline);
        // Equal temperatures leave it on, as in de1app: it also adds the 2 s first step.
        const bool stepsOn = values.value(QStringLiteral("tempStepsEnabled"), profile.tempStepsEnabled()).toBool();
        profile.setTempStepsEnabled(stepsOn || tempsDiffer);
        profile.setEspressoHoldTime(params.holdTime);
        profile.setEspressoDeclineTime(params.simpleDeclineTime);
        if (type == QLatin1String("settings_2a")) {
            profile.setEspressoPressure(params.espressoPressure);
            profile.setPressureEnd(params.pressureEnd);
            profile.setMaximumFlow(params.limiterValue);
            profile.setMaximumFlowRangeDefault(params.limiterRange);
        } else {
            profile.setFlowProfileHoldTime(params.holdTime);
            profile.setFlowProfileDeclineTime(params.simpleDeclineTime);
            profile.setFlowProfileHold(params.holdFlow);
            profile.setFlowProfileDecline(params.flowEnd);
            profile.setMaximumPressure(params.limiterValue);
            profile.setMaximumPressureRangeDefault(params.limiterRange);
        }
        profile.setEspressoTemperature(params.tempStart);
        profile.regenerateSimpleFrames();
        profile.setTargetWeight(params.targetWeight);
        profile.setTargetVolume(params.targetVolume);
        return false;
    }

    const QString editorType = profile.editorType();
    const bool derivesFromFrames = editorType == QLatin1String("dflow")
        || editorType == QLatin1String("aflow");
    const ProfileParams oldParams = derivesFromFrames
        ? ProfileAnalyzer::extractProfileParams(profile) : profile.profileParams();
    bool needFrameRegen = profile.steps().isEmpty()
        || !oldParams.frameAffectingFieldsEqual(params);
    const bool fits = profile.steps().isEmpty() || ProfileAnalyzer::framesFitEditorLayout(profile);
    const bool refusedRegen = needFrameRegen && !fits;
    if (refusedRegen) needFrameRegen = false;
    profile.setProfileParams(params);
    if (needFrameRegen) profile.regenerateFromParams();
    else {
        profile.setTargetWeight(params.targetWeight);
        profile.setTargetVolume(params.targetVolume);
    }
    return refusedRegen;
}

QVariantMap ProfileEditModel::paramsForProfile(const Profile& profile)
{
    const QString editorType = profile.editorType();
    if (editorType == QLatin1String("dflow") || editorType == QLatin1String("aflow")) {
        bool derived = false;
        QVariantMap out = ProfileAnalyzer::extractProfileParams(profile, &derived).toVariantMap();
        if (!derived) {
            out.insert(QStringLiteral("parametersDerivedFromFrames"), false);
            out.insert(QStringLiteral("warning"),
                       QStringLiteral("This profile's %1 frames do not fit the layout its editor reads, so these values were not derived from it.")
                           .arg(profile.steps().size()));
        }
        return out;
    }
    const QString& type = profile.profileType();
    if (type == QLatin1String("settings_2a") || type == QLatin1String("settings_2b")) {
        ProfileParams params;
        params.targetWeight = profile.targetWeight();
        params.targetVolume = profile.targetVolume();
        params.fillTemperature = profile.espressoTemperature();
        params.pourTemperature = profile.espressoTemperature();
        // Up to 2.2.3, Update Profile saved a new brew temperature and frames over the old
        // presets, so read them from the brew temperature, which the first one always is.
        const QList<double> temps = profile.stepTemperatures();
        const double lagC = profile.espressoTemperature() - temps[0];
        params.tempStart = temps[0] + lagC;
        params.tempPreinfuse = temps[1] + lagC;
        params.tempHold = temps[2] + lagC;
        params.tempDecline = temps[3] + lagC;
        params.preinfusionTime = profile.preinfusionTime();
        params.preinfusionFlowRate = profile.preinfusionFlowRate();
        params.preinfusionStopPressure = profile.preinfusionStopPressure();
        params.holdTime = profile.espressoHoldTime();
        params.simpleDeclineTime = profile.espressoDeclineTime();
        if (type == QLatin1String("settings_2a")) {
            params.editorType = EditorType::Pressure;
            params.espressoPressure = profile.espressoPressure();
            params.pressureEnd = profile.pressureEnd();
            params.limiterValue = profile.maximumFlow();
            params.limiterRange = profile.maximumFlowRangeDefault();
        } else {
            params.editorType = EditorType::Flow;
            params.holdFlow = profile.flowProfileHold();
            params.flowEnd = profile.flowProfileDecline();
            params.limiterValue = profile.maximumPressure();
            params.limiterRange = profile.maximumPressureRangeDefault();
        }
        QVariantMap out = params.toVariantMap();
        out.insert(QStringLiteral("tempStepsEnabled"), profile.tempStepsEnabled());
        return out;
    }
    return ProfileParams().toVariantMap();
}

Profile ProfileEditModel::newEditorProfile(const QString& editorType, const QString& title)
{
    if (editorType == QLatin1String("advanced")) {
        Profile profile;
        profile.setTitle(title);
        profile.setAuthor(QString());
        profile.setProfileNotes(QString());
        profile.setBeverageType(QStringLiteral("espresso"));
        profile.setProfileType(QStringLiteral("settings_2c"));
        profile.setTargetWeight(36.0);
        profile.setTargetVolume(0.0);
        profile.setEspressoTemperature(93.0);
        ProfileFrame frame;
        frame.name = QStringLiteral("Extraction");
        frame.temperature = 93.0;
        frame.sensor = QStringLiteral("coffee");
        frame.pump = QStringLiteral("pressure");
        frame.transition = QStringLiteral("fast");
        frame.pressure = 9.0;
        frame.flow = 2.0;
        frame.seconds = 60.0;
        profile.addStep(frame);
        return profile;
    }

    EditorType type = EditorType::DFlow;
    if (editorType == QLatin1String("aflow")) type = EditorType::AFlow;
    else if (editorType == QLatin1String("pressure")) type = EditorType::Pressure;
    else if (editorType == QLatin1String("flow")) type = EditorType::Flow;
    ProfileParams params;
    params.editorType = type;
    params.applyEditorDefaults();
    params.clamp();
    Profile profile = ProfileGenerator::createProfile(params, title);
    if (type == EditorType::Pressure || type == EditorType::Flow) {
        // Simple editors read the legacy scalar fields. Initialize them through
        // the same edit path that generates their frames, so opening a new
        // draft cannot show different settings from its graph.
        applyParams(profile, params.toVariantMap());
    }
    return profile;
}
