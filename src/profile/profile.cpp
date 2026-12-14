#include "core/diagnosticlogging.h"
#include "profile.h"
#include "de1apptclfields.h"
#include "profilejson.h"
#include "profilegenerator.h"
#include "profileanalyzer.h"
#include "../ble/protocol/binarycodec.h"
#include <QFile>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <QRegularExpression>
#include <QDebug>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>

// de1app encodes numbers as strings.
double profileJsonToDouble(const QJsonValue& val, double defaultVal) {
    if (val.isString()) {
        bool ok;
        double d = val.toString().toDouble(&ok);
        if (!ok) {
            // Warns for an EMPTY string too (#1658): most keys' default is not zero
            // (nonZeroDefaultKeys()), so "target_weight":"" becomes 36 g with
            // stop-at-weight ON, and ProfileFrame::toJson then persists the invented
            // number. The inapplicable case (a pressure frame's "flow":"") is
            // silenced in ProfileFrame::fromJson, which knows the pump.
            DIAG_WARN(PROFILES, "Profile") << "profileJsonToDouble: failed to parse string" << val.toString() << "- using default" << defaultVal;
        }
        return ok ? d : defaultVal;
    }
    return val.toDouble(defaultVal);
}

bool profileJsonToBool(const QJsonValue& val, bool defaultVal, bool* ok) {
    // de1app and Decaid encode flags as "1"/"0", and QJsonValue::toBool() returns
    // its default for any non-bool, so "1" read with .toBool(false) is false.
    // `ok` is false for a value that is no truth value at all; a caller COMPARING
    // two values must check it, or "1" compares equal to false.
    if (ok) *ok = true;
    if (val.isBool()) return val.toBool();
    if (val.isDouble()) return !qFuzzyIsNull(val.toDouble());
    if (val.isString()) {
        const QString s = val.toString().trimmed().toLower();
        if (s == QStringLiteral("true")) return true;
        if (s == QStringLiteral("false")) return false;
        bool numOk = false;
        const double n = s.toDouble(&numOk);
        if (numOk) return !qFuzzyIsNull(n);
    }
    if (ok) *ok = false;
    return defaultVal;
}

static double jsonToDouble(const QJsonValue& val, double defaultVal = 0.0) {
    return profileJsonToDouble(val, defaultVal);
}

// Every top-level key Profile models. Anything else is kept in m_unknownKeys and
// re-emitted, so a save does not strip another DE1 app's keys; a newly modelled key
// must be added, or it is both parsed AND echoed.
//
// A key Profile has STOPPED modelling must STAY listed: membership is what drops it.
// `recipe` is that case: its entry makes a straggler (an old share code, a restored
// backup) drop its block on the next save. Do not tidy it away.
static const QSet<QString> kKnownProfileKeys = {
    QStringLiteral("title"), QStringLiteral("author"), QStringLiteral("notes"),
    QStringLiteral("profile_notes"), QStringLiteral("beverage_type"), QStringLiteral("version"),
    QStringLiteral("legacy_profile_type"), QStringLiteral("profile_type"), QStringLiteral("type"),
    QStringLiteral("target_weight"), QStringLiteral("target_volume"),
    QStringLiteral("target_volume_count_start"), QStringLiteral("espresso_temperature"),
    QStringLiteral("maximum_pressure"), QStringLiteral("maximum_flow"),
    QStringLiteral("minimum_pressure"), QStringLiteral("tank_desired_water_temperature"),
    QStringLiteral("tank_temperature"), QStringLiteral("maximum_flow_range_advanced"),
    QStringLiteral("maximum_pressure_range_advanced"), QStringLiteral("maximum_flow_range_default"),
    QStringLiteral("maximum_pressure_range_default"), QStringLiteral("number_of_preinfuse_frames"),
    QStringLiteral("preinfuse_frame_count"), QStringLiteral("has_recommended_dose"),
    QStringLiteral("recommended_dose"), QStringLiteral("mode"), QStringLiteral("steps"),
    QStringLiteral("temperature_presets"), QStringLiteral("temp_steps_enabled"),
    QStringLiteral("recipe"), QStringLiteral("read_only"),
    QStringLiteral("preinfusion_time"), QStringLiteral("preinfusion_flow_rate"),
    QStringLiteral("preinfusion_stop_pressure"), QStringLiteral("espresso_pressure"),
    QStringLiteral("espresso_hold_time"), QStringLiteral("espresso_decline_time"),
    QStringLiteral("pressure_end"), QStringLiteral("flow_profile_hold"),
    QStringLiteral("flow_profile_hold_time"), QStringLiteral("flow_profile_decline"),
    QStringLiteral("flow_profile_decline_time"),
    // Deliberately ABSENT: "reference_file", "lang", "hidden",
    // "changes_since_last_espresso", "is_recipe_mode". Listed, they would skip the
    // passthrough and toJsonObject() would overwrite them with constants ("hidden":"1"
    // would come back visible).
    // "version" IS listed: we author v2 and must not echo another version claim.
};

// settings_2a; de1app's pressure_to_advanced_list().
static QVector<ProfileFrame> generatePressureProfileFrames(
    double preinfusionTime, double preinfusionFlowRate, double preinfusionStopPressure,
    double holdTime, double espressoPressure,
    double declineTime, double pressureEnd,
    double maximumFlow, double maximumFlowRange,
    double temp0, double temp1, double temp2, double temp3,
    bool tempStepsEnabled)
{
    QVector<ProfileFrame> frames;

    // The caller resolves the four temperatures (stepping OFF = all equal
    // espresso_temperature).

    // de1app computes both frame lengths BEFORE testing anything, and emits each
    // frame on its own `> 0` check (profile.tcl:19-56). With stepping on the boost
    // length is set UNCONDITIONALLY, so preinfusion_time 0 still gets a boost frame
    // (Steam_only and "e61 classic at 9 bar": de1app brews 3 frames there).
    double firstFrameLen = 0.0;
    double secondFrameLen = preinfusionTime;
    if (tempStepsEnabled) {
        firstFrameLen = 2.0;  // de1app: temp_bump_time_seconds
        secondFrameLen = preinfusionTime - firstFrameLen;
        if (secondFrameLen < 0) secondFrameLen = 0;
    }

    if (firstFrameLen > 0) {
        ProfileFrame boost;
        boost.name = "preinfusion temp boost";
        boost.temperature = temp0;
        boost.sensor = "coffee";
        boost.pump = "flow";
        boost.transition = "fast";
        boost.pressure = 1.0;
        boost.flow = preinfusionFlowRate;
        boost.seconds = firstFrameLen;
        boost.volume = 0;
        boost.exitIf = true;
        boost.exitType = "pressure_over";
        boost.exitPressureOver = preinfusionStopPressure;
        frames.append(boost);
    }

    if (secondFrameLen > 0) {
        ProfileFrame preinfusion;
        preinfusion.name = "preinfusion";
        preinfusion.temperature = temp1;
        preinfusion.sensor = "coffee";
        preinfusion.pump = "flow";
        preinfusion.transition = "fast";
        preinfusion.pressure = 1.0;
        preinfusion.flow = preinfusionFlowRate;
        preinfusion.seconds = secondFrameLen;
        preinfusion.volume = 0;
        preinfusion.exitIf = true;
        preinfusion.exitType = "pressure_over";
        preinfusion.exitPressureOver = preinfusionStopPressure;
        preinfusion.exitFlowOver = 6.0;
        frames.append(preinfusion);
    }

    if (holdTime > 0) {
        if (holdTime > 3) {
            ProfileFrame rise;
            rise.name = ProfileFrame::kForcedRiseName;
            rise.temperature = temp2;
            rise.sensor = "coffee";
            rise.pump = "pressure";
            rise.flow = 0.0;  // de1app writes no flow on a pressure frame
            rise.transition = "fast";
            rise.pressure = espressoPressure;
            rise.seconds = 3.0;
            rise.volume = 0;
            rise.exitIf = false;
            // Limited like the hold and decline: an unlimited rise lets a high-flow
            // machine push unbounded flow while pressure ramps (de1app@fdd091f3).
            if (maximumFlow > 0) {
                rise.maxFlowOrPressure = maximumFlow;
                rise.maxFlowOrPressureRange = maximumFlowRange;
            }
            frames.append(rise);
            holdTime -= 3;
        }

        ProfileFrame hold;
        hold.name = "rise and hold";
        hold.temperature = temp2;
        hold.sensor = "coffee";
        hold.pump = "pressure";
        hold.flow = 0.0;  // de1app writes no flow on a pressure frame
        hold.transition = "fast";
        hold.pressure = espressoPressure;
        hold.seconds = holdTime;
        hold.volume = 0;
        hold.exitIf = false;
        if (maximumFlow > 0) {
            hold.maxFlowOrPressure = maximumFlow;
            hold.maxFlowOrPressureRange = maximumFlowRange;
        }
        frames.append(hold);
    }

    if (declineTime > 0) {
        // As de1app: a hold over 3s has already lost the rise's 3s here.
        if (holdTime < 3 && declineTime > 3) {
            ProfileFrame rise;
            rise.name = ProfileFrame::kForcedRiseName;
            rise.temperature = temp3;
            rise.sensor = "coffee";
            rise.pump = "pressure";
            rise.flow = 0.0;  // de1app writes no flow on a pressure frame
            rise.transition = "fast";
            rise.pressure = espressoPressure;
            rise.seconds = 3.0;
            rise.volume = 0;
            rise.exitIf = false;
            if (maximumFlow > 0) {
                rise.maxFlowOrPressure = maximumFlow;
                rise.maxFlowOrPressureRange = maximumFlowRange;
            }
            frames.append(rise);
            declineTime -= 3;
        }

        ProfileFrame decline;
        decline.name = "decline";
        decline.temperature = temp3;
        decline.sensor = "coffee";
        decline.pump = "pressure";
        decline.flow = 0.0;  // de1app writes no flow on a pressure frame
        decline.transition = "smooth";
        decline.pressure = pressureEnd;
        decline.seconds = declineTime;
        decline.volume = 0;
        decline.exitIf = false;
        decline.exitFlowOver = 6.0;
        if (maximumFlow > 0) {
            decline.maxFlowOrPressure = maximumFlow;
            decline.maxFlowOrPressureRange = maximumFlowRange;
        }
        frames.append(decline);
    }

    if (frames.isEmpty()) {
        DIAG_WARN(PROFILES, "Profile") << "generatePressureProfileFrames: all time parameters are zero, adding empty fallback frame";
        ProfileFrame empty;
        empty.name = "empty";
        empty.temperature = 90.0;
        empty.sensor = "coffee";
        empty.pump = "flow";
        empty.transition = "smooth";
        empty.flow = 0;
        empty.seconds = 0;
        empty.volume = 0;
        empty.exitIf = false;
        frames.append(empty);
    }

    return frames;
}

// settings_2b; de1app's flow_to_advanced_list().
static QVector<ProfileFrame> generateFlowProfileFrames(
    double preinfusionTime, double preinfusionFlowRate, double preinfusionStopPressure,
    double holdTime, double flowHold,
    double declineTime, double flowDecline,
    double maximumPressure, double maximumPressureRange,
    double temp0, double temp1, double temp2, double temp3,
    bool tempStepsEnabled)
{
    QVector<ProfileFrame> frames;

    // Same preinfusion structure as the pressure builder (profile.tcl:212-275).
    double firstFrameLen = 0.0;
    double secondFrameLen = preinfusionTime;
    if (tempStepsEnabled) {
        firstFrameLen = 2.0;  // de1app: temp_bump_time_seconds
        secondFrameLen = preinfusionTime - firstFrameLen;
        if (secondFrameLen < 0) secondFrameLen = 0;
    }

    if (firstFrameLen > 0) {
        ProfileFrame boost;
        // Not the pressure builder's "preinfusion temp boost": de1app names it
        // differently in its two builders (profile.tcl:38 vs :233). Unifying them
        // would rename the frame on 5 shipped flow built-ins.
        boost.name = "preinfusion boost";
        boost.temperature = temp0;
        boost.sensor = "coffee";
        boost.pump = "flow";
        boost.transition = "fast";
        boost.pressure = 1.0;
        boost.flow = preinfusionFlowRate;
        boost.seconds = firstFrameLen;
        boost.volume = 0;
        boost.exitIf = true;
        boost.exitType = "pressure_over";
        boost.exitPressureOver = preinfusionStopPressure;
        frames.append(boost);
    }

    if (secondFrameLen > 0) {
        ProfileFrame preinfusion;
        preinfusion.name = "preinfusion";
        preinfusion.temperature = temp1;
        preinfusion.sensor = "coffee";
        preinfusion.pump = "flow";
        preinfusion.transition = "fast";
        preinfusion.pressure = 1.0;
        preinfusion.flow = preinfusionFlowRate;
        preinfusion.seconds = secondFrameLen;
        preinfusion.volume = 0;
        preinfusion.exitIf = true;
        preinfusion.exitType = "pressure_over";
        preinfusion.exitPressureOver = preinfusionStopPressure;
        // No exitFlowOver, unlike the pressure builder.
        frames.append(preinfusion);
    }

    if (holdTime > 0) {
        ProfileFrame hold;
        hold.name = "hold";
        hold.temperature = temp2;
        hold.sensor = "coffee";
        hold.pump = "flow";
        hold.pressure = 0.0;  // de1app writes no pressure on a flow frame
        hold.transition = "fast";
        hold.flow = flowHold;
        hold.seconds = holdTime;
        hold.volume = 0;
        hold.exitIf = false;
        hold.exitFlowOver = 6.0;
        if (maximumPressure > 0) {
            hold.maxFlowOrPressure = maximumPressure;
            hold.maxFlowOrPressureRange = maximumPressureRange;
        }
        frames.append(hold);
    }

    // de1app: decline is only generated when holdTime > 0 (not declineTime > 0)
    if (holdTime > 0) {
        ProfileFrame decline;
        decline.name = "decline";
        decline.temperature = temp3;
        decline.sensor = "coffee";
        decline.pump = "flow";
        decline.pressure = 0.0;  // de1app writes no pressure on a flow frame
        decline.transition = "smooth";
        decline.flow = flowDecline;
        decline.seconds = declineTime;
        decline.volume = 0;
        decline.exitIf = false;
        if (maximumPressure > 0) {
            decline.maxFlowOrPressure = maximumPressure;
            decline.maxFlowOrPressureRange = maximumPressureRange;
        }
        frames.append(decline);
    }

    if (frames.isEmpty()) {
        DIAG_WARN(PROFILES, "Profile") << "generateFlowProfileFrames: all time parameters are zero, adding empty fallback frame";
        ProfileFrame empty;
        empty.name = "empty";
        empty.temperature = 90.0;
        empty.sensor = "coffee";
        empty.pump = "flow";
        empty.transition = "smooth";
        empty.flow = 0;
        empty.seconds = 0;
        empty.volume = 0;
        empty.exitIf = false;
        frames.append(empty);
    }

    return frames;
}

QString Profile::editorType() const {
    // Matches de1app: the title prefix wins over profileType.
    QString t = m_title.startsWith(QLatin1Char('*')) ? m_title.mid(1) : m_title;
    if (t.startsWith(QStringLiteral("D-Flow"), Qt::CaseInsensitive))
        return QStringLiteral("dflow");
    if (t.startsWith(QStringLiteral("A-Flow"), Qt::CaseInsensitive))
        return QStringLiteral("aflow");
    if (m_profileType == QLatin1String("settings_2a"))
        return QStringLiteral("pressure");
    if (m_profileType == QLatin1String("settings_2b"))
        return QStringLiteral("flow");
    return QStringLiteral("advanced");
}

// The one profile JSON format: on-disk, export, share code AND the Visualizer
// upload. Numbers are string-encoded (de1app / Visualizer / Decaid);
// tank_temperature and target_volume_count_start are always present (Decaid's
// Profile.fromJson rejects a profile without them); steps are never empty.
// Decenza-only keys are additive and ignored by apps that don't know them.
QJsonObject Profile::toJsonObject() const {
    // Precision lives in profilejson.h: a field encoded below its editor's
    // resolution silently changes the shot on save→reload.
    auto num = [](double v, int prec) { return QJsonValue(ProfileJson::enc(v, prec)); };

    // Unmodelled keys first, so a stale copy never shadows a canonical key below.
    QJsonObject obj = m_unknownKeys;
    obj["title"] = m_title;
    obj["author"] = m_author;
    obj["notes"] = m_profileNotes;
    obj["beverage_type"] = m_beverageType;
    obj["version"] = QStringLiteral("2");
    obj["legacy_profile_type"] = m_profileType;
    obj["target_weight"] = num(m_targetWeight, ProfileJson::TargetMass);
    obj["target_volume"] = num(m_targetVolume, ProfileJson::TargetMass);
    obj["espresso_temperature"] = num(m_espressoTemperature, ProfileJson::Temperature);
    obj["maximum_pressure"] = num(m_maximumPressure, ProfileJson::Pressure);
    obj["maximum_flow"] = num(m_maximumFlow, ProfileJson::Flow);
    obj["minimum_pressure"] = num(m_minimumPressure, ProfileJson::Pressure);
    // NOT re-derived here; these ride through the passthrough.
    // flow_profile_minimum_pressure is de1app's alias of minimum_pressure, and in 3
    // shipped built-ins the ALIAS is the populated side (6 bar would become 0).
    // flow_profile_preinfusion / _preinfusion_time look like aliases of
    // preinfusion_flow_rate / _time but are the flow editor's (settings_2b) values
    // (De1AppTcl::extractValue matches whole keys at brace depth 0, so one never reads
    // as the other). Of 62 built-ins carrying both pairs, the _time differs in 61 and
    // the rate in 19, so re-deriving would overwrite the flow editor's settings. Left
    // alone until the direction is settled.
    obj["tank_desired_water_temperature"] = num(m_tankDesiredWaterTemperature, ProfileJson::TankTemp);
    // Alias required by Decaid.
    obj["tank_temperature"] = obj["tank_desired_water_temperature"];
    obj["maximum_flow_range_advanced"] = num(m_maximumFlowRangeAdvanced, ProfileJson::Limiter);
    obj["maximum_pressure_range_advanced"] = num(m_maximumPressureRangeAdvanced, ProfileJson::Limiter);
    obj["number_of_preinfuse_frames"] = QString::number(m_preinfuseFrameCount);
    // Alias required by Decaid.
    obj["target_volume_count_start"] = obj["number_of_preinfuse_frames"];
    obj["has_recommended_dose"] = m_hasRecommendedDose;
    obj["recommended_dose"] = num(m_recommendedDose, ProfileJson::Weight);
    obj["mode"] = (m_mode == Mode::DirectControl) ? "direct" : "frame_based";

    // Standard DE1 v2 metadata, as de1app writes it.
    if (m_profileType == "settings_2a")
        obj["type"] = QStringLiteral("pressure");
    else if (m_profileType == "settings_2b")
        obj["type"] = QStringLiteral("flow");
    else
        obj["type"] = QStringLiteral("advanced");
    // Default only when absent: a Korean-authored profile must not come back "en".
    if (!obj.contains("lang")) obj["lang"] = QStringLiteral("en");
    if (!obj.contains("hidden")) obj["hidden"] = QStringLiteral("0");
    // An imported profile's own reference_file beats our title.
    if (!obj.contains("reference_file")) obj["reference_file"] = m_title;
    if (!obj.contains("changes_since_last_espresso")) obj["changes_since_last_espresso"] = QString();

    // Emitted for EVERY profile type, as de1app writes and fromJson reads them.
    // Gating on settings_2a/2b would destroy these keys on 58+ advanced built-ins.
    {
        obj["preinfusion_time"] = num(m_preinfusionTime, ProfileJson::Seconds);
        obj["preinfusion_flow_rate"] = num(m_preinfusionFlowRate, ProfileJson::Flow);
        obj["preinfusion_stop_pressure"] = num(m_preinfusionStopPressure, ProfileJson::Pressure);
        obj["espresso_pressure"] = num(m_espressoPressure, ProfileJson::Pressure);
        obj["espresso_hold_time"] = num(m_espressoHoldTime, ProfileJson::Seconds);
        obj["espresso_decline_time"] = num(m_espressoDeclineTime, ProfileJson::Seconds);
        obj["pressure_end"] = num(m_pressureEnd, ProfileJson::Pressure);
        obj["flow_profile_hold"] = num(m_flowProfileHold, ProfileJson::Flow);
        obj["flow_profile_hold_time"] = num(m_flowProfileHoldTime, ProfileJson::Seconds);
        obj["flow_profile_decline"] = num(m_flowProfileDecline, ProfileJson::Flow);
        obj["flow_profile_decline_time"] = num(m_flowProfileDeclineTime, ProfileJson::Seconds);
        obj["maximum_flow_range_default"] = num(m_maximumFlowRangeDefault, ProfileJson::Limiter);
        obj["maximum_pressure_range_default"] = num(m_maximumPressureRangeDefault, ProfileJson::Limiter);
        obj["temp_steps_enabled"] = m_tempStepsEnabled;
    }

    QJsonArray tempsArray;
    for (double temp : m_temperaturePresets) {
        tempsArray.append(num(temp, ProfileJson::Temperature));
    }
    obj["temperature_presets"] = tempsArray;

    // Never an empty array: simple profiles carry frames implicitly, and any file
    // Decenza emits must run in any DE1 app.
    const QVector<ProfileFrame> steps = materializedSteps();
    QJsonArray stepsArray;
    for (const auto& step : steps) {
        stepsArray.append(step.toJson());
    }
    obj["steps"] = stepsArray;

    // Frames materialized here need the preinfuse count derived as fromJson() does,
    // or a profile built through setters emits a stale target_volume_count_start
    // and the machine counts target volume from the wrong frame.
    if (m_steps.isEmpty() && !steps.isEmpty()) {
        const QString derived = QString::number(countPreinfuseFramesWithForcedRise(steps));
        obj["number_of_preinfuse_frames"] = derived;
        obj["target_volume_count_start"] = derived;
    }

    // RULE: a key the reader consumes as a migration source must never be echoed
    // back. Preserving it converts a one-shot migration into a permanent override
    // (ProfileParams::fromJson's `pourStyle` / `flowLimit` / `pressureLimit`).

    // NO RECIPE BLOCK IS WRITTEN, for any editor type. It cached values both upstream
    // plugins (`proc prep`, ProfileAnalyzer::prepDFlow/prepAFlow) and Decenza
    // (ProfileManager::getOrConvertProfileParams) re-derive from the frames on every
    // load: of its 34 keys, `prep` overwrote 8 (D-Flow) or 12 (A-Flow) before any
    // read, 2 shadowed top-level keys, 4 were unmodelled legacy, the rest inert. Its
    // one carried field, `dose`, is promoted to recommended_dose on read. It drifted
    // anyway: five shipped A-Flow built-ins carried 88 °C / 20 s / 9 bar against
    // frames saying 93–95 / 6–60 / 9–10 (REC-1 residue). Decenza was its only
    // producer (none of de1app's 88 profiles has one; Decaid keeps ten fields, Visualizer none),
    // so the population is draining; docs/CLAUDE_MD/PROFILE_EDITORS.md has the sunset order.

    // read_only: de1app's integer 0/1/2
    if (m_readOnly != 0) {
        obj["read_only"] = m_readOnly;
    }

    return obj;
}

QJsonDocument Profile::toJson() const {
    return QJsonDocument(toJsonObject());
}

QVector<ProfileFrame> Profile::materializedSteps() const {
    if (!m_steps.isEmpty())
        return m_steps;
    if (m_profileType != "settings_2a" && m_profileType != "settings_2b")
        return m_steps;

    double temp0 = m_temperaturePresets.value(0, m_espressoTemperature);
    double temp1 = m_temperaturePresets.value(1, m_espressoTemperature);
    double temp2 = m_temperaturePresets.value(2, m_espressoTemperature);
    double temp3 = m_temperaturePresets.value(3, m_espressoTemperature);

    // Stepping off: de1app overwrites all four presets with espresso_temperature
    // (profile.tcl:28-33). regenerateSimpleFrames() and fromJson() both route
    // through here, so load and re-activation hand the DE1 the same frames.
    if (!m_tempStepsEnabled)
        temp0 = temp1 = temp2 = temp3 = m_espressoTemperature;

    if (m_profileType == "settings_2a") {
        return generatePressureProfileFrames(
            m_preinfusionTime, m_preinfusionFlowRate, m_preinfusionStopPressure,
            m_espressoHoldTime, m_espressoPressure,
            m_espressoDeclineTime, m_pressureEnd,
            m_maximumFlow, m_maximumFlowRangeDefault,
            temp0, temp1, temp2, temp3,
            m_tempStepsEnabled);
    }
    return generateFlowProfileFrames(
        m_preinfusionTime, m_preinfusionFlowRate, m_preinfusionStopPressure,
        m_espressoHoldTime, m_flowProfileHold,
        m_espressoDeclineTime, m_flowProfileDecline,
        m_maximumPressure, m_maximumPressureRangeDefault,
        temp0, temp1, temp2, temp3,
        m_tempStepsEnabled);
}

namespace {

// Keys whose READ default is non-zero, so "absent" and "0" mean different things.
// Dropping an explicit zero for one of these is real loss, never inert.
const QSet<QString>& nonZeroDefaultKeys() {
    static const QSet<QString> k = {
        QStringLiteral("target_weight"), QStringLiteral("espresso_temperature"),
        QStringLiteral("maximum_pressure"), QStringLiteral("maximum_flow"),
        QStringLiteral("recommended_dose"), QStringLiteral("espresso_pressure"),
        QStringLiteral("preinfusion_time"), QStringLiteral("preinfusion_flow_rate"),
        QStringLiteral("preinfusion_stop_pressure"), QStringLiteral("espresso_hold_time"),
        QStringLiteral("espresso_decline_time"), QStringLiteral("pressure_end"),
        QStringLiteral("flow_profile_hold"), QStringLiteral("flow_profile_hold_time"),
        QStringLiteral("flow_profile_decline"), QStringLiteral("flow_profile_decline_time"),
        QStringLiteral("maximum_flow_range_advanced"), QStringLiteral("maximum_pressure_range_advanced"),
        QStringLiteral("maximum_flow_range_default"), QStringLiteral("maximum_pressure_range_default"),
        // per-step
        QStringLiteral("temperature"), QStringLiteral("pressure"), QStringLiteral("flow"),
        QStringLiteral("seconds"), QStringLiteral("range"),
    };
    return k;
}

// Keys the serializer DELIBERATELY stopped emitting (`recipe`, see toJsonObject()).
// Unexcused, every jsonParityErrors caller refuses a profile still carrying one:
// ProfileManager's stored-encoding upgrade, espresso_temperature repair and
// strip-on-load write-back, and `profile_sync --rewrite-format`.
// Transitional, unlike the kKnownProfileKeys entry (see the comment there).
const QSet<QString>& deliberatelyDroppedKeys() {
    static const QSet<QString> k = { QStringLiteral("recipe") };
    return k;
}

// Safe to drop NOT because readers default absent keys to 0 — Decenza's fromJson
// does not (a dropped "target_weight":"0" reloads as 36 g, stop-at-weight ON) — but
// because every non-zero-default key is one the serializer always re-emits, so
// inertness only ever applies to foreign keys. nonZeroDefaultKeys() enforces it.
bool isInertValue(const QJsonValue& v) {
    if (v.isUndefined() || v.isNull()) return true;
    if (v.isObject() || v.isArray()) return false;   // structure is never inert
    if (v.isBool()) return v.toBool() == false;
    if (v.isString()) {
        const QString s = v.toString();
        if (s.isEmpty()) return true;
        bool ok = false;
        const double d = s.toDouble(&ok);
        return ok && qFuzzyIsNull(d);
    }
    return qFuzzyIsNull(v.toDouble());
}

bool scalarsEqual(const QJsonValue& a, const QJsonValue& b) {
    auto asNumber = [](const QJsonValue& v, bool* ok) -> double {
        if (v.isDouble()) { *ok = true; return v.toDouble(); }
        if (v.isString()) return v.toString().toDouble(ok);
        *ok = false; return 0.0;
    };
    // Filling in an empty source (de1app writes "" for fields a frame does not use;
    // Decaid null for version/hidden) is an addition, unless the fill is a non-zero
    // number: ProfileFrame::fromJson defaults are non-zero, so "seconds":"" would
    // silently become a fabricated 30-second frame.
    const bool aEmpty = a.isNull() || a.isUndefined()
                        || (a.isString() && a.toString().isEmpty());
    if (aEmpty) {
        bool bNumOk = false;
        double bNum = 0.0;
        if (b.isDouble()) {
            bNum = b.toDouble();
            bNumOk = true;
        } else if (b.isString()) {
            bNum = b.toString().toDouble(&bNumOk);
        }
        return !(bNumOk && !qFuzzyIsNull(bNum));
    }
    bool aNum = false, bNum = false;
    const double av = asNumber(a, &aNum);
    const double bv = asNumber(b, &bNum);
    if (aNum && bNum) return qAbs(av - bv) < 0.0005;
    if (a.isBool() || b.isBool()) {
        // NOT a.toBool() == b.toBool(): de1app's "1" against our `false` would
        // compare EQUAL.
        bool aOk = false, bOk = false;
        const bool at = profileJsonToBool(a, false, &aOk);
        const bool bt = profileJsonToBool(b, false, &bOk);
        return aOk && bOk && at == bt;
    }
    const QString as = a.isString() ? a.toString() : QString();
    const QString bs = b.isString() ? b.toString() : QString();
    return as == bs;
}

void collectParityErrors(const QJsonObject& before, const QJsonObject& after,
                         const QString& path, QStringList& errors);

void compareParityValue(const QJsonValue& b, const QJsonValue& a,
                        const QString& path, QStringList& errors) {
    if (b.isObject()) {
        if (!a.isObject()) { errors << path + QStringLiteral(": object lost"); return; }
        collectParityErrors(b.toObject(), a.toObject(), path, errors);
        return;
    }
    if (b.isArray()) {
        if (!a.isArray()) { errors << path + QStringLiteral(": array lost"); return; }
        const QJsonArray ba = b.toArray(), aa = a.toArray();
        if (ba.size() != aa.size()) {
            errors << QStringLiteral("%1: array size %2 -> %3").arg(path).arg(ba.size()).arg(aa.size());
            return;
        }
        for (qsizetype i = 0; i < ba.size(); ++i)
            compareParityValue(ba[i], aa[i], QStringLiteral("%1[%2]").arg(path).arg(i), errors);
        return;
    }
    if (!scalarsEqual(b, a)) {
        errors << QStringLiteral("%1: %2 -> %3").arg(path,
                    b.toVariant().toString(), a.toVariant().toString());
    }
}

void collectParityErrors(const QJsonObject& before, const QJsonObject& after,
                         const QString& path, QStringList& errors) {
    for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
        const QString key = path.isEmpty() ? it.key() : path + QLatin1Char('.') + it.key();
        if (!after.contains(it.key())) {
            // Checked first, at any depth: wins over the non-zero-default rule below.
            if (deliberatelyDroppedKeys().contains(it.key()))
                continue;
            // For a non-zero-default key even an inert drop is a loss: a dropped "0"
            // flips behaviour on reload.
            if (!isInertValue(it.value()) || nonZeroDefaultKeys().contains(it.key()))
                errors << key + QStringLiteral(": KEY LOST");
            continue;
        }
        compareParityValue(it.value(), after.value(it.key()), key, errors);
    }
}

}  // namespace

QStringList Profile::jsonParityErrors(const QJsonObject& before, const QJsonObject& after) {
    QStringList errors;
    collectParityErrors(before, after, QString(), errors);
    return errors;
}

QStringList Profile::decaidReadabilityErrors(const QJsonObject& obj) {
    QStringList errors;

    if (obj.value("title").toString().isEmpty())
        errors << QStringLiteral("missing/empty 'title'");

    // Decaid hard-requires these two keys (its Profile.fromJson throws otherwise).
    // An empty string counts as missing: Decaid parses them with double.parse /
    // int.parse, which throw on "" just as they do on an absent key.
    auto missingRequired = [&obj](const char* key) {
        const QJsonValue v = obj.value(QLatin1String(key));
        return v.isUndefined() || v.isNull() || (v.isString() && v.toString().isEmpty());
    };
    if (missingRequired("tank_temperature"))
        errors << QStringLiteral("missing 'tank_temperature'");
    if (missingRequired("target_volume_count_start"))
        errors << QStringLiteral("missing 'target_volume_count_start'");

    const QJsonValue stepsVal = obj.value("steps");
    if (!stepsVal.isArray() || stepsVal.toArray().isEmpty()) {
        errors << QStringLiteral("'steps' missing or empty");
        return errors;
    }

    static const QStringList pumps      = {QStringLiteral("pressure"), QStringLiteral("flow")};
    static const QStringList sensors    = {QStringLiteral("coffee"),   QStringLiteral("water")};
    static const QStringList transitions= {QStringLiteral("fast"),     QStringLiteral("smooth")};
    static const QStringList exitTypes  = {QStringLiteral("pressure"), QStringLiteral("flow")};
    static const QStringList exitConds  = {QStringLiteral("over"),     QStringLiteral("under")};

    const QJsonArray steps = stepsVal.toArray();
    for (qsizetype i = 0; i < steps.size(); ++i) {
        const QJsonObject s = steps[i].toObject();
        const QString where = QStringLiteral("step[%1] ").arg(i);
        if (s.value("name").toString().isEmpty())
            errors << where + QStringLiteral("missing 'name'");
        if (!pumps.contains(s.value("pump").toString()))
            errors << where + QStringLiteral("invalid 'pump' '%1'").arg(s.value("pump").toString());
        if (!sensors.contains(s.value("sensor").toString()))
            errors << where + QStringLiteral("invalid 'sensor' '%1'").arg(s.value("sensor").toString());
        if (!transitions.contains(s.value("transition").toString()))
            errors << where + QStringLiteral("invalid 'transition' '%1'").arg(s.value("transition").toString());
        if (s.contains("exit")) {
            const QJsonObject e = s.value("exit").toObject();
            if (!exitTypes.contains(e.value("type").toString()))
                errors << where + QStringLiteral("invalid exit 'type' '%1'").arg(e.value("type").toString());
            if (!exitConds.contains(e.value("condition").toString()))
                errors << where + QStringLiteral("invalid exit 'condition' '%1'").arg(e.value("condition").toString());
        }
    }

    return errors;
}

Profile Profile::fromJson(const QJsonDocument& doc) {
    Profile profile;
    QJsonObject obj = doc.object();

    // Snapshot key presence BEFORE any obj[...] read: non-const operator[] inserts a
    // null member, after which contains() is always true.
    const bool hadEspressoTemperature = obj.contains(QStringLiteral("espresso_temperature"));
    const bool hadTankDesired = obj.contains(QStringLiteral("tank_desired_water_temperature"));
    const bool hadPreinfuseFrames = obj.contains(QStringLiteral("number_of_preinfuse_frames"));
    const bool hadVolumeCountStart = obj.contains(QStringLiteral("target_volume_count_start"));

    profile.setTitle(obj["title"].toString("Default"));
    profile.m_author = obj["author"].toString();
    // "notes" (de1app), else legacy "profile_notes" (old Decenza)
    profile.m_profileNotes = obj["notes"].toString();
    if (profile.m_profileNotes.isEmpty()) {
        profile.m_profileNotes = obj["profile_notes"].toString();
    }
    profile.m_beverageType = obj["beverage_type"].toString("espresso");

    // legacy_profile_type (de1app), else profile_type (Decenza)
    QString profileType = obj["legacy_profile_type"].toString();
    if (profileType.isEmpty()) profileType = obj["profile_type"].toString("settings_2c");
    profile.m_profileType = profileType;

    profile.m_targetWeight = jsonToDouble(obj["target_weight"], 36.0);
    profile.m_targetVolume = jsonToDouble(obj["target_volume"], 0.0);
    profile.m_espressoTemperature = jsonToDouble(obj["espresso_temperature"], 93.0);
    profile.m_maximumPressure = jsonToDouble(obj["maximum_pressure"], 12.0);
    profile.m_maximumFlow = jsonToDouble(obj["maximum_flow"], 6.0);
    // Fall back to de1app's spelling when ours is absent, or a de1app JSON that
    // carries only `flow_profile_minimum_pressure` loads as 0.
    profile.m_minimumPressure =
        obj.contains(QStringLiteral("minimum_pressure"))
            ? jsonToDouble(obj["minimum_pressure"], 0.0)
            : jsonToDouble(obj["flow_profile_minimum_pressure"], 0.0);

    // Both present and disagreeing: some app edited one and not the other (3 of 93
    // shipped built-ins). "Behaves differently in de1app" is unreproducible without a
    // log line naming both values.
    if (obj.contains(QStringLiteral("minimum_pressure"))
        && obj.contains(QStringLiteral("flow_profile_minimum_pressure"))) {
        const double alias = jsonToDouble(obj["flow_profile_minimum_pressure"], 0.0);
        if (qAbs(alias - profile.m_minimumPressure) > 0.0005) {
            // Debug, not warning: a known-open data question, and a warning fails
            // the suite (QTest::failOnWarning) on files we ship.
            // Which side wins is UNRESOLVED and must not be guessed: in those 3 the
            // alias is 6 bar and minimum_pressure 0, so Decenza brews 0 where de1app
            // brews 6, and either fix changes a shipped profile's behaviour.
            DIAG_DEBUG(PROFILES, "Profile").noquote()
                << "de1app alias disagrees with the canonical field in"
                << obj.value(QStringLiteral("title")).toString()
                << "— flow_profile_minimum_pressure=" << alias
                << "vs minimum_pressure=" << profile.m_minimumPressure
                << "| Decenza brews minimum_pressure. If this profile brews"
                   " differently in de1app, this is why.";
        }
    }
    // Tank temperature: Decenza's key first, then the ecosystem-standard
    // `tank_temperature` that Decaid and de1app actually write.
    profile.m_tankDesiredWaterTemperature =
        hadTankDesired
            ? jsonToDouble(obj["tank_desired_water_temperature"], 0.0)
            : jsonToDouble(obj["tank_temperature"], 0.0);
    profile.m_maximumFlowRangeAdvanced = jsonToDouble(obj["maximum_flow_range_advanced"], 0.6);
    profile.m_maximumPressureRangeAdvanced = jsonToDouble(obj["maximum_pressure_range_advanced"], 0.6);

    // All three spellings are in the wild: de1app/Decenza `number_of_preinfuse_frames`,
    // Decaid and Visualizer `target_volume_count_start`, old Decenza
    // `preinfuse_frame_count`. 0 counts target volume from frame 0, preinfusion included.
    if (hadPreinfuseFrames) {
        profile.m_preinfuseFrameCount = static_cast<int>(jsonToDouble(obj["number_of_preinfuse_frames"], 0));
    } else if (hadVolumeCountStart) {
        profile.m_preinfuseFrameCount = static_cast<int>(jsonToDouble(obj["target_volume_count_start"], 0));
    } else {
        profile.m_preinfuseFrameCount = obj["preinfuse_frame_count"].toInt(0);
    }

    profile.m_hasRecommendedDose = profileJsonToBool(obj["has_recommended_dose"], false);
    profile.m_recommendedDose = jsonToDouble(obj["recommended_dose"], Profile::kDefaultRecommendedDose);

    // Simple profile parameters (settings_2a/2b)
    profile.m_preinfusionTime = jsonToDouble(obj["preinfusion_time"], 5.0);
    profile.m_preinfusionFlowRate = jsonToDouble(obj["preinfusion_flow_rate"], 4.0);
    profile.m_preinfusionStopPressure = jsonToDouble(obj["preinfusion_stop_pressure"], 4.0);
    profile.m_espressoPressure = jsonToDouble(obj["espresso_pressure"], 9.2);
    profile.m_espressoHoldTime = jsonToDouble(obj["espresso_hold_time"], 10.0);
    profile.m_espressoDeclineTime = jsonToDouble(obj["espresso_decline_time"], 25.0);
    profile.m_pressureEnd = jsonToDouble(obj["pressure_end"], 4.0);
    profile.m_flowProfileHold = jsonToDouble(obj["flow_profile_hold"], 2.0);
    profile.m_flowProfileHoldTime = jsonToDouble(obj["flow_profile_hold_time"], 8.0);
    profile.m_flowProfileDeclineTime = jsonToDouble(obj["flow_profile_decline_time"], 17.0);
    profile.m_flowProfileDecline = jsonToDouble(obj["flow_profile_decline"], 1.2);
    profile.m_maximumFlowRangeDefault = jsonToDouble(obj["maximum_flow_range_default"], 1.0);
    profile.m_maximumPressureRangeDefault = jsonToDouble(obj["maximum_pressure_range_default"], 0.9);
    profile.m_tempStepsEnabled = profileJsonToBool(obj["temp_steps_enabled"], false);

    QString modeStr = obj["mode"].toString("frame_based");
    profile.m_mode = (modeStr == "direct") ? Mode::DirectControl : Mode::FrameBased;

    QJsonArray tempsArray = obj["temperature_presets"].toArray();
    profile.m_temperaturePresets.clear();
    for (const auto& temp : tempsArray) {
        profile.m_temperaturePresets.append(jsonToDouble(temp));
    }
    if (profile.m_temperaturePresets.isEmpty()) {
        // As on the Tcl path: temperature_presets is a Decenza extension, so a
        // house ladder here would change what a foreign simple profile regenerates to.
        profile.m_temperaturePresets = {profile.m_espressoTemperature, profile.m_espressoTemperature,
                                        profile.m_espressoTemperature, profile.m_espressoTemperature};
    }

    QJsonArray stepsArray = obj["steps"].toArray();
    for (const auto& stepVal : stepsArray) {
        const QJsonObject stepObj = stepVal.toObject();
        // Collect before parsing: a key we do not model is silently absent from
        // the resulting frame, so this is the only point at which it is visible.
        for (const QString& key : ProfileFrame::unknownJsonKeys(stepObj)) {
            if (!profile.m_unsupportedStepKeys.contains(key))
                profile.m_unsupportedStepKeys << key;
        }
        profile.m_steps.append(ProfileFrame::fromJson(stepObj));
    }

    // Built-in and legacy simple profiles store scalars, not frames. Through
    // regenerateSimpleFrames() so this cannot drift from activation.
    if (profile.m_steps.isEmpty() &&
        (profile.m_profileType == "settings_2a" || profile.m_profileType == "settings_2b")) {
        profile.regenerateSimpleFrames();
        DIAG_DEBUG(PROFILES, "Profile") << "Generated" << profile.m_steps.size() << "frames from simple"
                 << profile.m_profileType << "profile (JSON)";
    }

    // de1app: 0/1/2
    profile.m_readOnly = obj["read_only"].toInt(0);

    // A stored recipe block is READ FOR ONE FIELD AND THEN DROPPED (kKnownProfileKeys
    // keeps it out of the passthrough). `dose` is the one value in it a user could set
    // (MCP, and the Dose sliders on both parameter editors) that nothing else carries.
    // Promote it only when it says something: every block carries the struct default
    // of 18. An explicit has_recommended_dose (from the editor) always wins.
    // m_recipeBlockStripped makes ProfileManager write the profile back once, so the
    // block leaves disk even if the user never re-saves.
    if (obj.contains(QStringLiteral("recipe"))) {
        profile.m_recipeBlockStripped = true;
        const QJsonObject block = obj[QStringLiteral("recipe")].toObject();
        if (!profile.m_hasRecommendedDose && block.contains(QStringLiteral("dose"))) {
            // jsonToDouble: this format string-encodes numbers ("dose": "20.5").
            const double blockDose =
                jsonToDouble(block[QStringLiteral("dose")], Profile::kDefaultRecommendedDose);
            if (qFuzzyCompare(blockDose, Profile::kDefaultRecommendedDose)) {
                // The struct default: says nothing.
            } else if (blockDose > 0.0 && blockDose <= 100.0) {
                profile.m_recommendedDose = blockDose;
                profile.m_hasRecommendedDose = true;
            } else {
                // The block is about to leave disk: this is the value's only trace.
                DIAG_WARN(PROFILES, "Profile") << "fromJson:" << profile.m_title
                           << "carries a recipe dose of" << blockDose
                           << "g, outside [0, 100] — not promoted to recommended_dose";
            }
        }
    }

    // An authored espresso_temperature may legitimately differ from steps[0] (a
    // cooler preheat target before a hotter ramp, as on D-Flow / A-Flow; PR
    // Kulitorum/Decenza#961). Re-derive from the first frame only when:
    //   1. the key is absent (Visualizer's /profile?format=json omits it), or
    //   2. it is the bare 93.0 default OUTSIDE the frame range: case 1's default
    //      leaked into a saved import. An authored scalar lies inside the frames.
    // m_espressoTemperatureHealed lets ProfileManager::loadProfile persist it once.
    if (!profile.m_steps.isEmpty()) {
        double minTemp = profile.m_steps.first().temperature;
        double maxTemp = minTemp;
        for (const ProfileFrame& step : profile.m_steps) {
            minTemp = qMin(minTemp, step.temperature);
            maxTemp = qMax(maxTemp, step.temperature);
        }
        constexpr double kDefaultTemp = 93.0;  // matches m_espressoTemperature / jsonToDouble fallback
        const bool leakedDefault = hadEspressoTemperature
            && qFuzzyCompare(profile.m_espressoTemperature, kDefaultTemp)
            && (kDefaultTemp > maxTemp + 0.1 || kDefaultTemp < minTemp - 0.1);
        if (!hadEspressoTemperature || leakedDefault) {
            if (leakedDefault) {
                DIAG_DEBUG(PROFILES, "Profile") << "fromJson: replacing leaked 93.0 default espresso_temperature"
                         << "(frames" << minTemp << ".." << maxTemp << ") with first-frame temp for"
                         << profile.m_title;
            }
            profile.m_espressoTemperature = profile.m_steps.first().temperature;
            profile.m_espressoTemperatureHealed = true;
        }
    }

    // Do NOT derive the preinfuse count for advanced profiles: their author sets
    // final_desired_shot_volume_advanced_count_start, and de1app defaults a missing
    // one to 0 (binary.tcl line 990). Simple profiles derive it in generation above.

    // doc.object(), not obj: obj's non-const operator[] has inserted phantom null
    // members throughout this function.
    const QJsonObject sourceObj = doc.object();
    for (auto it = sourceObj.constBegin(); it != sourceObj.constEnd(); ++it) {
        if (!kKnownProfileKeys.contains(it.key()))
            profile.m_unknownKeys.insert(it.key(), it.value());
    }

    return profile;
}

Profile Profile::loadFromFile(const QString& filePath) {
    if (filePath.endsWith(".tcl", Qt::CaseInsensitive)) {
        return loadFromTclFile(filePath);
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        DIAG_WARN(PROFILES, "Profile") << "loadFromFile: Failed to open file:" << filePath
                   << "- Error:" << file.errorString();
        return Profile();
    }

    QByteArray data = file.readAll();
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (doc.isNull()) {
        DIAG_WARN(PROFILES, "Profile") << "loadFromFile: JSON parse error:" << parseError.errorString()
                   << "at offset" << parseError.offset << "in file:" << filePath;
        return Profile();
    }

    return fromJson(doc);
}

bool Profile::saveToFile(const QString& filePath) const {
    // QSaveFile: an interrupted write keeps the previous file, and ProfileManager's
    // encoding upgrade rewrites user profiles purely to reformat them.
    QSaveFile file(filePath);
    // Without the fallback open() fails when the DIRECTORY forbids creating the
    // temporary even though the target is writable; Qt recommends it "to save
    // documents edited by the user".
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly)) {
        DIAG_WARN(PROFILES, "Profile") << "saveToFile: Failed to open file for writing:" << filePath
                   << "- Error:" << file.errorString();
        return false;
    }

    const QJsonObject canonical = toJsonObject();

    warnIfNotPortable(canonical, m_title, QStringLiteral("saveToFile"), filePath);

    QByteArray data = QJsonDocument(canonical).toJson(QJsonDocument::Indented);
    qint64 bytesWritten = file.write(data);
    if (bytesWritten != data.size()) {
        DIAG_WARN(PROFILES, "Profile") << "saveToFile: Failed to write all data to:" << filePath
                   << "- Expected:" << data.size() << "bytes, wrote:" << bytesWritten
                   << "- Error:" << file.errorString();
        return false;   // ~QSaveFile discards the temporary; the original survives
    }

    // Without commit() ~QSaveFile cancels, a silent no-op that reads as success.
    if (!file.commit()) {
        DIAG_WARN(PROFILES, "Profile") << "saveToFile: Failed to commit:" << filePath
                   << "- Error:" << file.errorString();
        return false;
    }

    return true;
}

Profile Profile::loadFromJsonString(const QString& jsonContent) {
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(jsonContent.toUtf8(), &parseError);
    if (doc.isNull()) {
        DIAG_WARN(PROFILES, "Profile") << "loadFromJsonString: JSON parse error:" << parseError.errorString()
                   << "at offset" << parseError.offset;
        return Profile();
    }
    return fromJson(doc);
}

// Decaid rejects a profile missing tank_temperature / target_volume_count_start or
// with empty steps. This warns and still writes: a failure here is OUR serializer's
// bug, and refusing would destroy the user's work (import, whose input is someone
// else's file, does refuse). Both write paths call it: toJsonString() is every
// write on Android, where ProfileStorage writes through SAF rather than QFile.
void Profile::warnIfNotPortable(const QJsonObject& canonical, const QString& title,
                                const QString& context, const QString& target)
{
    const QStringList contractErrors = decaidReadabilityErrors(canonical);
    if (contractErrors.isEmpty())
        return;
    DIAG_WARN(PROFILES, "Profile").noquote()
        << QStringLiteral("%1: SAVED, but this profile is not readable by "
                          "other DE1 apps (Decaid) —").arg(context)
        << contractErrors.join(QStringLiteral("; "))
        << "| profile:" << title
        << (target.isEmpty() ? QString() : QStringLiteral("| file: %1").arg(target))
        << "| This is a Decenza serializer bug, not a problem with your profile. "
           "Please report it; the profile itself is saved and usable here.";
}

QString Profile::toJsonString() const {
    const QJsonObject canonical = toJsonObject();
    warnIfNotPortable(canonical, m_title, QStringLiteral("toJsonString"), QString());
    return QString::fromUtf8(QJsonDocument(canonical).toJson(QJsonDocument::Indented));
}

Profile Profile::loadFromTclFile(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        DIAG_WARN(PROFILES, "Profile") << "Failed to open Tcl profile:" << filePath;
        return Profile();
    }

    QString content = QTextStream(&file).readAll();
    return loadFromTclString(content);
}

Profile Profile::loadFromTclString(const QString& content) {
    // Format: Tcl script with "array set" commands setting profile variables
    Profile profile;

    // Shared with profile_sync's drift gate, so reader and gate cannot disagree
    // about which spelling is authoritative.
    auto extractValue = [&content](const QString& varName) -> QString {
        return De1AppTcl::extractValue(content, varName);
    };

    profile.setTitle(extractValue("profile_title"));
    profile.m_author = extractValue("author");
    profile.m_profileNotes = extractValue("profile_notes");
    profile.m_profileType = extractValue("settings_profile_type");
    profile.m_beverageType = extractValue("beverage_type");
    if (profile.m_beverageType.isEmpty()) {
        profile.m_beverageType = "espresso";
    }

    bool isAdvancedProfile = De1AppTcl::isAdvancedType(profile.m_profileType);

    // Numeric scalars are read by CANONICAL name: De1AppTcl resolves dual spellings
    // by profile type and applies de1app's absent-key values.
    QString val;

    // An uninterpretable value refuses the profile, never substitutes: 0.0 and the
    // member default are both legal here, so a substitution is undetectable downstream.
    auto recordMalformed = [&profile](const QString& key, const QString& raw) {
        const QString entry = key + QStringLiteral("=") + raw;
        if (!profile.m_malformedValues.contains(entry))
            profile.m_malformedValues << entry;
        DIAG_WARN(PROFILES, "Profile") << "loadFromTclString: cannot interpret" << key << "value" << raw
                   << "in profile" << profile.m_title << "— refusing rather than substituting";
    };

    auto readNum = [&](const QString& canonical, double& target) {
        const De1AppTcl::ScalarRead r =
            De1AppTcl::readScalar(content, canonical, profile.m_profileType, target);
        if (r.status == De1AppTcl::ReadStatus::Malformed) {
            recordMalformed(r.tclKey, r.raw);
            return;   // the profile is refused anyway
        }
        target = r.value;
    };

    // Same for the int/bool scalars: 0 is valid for all of them (read_only 0 =
    // editable, stepping off, no preinfuse frames).
    auto readIntLike = [&](const QString& tclKey, auto&& apply) {
        const QString raw = extractValue(tclKey);
        if (raw.isEmpty()) return;
        bool ok = false;
        const int v = raw.toInt(&ok);
        if (!ok) { recordMalformed(tclKey, raw); return; }
        apply(v);
    };

    readIntLike(QStringLiteral("read_only"), [&](int v) { profile.m_readOnly = v; });

    readNum(QStringLiteral("target_weight"),                   profile.m_targetWeight);
    readNum(QStringLiteral("target_volume"),                   profile.m_targetVolume);
    readNum(QStringLiteral("maximum_flow_range_advanced"),     profile.m_maximumFlowRangeAdvanced);
    readNum(QStringLiteral("maximum_pressure_range_advanced"), profile.m_maximumPressureRangeAdvanced);

    // de1app's per-profile dose (profile_grinder_dose_weight); not in the field table,
    // since readScalar cannot set the companion flag. Only a value > 0 enables it:
    // Streamline writes the key on every save, so 0 means "not set" (as the eight
    // shipped profiles with `grinder_dose_weight 0` read). Unlike the JSON recipe
    // block, the key exists only because a user set it, so a deliberate 18.0 g is kept.
    {
        // A LOCAL: readNum leaves its target untouched on a malformed value, and the
        // member's 18.0 default would pass `> 0`.
        double doseFromTcl = 0.0;
        readNum(QStringLiteral("recommended_dose"), doseFromTcl);
        if (doseFromTcl > 0.0) {
            profile.m_recommendedDose = doseFromTcl;
            profile.m_hasRecommendedDose = true;
        }
    }

    readNum(QStringLiteral("espresso_temperature"),           profile.m_espressoTemperature);
    readNum(QStringLiteral("maximum_flow"),                   profile.m_maximumFlow);
    readNum(QStringLiteral("maximum_pressure"),               profile.m_maximumPressure);
    readNum(QStringLiteral("minimum_pressure"),               profile.m_minimumPressure);
    readNum(QStringLiteral("tank_desired_water_temperature"), profile.m_tankDesiredWaterTemperature);

    // Read for EVERY profile type: de1app writes the whole block on every profile,
    // so gating on settings_2a/2b loses the other editor's values.
    readNum(QStringLiteral("preinfusion_time"),               profile.m_preinfusionTime);
    readNum(QStringLiteral("preinfusion_flow_rate"),          profile.m_preinfusionFlowRate);
    readNum(QStringLiteral("preinfusion_stop_pressure"),      profile.m_preinfusionStopPressure);
    readNum(QStringLiteral("espresso_pressure"),              profile.m_espressoPressure);
    readNum(QStringLiteral("espresso_hold_time"),             profile.m_espressoHoldTime);
    readNum(QStringLiteral("espresso_decline_time"),          profile.m_espressoDeclineTime);
    readNum(QStringLiteral("pressure_end"),                   profile.m_pressureEnd);
    readNum(QStringLiteral("flow_profile_hold"),              profile.m_flowProfileHold);
    readNum(QStringLiteral("flow_profile_hold_time"),         profile.m_flowProfileHoldTime);
    readNum(QStringLiteral("flow_profile_decline"),           profile.m_flowProfileDecline);
    readNum(QStringLiteral("flow_profile_decline_time"),      profile.m_flowProfileDeclineTime);
    readNum(QStringLiteral("maximum_flow_range_default"),     profile.m_maximumFlowRangeDefault);
    readNum(QStringLiteral("maximum_pressure_range_default"), profile.m_maximumPressureRangeDefault);

    readIntLike(QStringLiteral("espresso_temperature_steps_enabled"),
                [&](int v) { profile.m_tempStepsEnabled = (v == 1); });

    // de1app scalars Profile does not model, kept under de1app's spelling so the file
    // still means the same to de1app. profile_hide filters de1app's and Decaid's
    // lists and is inert here (favorites are Decenza's only list,
    // rebuild-profile-picker). The flow_profile_preinfusion pair are the flow
    // editor's values, not aliases (they differ in 61 of 62 built-ins);
    // flow_profile_minimum_pressure is echoed for de1app's editor.
    auto passThrough = [&](const QString& tclKey, const QString& jsonKey) {
        const QString v = extractValue(tclKey);
        if (!v.isEmpty()) profile.m_unknownKeys.insert(jsonKey, v);
    };
    passThrough(QStringLiteral("profile_hide"),                  QStringLiteral("hidden"));
    // Shot-affecting in de1app (binary.tcl:880 prepends a 2-second pause frame), so
    // it must survive the round-trip though Decenza does not implement the pause.
    passThrough(QStringLiteral("insert_preinfusion_pause"),      QStringLiteral("insert_preinfusion_pause"));
    passThrough(QStringLiteral("profile_language"),              QStringLiteral("lang"));
    passThrough(QStringLiteral("flow_profile_preinfusion"),      QStringLiteral("flow_profile_preinfusion"));
    passThrough(QStringLiteral("flow_profile_preinfusion_time"), QStringLiteral("flow_profile_preinfusion_time"));
    passThrough(QStringLiteral("flow_profile_minimum_pressure"), QStringLiteral("flow_profile_minimum_pressure"));

    // A malformed preset refuses the profile: a fallback would put a 0 °C preset in
    // the ladder regenerateSimpleFrames() builds from, and the non-empty list would
    // skip the backfill below.
    profile.m_temperaturePresets.clear();
    for (int i = 0; i <= 3; i++) {
        const QString key = QString("espresso_temperature_%1").arg(i);
        val = extractValue(key);
        if (val.isEmpty())
            continue;
        bool ok = false;
        const double preset = val.toDouble(&ok);
        if (!ok) { recordMalformed(key, val); continue; }
        profile.m_temperaturePresets.append(preset);
    }
    if (profile.m_temperaturePresets.isEmpty()) {
        // As de1app, NOT a house ladder: 7 of the 89 stock .tcl files omit these
        // keys, and {88, 90, 93, 96} would brew two of them 4-6 °C off de1app.
        profile.m_temperaturePresets = {profile.m_espressoTemperature, profile.m_espressoTemperature,
                                        profile.m_espressoTemperature, profile.m_espressoTemperature};
    }

    // Format: advanced_shot {{step1 props} {step2 props} ...}
    // A simple profile discards its advanced_shot below, so it is not inspected:
    // scanning would refuse or warn over an array de1app never reads.
    const bool simpleType = profile.m_profileType == QLatin1String("settings_2a")
                         || profile.m_profileType == QLatin1String("settings_2b");

    QRegularExpression shotRe("advanced_shot\\s+\\{(.*?)\\}\\s*$",
        QRegularExpression::MultilineOption | QRegularExpression::DotMatchesEverythingOption);
    QRegularExpressionMatch shotMatch = shotRe.match(content);

    if (shotMatch.hasMatch()) {
        QString stepsContent = shotMatch.captured(1);

        // Parse each step (nested braces)
        int depth = 0;
        int stepStart = -1;

        for (int i = 0; i < stepsContent.length(); i++) {
            QChar c = stepsContent[i];
            if (c == '{') {
                if (depth == 0) stepStart = i;
                depth++;
            } else if (c == '}') {
                depth--;
                if (depth == 0 && stepStart >= 0) {
                    QString stepStr = stepsContent.mid(stepStart, i - stepStart + 1);
                    // As the JSON path: an unmodelled frame key would never be
                    // brewed, so refuse.
                    if (!simpleType) {
                        for (const QString& key : ProfileFrame::unknownTclKeys(stepStr)) {
                            if (!profile.m_unsupportedStepKeys.contains(key))
                                profile.m_unsupportedStepKeys << key;
                        }
                        // An unreadable VALUE becomes 0.0, legal for every frame number.
                        for (const QString& bad : ProfileFrame::malformedTclValues(stepStr)) {
                            if (!profile.m_malformedValues.contains(bad))
                                profile.m_malformedValues << bad;
                            DIAG_WARN(PROFILES, "Profile") << "loadFromTclString: cannot interpret frame value"
                                       << bad << "in profile" << profile.m_title;
                        }
                    }
                    ProfileFrame frame = ProfileFrame::fromTclList(stepStr);
                    if (!frame.name.isEmpty() || frame.seconds > 0) {
                        profile.m_steps.append(frame);
                    }
                    stepStart = -1;
                }
            }
        }
    }

    // Simple profiles ALWAYS derive frames from the scalars, discarding a stored
    // advanced_shot as de1app does (`set temp_advanced(advanced_shot) {}`,
    // profile.tcl:16, :212). Steam_only.tcl stores frames at 82/80/72 °C with
    // espresso_temperature 0: de1app brews the 0, and so must we.
    if (profile.m_profileType == QLatin1String("settings_2a")
        || profile.m_profileType == QLatin1String("settings_2b")) {
        // Same generator as activation.
        profile.regenerateSimpleFrames();
        DIAG_DEBUG(PROFILES, "Profile") << "Generated" << profile.m_steps.size() << "frames from simple"
                 << profile.m_profileType << "profile";
    }

    // ADVANCED only, where the frames are the truth. In a simple profile the scalar
    // generated the frames, so a 0 is authored (Steam_only).
    if (isAdvancedProfile && qFuzzyIsNull(profile.m_espressoTemperature)
        && !profile.m_steps.isEmpty()) {
        profile.m_espressoTemperature = profile.m_steps.first().temperature;
    }

    // NumberOfPreinfuseFrames (BLE header: where the firmware ends preinfusion),
    // stored as "final_desired_shot_volume_advanced_count_start" (binary.tcl:990).
    // A SIMPLE profile's stored number is not the answer: de1app's builders recount
    // it per generated preinfusion frame (profile.tcl:17/56/79 for settings_2a,
    // :212/251/274 for 2b), and four built-ins store a literal 0 while generating two.
    // Advanced profiles keep the stored value, which D-Flow/A-Flow depend on.
    if (isAdvancedProfile) {
        profile.m_preinfuseFrameCount = 0;
        readIntLike(QStringLiteral("final_desired_shot_volume_advanced_count_start"),
                    [&](int v) { profile.m_preinfuseFrameCount = v; });
    } else if (profile.m_profileType == QLatin1String("settings_2a")
               || profile.m_profileType == QLatin1String("settings_2b")) {
        // de1app's count always describes the frame list it is sent with.
        profile.m_preinfuseFrameCount = countPreinfuseFramesWithForcedRise(profile.m_steps);
    } else {
        // An unrecognised type keeps the author's STORED frames, so a "forced rise"
        // name may collide by accident; folding it in would move where the DE1
        // starts counting for Stop-at-Volume.
        profile.m_preinfuseFrameCount = countPreinfuseFrames(profile.m_steps);
    }

    DIAG_DEBUG(PROFILES, "Profile") << "Loaded Tcl profile:" << profile.m_title
             << "with" << profile.m_steps.size() << "steps";

    return profile;
}

void Profile::moveStep(int from, int to) {
    if (from < 0 || from >= m_steps.size() || to < 0 || to >= m_steps.size()) {
        DIAG_WARN(PROFILES, "Profile") << "Cannot move step: invalid indices from" << from << "to" << to << "(size:" << m_steps.size() << ")";
        return;
    }
    m_steps.move(from, to);
}

bool Profile::isValid() const {
    // Invalid on purpose, so every import path refuses it without its own check: we
    // would brew such a frame without whatever the key asked for.
    return !m_steps.isEmpty() && m_steps.size() <= MAX_FRAMES
           && m_unsupportedStepKeys.isEmpty() && m_malformedValues.isEmpty();
}

bool Profile::functionallyEqual(const Profile& a, const Profile& b)
{
    if (a.steps().isEmpty() || b.steps().isEmpty())
        return false;

    // Profile-level limits are NOT compared: built-in JSONs may carry stale/zero
    // values where TCL files carry de1app defaults. preinfuseFrameCount IS: it is
    // sent to the DE1 as NumberOfPreinfuseFrames.
    if (a.preinfuseFrameCount() != b.preinfuseFrameCount()) return false;

    const auto& stepsA = a.steps();
    const auto& stepsB = b.steps();
    if (stepsA.size() != stepsB.size()) return false;

    for (qsizetype i = 0; i < stepsA.size(); i++) {
        const ProfileFrame& fa = stepsA[i];
        const ProfileFrame& fb = stepsB[i];

        if (qAbs(fa.temperature - fb.temperature) > 0.1) return false;
        if (fa.sensor     != fb.sensor)     return false;
        if (fa.pump       != fb.pump)       return false;
        if (fa.transition != fb.transition) return false;
        // The inactive axis counts only when both sides are non-zero: de1app TCL
        // stores a default (flow=2 on pressure frames) that our JSON writes as 0.
        if (fa.pump == "pressure") {
            if (qAbs(fa.pressure - fb.pressure) > 0.1) return false;
            if (fa.flow > 0.1 && fb.flow > 0.1 && qAbs(fa.flow - fb.flow) > 0.1) return false;
        } else {
            if (qAbs(fa.flow - fb.flow) > 0.1) return false;
            if (fa.pressure > 0.1 && fb.pressure > 0.1 && qAbs(fa.pressure - fb.pressure) > 0.1) return false;
        }
        if (qAbs(fa.seconds  - fb.seconds)  > 0.1) return false;
        if (qAbs(fa.volume   - fb.volume)   > 0.1) return false;
        if (fa.popup != fb.popup) return false;

        if (fa.exitIf != fb.exitIf) return false;
        if (fa.exitIf) {
            if (fa.exitType != fb.exitType) return false;
            // Active exit only: TCL sets exit_flow_over=6 as a cap on pressure
            // frames, and JSON serialises only the relevant field.
            if (fa.exitType == "pressure_over")  { if (qAbs(fa.exitPressureOver  - fb.exitPressureOver)  > 0.1) return false; }
            else if (fa.exitType == "pressure_under") { if (qAbs(fa.exitPressureUnder - fb.exitPressureUnder) > 0.1) return false; }
            else if (fa.exitType == "flow_over")  { if (qAbs(fa.exitFlowOver     - fb.exitFlowOver)     > 0.1) return false; }
            else if (fa.exitType == "flow_under") { if (qAbs(fa.exitFlowUnder    - fb.exitFlowUnder)    > 0.1) return false; }
        }

        if (qAbs(fa.exitWeight          - fb.exitWeight)          > 0.1) return false;
        if (qAbs(fa.maxFlowOrPressure   - fb.maxFlowOrPressure)   > 0.1) return false;
        if (qAbs(fa.maxFlowOrPressureRange - fb.maxFlowOrPressureRange) > 0.1) return false;
    }

    return true;
}

QString Profile::shapeSignature() const
{
    if (m_steps.isEmpty()) return QString();

    // Nothing persists or parses this, but string equality IS "same shape", so a
    // field reordered here silently regroups every profile.
    QStringList parts;
    parts.reserve(m_steps.size() + 1);
    parts << QStringLiteral("n=%1;pi=%2;bev=%3")
                 .arg(m_steps.size())
                 .arg(m_preinfuseFrameCount)
                 .arg(m_beverageType.toLower());

    for (const ProfileFrame& f : m_steps) {
        // Exit TYPE only, never the threshold: "exits on pressure over X" is the
        // shape, X is the dial-in.
        const QString exitPart = f.exitIf
            ? QStringLiteral("exit=%1").arg(f.exitType.toLower())
            : QStringLiteral("exit=-");
        parts << QStringLiteral("%1|%2|%3|%4|s=%5")
                     .arg(f.pump.toLower(),
                          f.sensor.toLower(),
                          f.transition.toLower(),
                          exitPart,
                          // Rounding, not a tolerance: see the header.
                          QString::number(std::round(f.seconds * 10.0) / 10.0, 'f', 1));
    }
    return parts.join(QLatin1Char('~'));
}

// Enough places to tell the values apart, up to the field's authored precision
// ("9.00 -> 8.98 bar" at one place reads "9 -> 9"); then drop a trailing place only
// when BOTH sides spare it, so a pair stays symmetric ("2.00 -> 2.02", never
// "2 -> 2.02") yet the common case reads "36 -> 41".
static int displayDecimals(const ProfileFieldDelta& d)
{
    if (!d.numeric) return 0;
    const int max = (d.unit == QLatin1String("celsius") || d.unit == QLatin1String("bar")
                     || d.unit == QLatin1String("mlPerSec")) ? 2 : 1;
    auto fixed = [](double v, int places) { return QString::number(v, 'f', places); };
    int places = max;
    for (int i = 1; i < max; ++i) {
        if (fixed(d.oldValue, i) != fixed(d.newValue, i)) { places = i; break; }
    }
    while (places > 0 && fixed(d.oldValue, places).endsWith(QLatin1Char('0'))
           && fixed(d.newValue, places).endsWith(QLatin1Char('0')))
        --places;
    return places;
}

QVariantMap ProfileFieldDelta::toVariantMap() const
{
    return QVariantMap{
        { QStringLiteral("decimals"),   displayDecimals(*this) },
        { QStringLiteral("kind"),       kind },
        { QStringLiteral("unit"),       unit },
        { QStringLiteral("frameIndex"), frameIndex },
        { QStringLiteral("frameName"),  frameName },
        { QStringLiteral("numeric"),    numeric },
        { QStringLiteral("oldValue"),   oldValue },
        { QStringLiteral("newValue"),   newValue },
        { QStringLiteral("oldText"),    oldText },
        { QStringLiteral("newText"),    newText },
    };
}

QVector<ProfileFieldDelta> Profile::fieldDeltas(const Profile& a, const Profile& b)
{
    QVector<ProfileFieldDelta> out;

    // Unit tokens, not suffixes: the suffix is user-visible text, and the
    // temperature one depends on a per-user setting. "s" and "count" mark rows
    // that never reach a user today.
    static const QString kC     = QStringLiteral("celsius");
    static const QString kBar   = QStringLiteral("bar");
    static const QString kMls   = QStringLiteral("mlPerSec");
    static const QString kG     = QStringLiteral("g");
    static const QString kMl    = QStringLiteral("ml");
    static const QString kSec   = QStringLiteral("s");
    static const QString kTank  = QStringLiteral("celsiusTank");
    static const QString kCount = QStringLiteral("count");

    // Half the last decimal ProfileJson writes, so a round-trip cannot manufacture
    // a difference and one editor step always exceeds it. Change with ProfileJson.
    // kTank needs its own token: the tank target is written at ONE decimal, and
    // tokens compare by VALUE, so reusing "celsius" would loosen every frame
    // temperature to 0.05 too.
    auto toleranceFor = [](const QString& unit) {
        if (unit == kG || unit == kMl || unit == kTank) return 0.05;  // ProfileJson 1 decimal
        if (unit == kCount)                            return 0.5;   // integer-valued rows
        return 0.005;                                                // ProfileJson 2 decimals
    };

    // Both audiences read this one walk, so the ORDER here is the order
    // frameDiffReport() prints. A row moved is a changed report.
    auto num = [&out, &toleranceFor](const QString& kind, const QString& unit, double va, double vb,
                      bool dev, bool dialIn, int frame = -1,
                      const QString& frameName = QString()) {
        const double tol = toleranceFor(unit);
        if (qAbs(va - vb) <= tol) return;
        ProfileFieldDelta d;
        d.kind = kind;
        d.unit = unit;
        d.tolerance = tol;
        d.frameIndex = frame;
        d.frameName = frameName;
        d.numeric = true;
        d.oldValue = va;
        d.newValue = vb;
        d.inDeveloperReport = dev;
        d.inDialIn = dialIn;
        out.append(d);
    };
    auto str = [&out](const QString& kind, const QString& va, const QString& vb,
                      bool dev, bool dialIn, int frame = -1,
                      const QString& frameName = QString()) {
        if (va == vb) return;
        ProfileFieldDelta d;
        d.kind = kind;
        d.frameIndex = frame;
        d.frameName = frameName;
        d.numeric = false;
        d.oldText = va;
        d.newText = vb;
        d.inDeveloperReport = dev;
        d.inDialIn = dialIn;
        out.append(d);
    };

    // Printed even when one side has no frames, or a simple-profile diff is empty.
    num(QStringLiteral("step count"), kCount,
        double(a.steps().size()), double(b.steps().size()), true, false);
    num(QStringLiteral("preinfuseFrameCount"), kCount,
        double(a.preinfuseFrameCount()), double(b.preinfuseFrameCount()), true, false);

    // Profile-level dial-in values. Deliberately absent from the developer
    // report: adding them would widen what the TCL parity gate rejects, and a
    // yield or clamp difference is not an import defect.
    num(QStringLiteral("targetWeight"),    kG,   a.targetWeight(),     b.targetWeight(),     false, true);
    num(QStringLiteral("targetVolume"),    kMl,  a.targetVolume(),     b.targetVolume(),     false, true);
    num(QStringLiteral("maximumPressure"), kBar, a.maximumPressure(),  b.maximumPressure(),  false, true);
    num(QStringLiteral("maximumFlow"),     kMls, a.maximumFlow(),      b.maximumFlow(),      false, true);
    num(QStringLiteral("minimumPressure"), kBar, a.minimumPressure(),  b.minimumPressure(),  false, true);
    num(QStringLiteral("tankTemperature"), kTank, a.tankDesiredWaterTemperature(),
                                                 b.tankDesiredWaterTemperature(),            false, true);

    // An AUTHORED value that may legitimately differ from steps[0] (PR
    // Kulitorum/Decenza#961), so a preheat-only edit must not read as unchanged.
    // Skipped when either side was healed by fromJson: that difference describes
    // our repair, not the user's edit.
    if (!a.espressoTemperatureHealed() && !b.espressoTemperatureHealed())
        num(QStringLiteral("espressoTemperature"), kC,
            a.espressoTemperature(), b.espressoTemperature(), false, true);

    // Only when both carry one: otherwise a placeholder dose the author never
    // stated is compared.
    if (a.hasRecommendedDose() && b.hasRecommendedDose())
        num(QStringLiteral("recommendedDose"), kG,
            a.recommendedDose(), b.recommendedDose(), false, true);

    const qsizetype n = qMin(a.steps().size(), b.steps().size());
    for (qsizetype i = 0; i < n; ++i) {
        const ProfileFrame& fa = a.steps()[i];
        const ProfileFrame& fb = b.steps()[i];
        const int idx = int(i);
        const QString& fname = fa.name;

        // Shape fields: developer-only, and they cannot differ at all once the
        // dial-in block's shape gate is met, so a dial-in row would be dead.
        str(QStringLiteral("pump"),       fa.pump,       fb.pump,       true, false, idx, fname);
        str(QStringLiteral("sensor"),     fa.sensor,     fb.sensor,     true, false, idx, fname);
        str(QStringLiteral("transition"), fa.transition, fb.transition, true, false, idx, fname);
        num(QStringLiteral("exitIf"),     kCount, double(fa.exitIf), double(fb.exitIf), true, false, idx, fname);
        if (fa.exitIf)
            str(QStringLiteral("exitType"), fa.exitType, fb.exitType, true, false, idx, fname);

        // Not a shape field (shapeSignature() ignores it), but still dev-only: a
        // reworded prompt is not a dialled value.
        str(QStringLiteral("popup"), fa.popup, fb.popup, true, false, idx, fname);

        num(QStringLiteral("temperature"), kC, fa.temperature, fb.temperature, true, true, idx, fname);

        // Users see the ACTIVE axis. The inactive one is dev-only and keeps
        // functionallyEqual()'s both-sides-set rule.
        if (fa.pump == "pressure") {
            num(QStringLiteral("pressure"), kBar, fa.pressure, fb.pressure, true, true, idx, fname);
            if (fa.flow > 0.1 && fb.flow > 0.1)
                num(QStringLiteral("flow"), kMls, fa.flow, fb.flow, true, false, idx, fname);
        } else {
            num(QStringLiteral("flow"), kMls, fa.flow, fb.flow, true, true, idx, fname);
            if (fa.pressure > 0.1 && fb.pressure > 0.1)
                num(QStringLiteral("pressure"), kBar, fa.pressure, fb.pressure, true, false, idx, fname);
        }

        num(QStringLiteral("seconds"), kSec, fa.seconds, fb.seconds, true, false, idx, fname);
        num(QStringLiteral("volume"),  kMl,  fa.volume,  fb.volume,  true, true,  idx, fname);

        // Only the active exit threshold; the other three are noise from de1app TCL.
        if (fa.exitIf) {
            if      (fa.exitType == "pressure_over")
                num(QStringLiteral("exitPressureOver"), kBar, fa.exitPressureOver,  fb.exitPressureOver,  true, true, idx, fname);
            else if (fa.exitType == "pressure_under")
                num(QStringLiteral("exitPressureUnder"), kBar, fa.exitPressureUnder, fb.exitPressureUnder, true, true, idx, fname);
            else if (fa.exitType == "flow_over")
                num(QStringLiteral("exitFlowOver"), kMls, fa.exitFlowOver, fb.exitFlowOver, true, true, idx, fname);
            else if (fa.exitType == "flow_under")
                num(QStringLiteral("exitFlowUnder"), kMls, fa.exitFlowUnder, fb.exitFlowUnder, true, true, idx, fname);
        }

        num(QStringLiteral("exitWeight"), kG, fa.exitWeight, fb.exitWeight, true, true, idx, fname);
        // A max FLOW on a pressure frame, a max PRESSURE on a flow frame: why
        // dialInDeltas() groups on (kind, unit).
        num(QStringLiteral("maxFlowOrPressure"),
            fa.pump == "pressure" ? kMls : kBar,
            fa.maxFlowOrPressure, fb.maxFlowOrPressure, true, true, idx, fname);
        // A loop constant, so dev-only. The LIMITER's unit, not kCount: the range
        // is continuous (shipped profiles carry 0.2, 0.9, 1.0, 1.5, 2.5, 3.0, 3.5),
        // and kCount's 0.5 tolerance would hide differences in (0.1, 0.5] from the
        // TCL import parity gate.
        num(QStringLiteral("maxFlowOrPressureRange"),
            fa.pump == "pressure" ? kMls : kBar,
            fa.maxFlowOrPressureRange, fb.maxFlowOrPressureRange, true, false, idx, fname);

        // Dial-in only, and LAST so the developer report's order is untouched: a
        // rename is a user signal, not a portability defect for the TCL gate.
        str(QStringLiteral("name"), fa.name, fb.name, false, true, idx, fname);
    }

    // Deliberately absent: `moving` and `previousPressure/Flow/Temperature` are
    // Direct Setpoint Control state no writer serializes; the simple-editor mirrors
    // (preinfusion*, espresso*, flowProfile*) restate a 2a/2b profile's frames; the
    // limiter RANGES are control-loop constants.
    return out;
}

QVector<ProfileFieldDelta> Profile::dialInDeltas(const Profile& base, const Profile& user)
{
    const QVector<ProfileFieldDelta> all = fieldDeltas(base, user);
    const qsizetype frames = qMin(base.steps().size(), user.steps().size());

    QVector<ProfileFieldDelta> rows;
    for (const ProfileFieldDelta& d : all)
        if (d.inDialIn) rows.append(d);

    if (frames < 2) return rows;

    // Collapse a field only when EVERY frame changed identically: two of five is
    // two edits and needs its frame numbers. Grouped on (kind, UNIT):
    // maxFlowOrPressure differs by pump, and 69 of the 100 bundled profiles are
    // mixed-pump.
    const auto groupKey = [](const ProfileFieldDelta& d) {
        return d.kind + QLatin1Char('\x1f') + d.unit;
    };

    QHash<QString, QVector<qsizetype>> byKind;   // (kind,unit) -> indices into rows
    for (qsizetype i = 0; i < rows.size(); ++i)
        if (rows[i].frameIndex >= 0) byKind[groupKey(rows[i])].append(i);

    QSet<qsizetype> dropped;
    QHash<QString, ProfileFieldDelta> collapsed;
    for (auto it = byKind.cbegin(); it != byKind.cend(); ++it) {
        const QVector<qsizetype>& idxs = it.value();
        if (idxs.size() != frames) continue;

        const ProfileFieldDelta& first = rows[idxs.first()];
        bool identical = true;
        for (qsizetype i : idxs) {
            const ProfileFieldDelta& d = rows[i];
            identical = first.numeric
                ? (qAbs(d.oldValue - first.oldValue) <= first.tolerance
                   && qAbs(d.newValue - first.newValue) <= first.tolerance)
                : (d.oldText == first.oldText && d.newText == first.newText);
            if (!identical) break;
        }
        if (!identical) continue;

        ProfileFieldDelta one = first;
        one.frameIndex = -1;
        one.frameName.clear();
        collapsed.insert(it.key(), one);
        for (qsizetype i : idxs) dropped.insert(i);
    }

    if (dropped.isEmpty()) return rows;

    // Each collapsed row goes where its first occurrence was.
    QVector<ProfileFieldDelta> out;
    out.reserve(rows.size());
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (!dropped.contains(i)) { out.append(rows[i]); continue; }
        const QString key = groupKey(rows[i]);
        if (byKind.value(key).first() == i) out.append(collapsed.value(key));
    }
    return out;
}

QString Profile::frameDiffReport(const Profile& a, const Profile& b)
{
    QString report;
    for (const ProfileFieldDelta& d : fieldDeltas(a, b)) {
        if (!d.inDeveloperReport) continue;
        // Looser than the emitting tolerance (dial-in needs one 0.1 g editor
        // step): absorbs TCL-vs-JSON noise and keeps this output byte-identical
        // to the hand-written report it replaced.
        if (d.numeric && qAbs(d.oldValue - d.newValue) <= 0.1) continue;
        const QString prefix = d.frameIndex >= 0
            ? QStringLiteral("  FRAME[%1] ").arg(d.frameIndex)
            : QStringLiteral("  ");
        const QString va = d.numeric ? QString::number(d.oldValue) : d.oldText;
        const QString vb = d.numeric ? QString::number(d.newValue) : d.newText;
        report += prefix + d.kind + ": A=" + va + " B=" + vb + "\n";
    }
    return report;
}

QString Profile::inferBeverageType(const QString& title, const QList<ProfileFrame>& steps)
{
    const QString t = title.toLower();

    // 1. Title keywords, first match wins. Order matters: "tea" is checked
    // before the pourover keywords so "Cold Brew Tea" lands in tea_portafilter
    // rather than pourover (profile-import-beverage-inference scenario).
    if (t.contains(QLatin1String("clean")) || t.contains(QLatin1String("flush"))
        || t.contains(QLatin1String("backflush")) || t.contains(QLatin1String("descale")))
        return QStringLiteral("cleaning");
    if (t.contains(QLatin1String("calibrat")))
        return QStringLiteral("calibrate");
    // "tea" and "chai" need word boundaries: "Steam", "Steady" and "chain"
    // all contain them as substrings.
    static const QRegularExpression kTeaWord(QStringLiteral("\\b(tea|chai)\\b"));
    if (kTeaWord.match(t).hasMatch() || t.contains(QLatin1String("steep"))
        || t.contains(QLatin1String("matcha")))
        return QStringLiteral("tea_portafilter");
    static const QStringList kPourKeywords = {
        QStringLiteral("pour over"), QStringLiteral("pourover"), QStringLiteral("filter"),
        QStringLiteral("v60"), QStringLiteral("aeropress"), QStringLiteral("chemex"),
        QStringLiteral("cold brew"), QStringLiteral("drip"), QStringLiteral("immersion"),
    };
    for (const QString& kw : kPourKeywords) {
        if (t.contains(kw))
            return QStringLiteral("pourover");
    }

    // 2. Shape: highest pressure across steps (setpoint for a pressure step,
    // limiter for a flow step) under 3 bar, or any step at/below 40C, reads as
    // pourover regardless of title. A flow step whose limiter is 0 has the
    // IgnoreLimit flag set (profileframe.h:68) — unlimited pressure, not 0 bar —
    // so it contributes no pressure evidence. Frameless profiles skip this.
    if (!steps.isEmpty()) {
        double maxPressure = 0.0;
        bool pressureEvidence = false;
        bool coldStep = false;
        for (const ProfileFrame& f : steps) {
            if (f.pump == QLatin1String("flow")) {
                if (f.maxFlowOrPressure > 0.0) {
                    maxPressure = std::max(maxPressure, f.maxFlowOrPressure);
                    pressureEvidence = true;
                }
            } else {
                maxPressure = std::max(maxPressure, f.pressure);
                pressureEvidence = true;
            }
            if (f.temperature > 0.0 && f.temperature <= 40.0)
                coldStep = true;
        }
        if ((pressureEvidence && maxPressure < 3.0) || coldStep)
            return QStringLiteral("pourover");
    }

    // 3. Otherwise espresso.
    return QStringLiteral("espresso");
}

QString Profile::titleToFilename(const QString& title)
{
    // NFD decomposition splits an accented char into base + combining mark, so
    // stripping the marks leaves the base letter, for every accent.
    static const QRegularExpression reCombining(QStringLiteral("[\\x{0300}-\\x{036f}]"));
    QString decomposed = title.normalized(QString::NormalizationForm_D);
    decomposed.remove(reCombining);

    QString sanitized;
    sanitized.reserve(decomposed.size());
    for (const QChar& c : decomposed)
        sanitized += c.isLetterOrNumber() ? c.toLower() : QLatin1Char('_');

    while (sanitized.contains(QLatin1String("__")))
        sanitized.replace(QLatin1String("__"), QLatin1String("_"));
    while (sanitized.startsWith(QLatin1Char('_'))) sanitized.remove(0, 1);
    while (sanitized.endsWith(QLatin1Char('_')))   sanitized.chop(1);

    return sanitized;
}

QStringList Profile::validationErrors() const {
    QStringList errors;

    if (m_steps.isEmpty()) {
        errors << "Profile has no steps";
    }

    // The key is the whole diagnosis: name it so the message is worth reporting.
    if (!m_unsupportedStepKeys.isEmpty()) {
        errors << QStringLiteral(
                      "Profile uses step settings this version does not understand "
                      "(%1). It was not imported, because ignoring them would brew "
                      "a different shot than the profile describes. Please report this.")
                      .arg(m_unsupportedStepKeys.join(QStringLiteral(", ")));
    }

    if (!m_malformedValues.isEmpty()) {
        errors << QStringLiteral(
                      "Profile contains values this version cannot read (%1). It was not "
                      "imported, because guessing a number would brew a different shot "
                      "than the profile describes. A decimal comma (\"9,5\") is the "
                      "usual cause. Please report this.")
                      .arg(m_malformedValues.join(QStringLiteral(", ")));
    }

    if (m_steps.size() > MAX_FRAMES) {
        errors << QString("Profile has %1 steps, maximum is %2").arg(m_steps.size()).arg(MAX_FRAMES);
    }

    for (int i = 0; i < m_steps.size(); i++) {
        const auto& step = m_steps[i];
        if (step.seconds < 0) {
            errors << QString("Step %1 has negative duration").arg(i + 1);
        }
        if (step.temperature < 70 || step.temperature > 100) {
            errors << QString("Step %1 temperature out of range (70-100°C)").arg(i + 1);
        }
    }

    return errors;
}

QString Profile::describeFrames() const
{
    if (m_steps.isEmpty()) return QString();

    // One dense line per frame to minimise AI token usage.
    QString result;
    QTextStream out(&result);
    out << "## Profile Steps (" << m_steps.size() << " frames)\n\n";

    for (int i = 0; i < m_steps.size(); i++) {
        const auto& f = m_steps[i];
        bool isFlow = f.isFlowControl();

        out << (i + 1) << ". ";
        if (!f.name.isEmpty())
            out << f.name << " ";
        out << "(" << QString::number(f.seconds, 'f', 0) << "s) ";
        if (isFlow)
            out << "FLOW " << QString::number(f.flow, 'f', 1) << "ml/s";
        else
            out << "PRESSURE " << QString::number(f.pressure, 'f', 1) << "bar";
        out << " " << QString::number(f.temperature, 'f', 0) << "\u00B0C";

        // Critical for lever/D-Flow profiles, where control mode switches mid-ramp.
        if (i > 0 && f.transition == "smooth") {
            const auto& prev = m_steps[i - 1];
            bool prevIsFlow = prev.isFlowControl();
            if (prevIsFlow != isFlow) {
                if (prevIsFlow)
                    out << " (from FLOW " << QString::number(prev.flow, 'f', 1) << "ml/s)";
                else
                    out << " (from PRESSURE " << QString::number(prev.pressure, 'f', 1) << "bar)";
            } else {
                double prevVal = isFlow ? prev.flow : prev.pressure;
                double curVal = isFlow ? f.flow : f.pressure;
                if (std::abs(prevVal - curVal) > 0.1) {
                    out << " (ramp from " << QString::number(prevVal, 'f', 1) << ")";
                }
            }
        }

        if (f.exitIf) {
            if (f.exitType == "pressure_over" && f.exitPressureOver > 0)
                out << " exit:p>" << QString::number(f.exitPressureOver, 'f', 1);
            else if (f.exitType == "pressure_under" && f.exitPressureUnder > 0)
                out << " exit:p<" << QString::number(f.exitPressureUnder, 'f', 1);
            else if (f.exitType == "flow_over" && f.exitFlowOver > 0)
                out << " exit:f>" << QString::number(f.exitFlowOver, 'f', 1);
            else if (f.exitType == "flow_under" && f.exitFlowUnder > 0)
                out << " exit:f<" << QString::number(f.exitFlowUnder, 'f', 1);
        }
        if (f.exitWeight > 0)
            out << " exit:w" << QString::number(f.exitWeight, 'f', 1) << "g";

        if (f.maxFlowOrPressure > 0)
            out << " lim:" << QString::number(f.maxFlowOrPressure, 'f', 1)
                << (isFlow ? "bar" : "ml/s");

        out << "\n";
    }

    return result;
}

QVector<double> Profile::flowStepPressureLimitsBar() const
{
    QVector<double> out;
    out.reserve(m_steps.size());
    for (const ProfileFrame& f : m_steps)
        out.append(f.isFlowControl() ? f.maxFlowOrPressure : 0.0);
    return out;
}

QString Profile::describeFramesFromJson(const QString& json)
{
    if (json.isEmpty()) return QString();
    Profile p = Profile::loadFromJsonString(json);
    if (p.steps().isEmpty()) {
        // An empty title means the parse failed.
        if (p.title().isEmpty()) {
            DIAG_WARN(PROFILES, "Profile") << "describeFramesFromJson: Could not parse profile JSON";
            return QStringLiteral("(Profile steps not available — stored profile data could not be parsed)\n");
        }
        return QString();
    }
    return p.describeFrames();
}

int Profile::countPreinfuseFrames(const QList<ProfileFrame>& steps) {
    int count = 0;
    for (const auto& step : steps) {
        if (step.exitIf) {
            count++;
        } else {
            break;
        }
    }
    return count;
}

int Profile::countPreinfuseFramesWithForcedRise(const QList<ProfileFrame>& steps) {
    int count = countPreinfuseFrames(steps);
    for (const auto& step : steps) {
        if (ProfileFrame::isForcedRiseName(step.name)) count++;
    }
    return count;
}

int Profile::applyDefaultPressureFlowLimit() {
    const double range = m_maximumFlowRangeDefault > 0.0 ? m_maximumFlowRangeDefault : 1.0;
    int changed = 0;

    // settings_2a has no per-frame limiter — its one knob is the scalar, and
    // regenerateSimpleFrames() rebuilds the frames from it. Default it too, or the next
    // regeneration restores the unlimited frames the loop below just fixed.
    if (m_profileType == QLatin1String("settings_2a") && m_maximumFlow <= 0.0) {
        m_maximumFlow = kDefaultPressureFlowLimit;
        if (m_maximumFlowRangeDefault <= 0.0) m_maximumFlowRangeDefault = range;
        if (m_maximumFlowRangeAdvanced <= 0.0) m_maximumFlowRangeAdvanced = range;
        changed++;
    }

    for (ProfileFrame& step : m_steps) {
        // On a flow step the limiter is a PRESSURE limit, where off is still legal.
        if (step.pump != QLatin1String("pressure")) continue;
        if (step.maxFlowOrPressure > 0.0) continue;
        step.maxFlowOrPressure = kDefaultPressureFlowLimit;
        if (step.maxFlowOrPressureRange <= 0.0) step.maxFlowOrPressureRange = range;
        changed++;
    }

    return changed;
}

QByteArray Profile::toHeaderBytes() const {
    // Profile header: 5 bytes
    // HeaderV (1), NumberOfFrames (1), NumberOfPreinfuseFrames (1),
    // MinimumPressure (U8P4, 1), MaximumFlow (U8P4, 1)

    QByteArray header(5, 0);
    header[0] = 1;  // HeaderV
    header[1] = static_cast<char>(m_steps.size());  // NumberOfFrames
    header[2] = static_cast<char>(m_preinfuseFrameCount);  // NumberOfPreinfuseFrames
    // De1app defaults to IgnoreLimit, so MinimumPressure and MaximumFlow are not
    // used as constraints. Hardcode to match de1app (binary.tcl:867-868).
    header[3] = 0;  // MinimumPressure
    header[4] = BinaryCodec::encodeU8P4(6.0);  // MaximumFlow

    return header;
}

QList<QByteArray> Profile::toFrameBytes() const {
    QList<QByteArray> frames;

    // Regular frames
    for (int i = 0; i < m_steps.size(); i++) {
        const ProfileFrame& step = m_steps[i];

        // Frame: 8 bytes
        // FrameToWrite (1), Flag (1), SetVal (U8P4, 1), Temp (U8P1, 1),
        // FrameLen (F8_1_7, 1), TriggerVal (U8P4, 1), MaxVol (U10P0, 2)

        QByteArray frame(8, 0);
        frame[0] = static_cast<char>(i);  // FrameToWrite
        frame[1] = static_cast<char>(step.computeFlags());  // Flag
        frame[2] = BinaryCodec::encodeU8P4(step.getSetVal());  // SetVal
        frame[3] = BinaryCodec::encodeU8P1(step.temperature);  // Temp
        frame[4] = BinaryCodec::encodeF8_1_7(step.seconds);  // FrameLen
        frame[5] = BinaryCodec::encodeU8P4(step.getTriggerVal());  // TriggerVal

        uint16_t maxVol = BinaryCodec::encodeU10P0(step.volume);
        frame[6] = static_cast<char>((maxVol >> 8) & 0xFF);
        frame[7] = static_cast<char>(maxVol & 0xFF);

        frames.append(frame);
    }

    // Extension frames (for max flow/pressure limits)
    for (int i = 0; i < m_steps.size(); i++) {
        const ProfileFrame& step = m_steps[i];

        if (step.maxFlowOrPressure > 0) {
            QByteArray extFrame(8, 0);
            extFrame[0] = static_cast<char>(i + 32);  // FrameToWrite + 32 for extension
            extFrame[1] = BinaryCodec::encodeU8P4(step.maxFlowOrPressure);
            extFrame[2] = BinaryCodec::encodeU8P4(step.maxFlowOrPressureRange);
            // Bytes 3-7 are padding (zeros)

            frames.append(extFrame);
        }
    }

    // Tail frame
    QByteArray tailFrame(8, 0);
    tailFrame[0] = static_cast<char>(m_steps.size());  // FrameToWrite = number of frames

    // MaxTotalVolume as a bare 16-bit 0, NOT encodeU10P0 (which ORs in the bit-10
    // marker 0x0400): de1app sends 0x0000 (binary.tcl:1001, finding WIRE-1), and
    // its comment there says the high bit toggles preinfusion tracking, so the
    // firmware may act on it. The per-frame MaxVol keeps the marker.
    tailFrame[1] = 0;
    tailFrame[2] = 0;
    // Bytes 3-7 are padding (zeros)

    frames.append(tailFrame);

    return frames;
}

void Profile::regenerateSimpleFrames() {
    if (m_profileType != QLatin1String("settings_2a")
        && m_profileType != QLatin1String("settings_2b")) {
        DIAG_WARN(PROFILES, "Profile") << "regenerateSimpleFrames called on non-simple profile type:" << m_profileType;
        return;
    }

    // Clearing first makes materializedSteps() regenerate rather than return them.
    m_steps.clear();
    m_steps = materializedSteps();

    m_preinfuseFrameCount = countPreinfuseFramesWithForcedRise(m_steps);

    // Do NOT sync m_espressoTemperature from the first frame: the caller
    // (ProfileEditModel) sets it from tempStart.
}

// The plugins mutate frames IN PLACE (`array set filling [lindex ... 0]`), so every
// field they do not name survives; Decenza builds frames from constants. This
// restores that semantics (findings DF-1, DF-2, DF-5, AF-6) rather than patching
// fields one by one (issue #331 restored only volume and exitWeight).
// Roles are POSITIONAL, as in the plugins, and frames are matched by role, not
// index: a 6-frame profile upgraded to 9 restores Filling onto Filling, not Pre
// Fill. A role with no old counterpart keeps the generator's values, which are
// the plugin's own template literals.
void Profile::restoreFieldsThePluginNeverWrites(const QList<ProfileFrame>& oldSteps) {
    if (oldSteps.isEmpty() || m_steps.isEmpty()) return;

    enum Role { PreFilling, Filling, Soaking, SecondFill, Pause,
                RampUp, RampDown, PouringStart, Pouring, RoleCount };

    // set_profile_index (A_Flow/code.tcl:171-190) for A-Flow; D-Flow is always
    // the three frames its `prep` indexes directly. Returns -1 for a role the
    // layout does not have.
    const bool aflow = editorType() == QLatin1String("aflow");
    auto roleIndex = [aflow](qsizetype n, Role r) -> qsizetype {
        if (!aflow) {
            if (n < 3) return -1;
            switch (r) {
            case Filling: return 0;
            case Soaking: return 1;
            case Pouring: return 2;
            default:      return -1;
            }
        }
        const bool nine = n > 8;
        if (n < (nine ? 9 : 6)) return -1;
        switch (r) {
        // Pre Fill / 2nd Fill / Pause exist ONLY in the 9-frame layout.
        case PreFilling:   return nine ? 0 : -1;
        case Filling:      return nine ? 1 : 0;
        case Soaking:      return nine ? 2 : 1;
        case SecondFill:   return nine ? 3 : -1;
        case Pause:        return nine ? 4 : -1;
        case RampUp:       return nine ? 5 : 2;
        case RampDown:     return nine ? 6 : 3;
        case PouringStart: return nine ? 7 : 4;
        case Pouring:      return nine ? 8 : 5;
        default:           return -1;
        }
    };

    // Exactly what each plugin's update_* proc assigns. Everything absent here is
    // restored from the old frame.
    //   D-Flow — plugin.tcl:338-353
    //   A-Flow — code.tcl:251-296
    struct Written {
        bool temperature = false, pressure = false, flow = false, seconds = false;
        bool volume = false, weight = false, limiter = false;
        bool exitPressureOver = false, exitFlowOver = false, exitFlowUnder = false;
    };
    // The 2nd Fill / Pause write-set is CONDITIONAL on the toggle, so this takes
    // the flag rather than being a pure function of the role (code.tcl:372-380):
    //   on  -> seconds AND temperature are written
    //   off -> only seconds is zeroed; the temperature is left alone
    const bool secondFill = m_profileParams.secondFillEnabled;

    // Flow Start activates only when the post-split ramp-up ends under a second
    // (code.tcl:276); the generated frames already carry the split.
    bool shortRamp = false;
    if (aflow) {
        const qsizetype ru = roleIndex(m_steps.size(), RampUp);
        if (ru >= 0) shortRamp = m_steps[ru].seconds < 1.0;
    }

    auto written = [aflow, secondFill, shortRamp](Role r) {
        Written w;
        switch (r) {
        case PreFilling:
            // update_A-Flow writes only the TEMPERATURE here (code.tcl:382).
            w.temperature = true;
            break;
        case SecondFill:
        case Pause:
            w.seconds = true;
            w.temperature = secondFill;
            break;
        case Filling:
            w.temperature = true;
            // D-Flow also DERIVES the fill pressure and its pressure-over exit
            // from the soak pressure; A-Flow writes neither.
            w.pressure = w.exitPressureOver = !aflow;
            break;
        case Soaking:
            w.temperature = w.pressure = w.seconds = w.volume = w.weight = true;
            break;
        case RampUp:
            w.temperature = w.pressure = w.seconds = w.exitFlowOver = true;
            break;
        case RampDown:
            w.temperature = w.seconds = w.exitFlowUnder = true;
            break;
        case PouringStart:
            // temperature, flow and seconds on BOTH branches (code.tcl:273-274,
            // 277/284); the exit fields ONLY on the short-ramp branch
            // (code.tcl:276-283), so elsewhere an arriving exit_if 1 stays live
            // (stock profiles carry exit_if 0).
            w.temperature = w.flow = w.seconds = true;
            w.exitFlowOver = shortRamp;
            break;
        case Pouring:
            w.temperature = w.flow = w.limiter = true;
            break;
        default:
            break;
        }
        return w;
    };

    // Neither canonical layout: every role resolves to -1 and nothing is restored
    // (prepDFlow/prepAFlow warn on the read side).
    const qsizetype frameCount = m_steps.size();
    const bool recognisedLayout =
        aflow ? (frameCount == 6 || frameCount == 9) : (frameCount == 3);
    if (!recognisedLayout) {
        DIAG_WARN(PROFILES, "Profile") << "restoreFieldsThePluginNeverWrites:" << m_title << "has" << frameCount
                   << "frames, which is not a" << (aflow ? "6- or 9-frame A-Flow"
                                                         : "3-frame D-Flow")
                   << "layout — fields the plugin preserves were NOT restored";
    }

    for (int r = 0; r < RoleCount; ++r) {
        const qsizetype oldIdx = roleIndex(oldSteps.size(), Role(r));
        const qsizetype newIdx = roleIndex(m_steps.size(), Role(r));
        if (oldIdx < 0 || newIdx < 0) continue;

        const ProfileFrame& o = oldSteps[oldIdx];
        ProfileFrame& n = m_steps[newIdx];
        const Written w = written(Role(r));

        if (!w.temperature)      n.temperature = o.temperature;
        if (!w.pressure)         n.pressure = o.pressure;
        if (!w.flow)             n.flow = o.flow;
        if (!w.seconds)          n.seconds = o.seconds;
        if (!w.volume)           n.volume = o.volume;
        if (!w.weight)           n.exitWeight = o.exitWeight;
        if (!w.limiter)          n.maxFlowOrPressure = o.maxFlowOrPressure;
        if (!w.exitPressureOver) n.exitPressureOver = o.exitPressureOver;
        if (!w.exitFlowOver)     n.exitFlowOver = o.exitFlowOver;
        if (!w.exitFlowUnder)    n.exitFlowUnder = o.exitFlowUnder;
    }
}

void Profile::regenerateFromParams() {
    if (editorType() == QLatin1String("advanced")) {
        return;
    }

    // ProfileParams' defaults are live values, not sentinels: a default-constructed
    // struct generates a plausible profile that brews something else (REC-1;
    // design D7).
    if (!m_hasProfileParams) {
        DIAG_WARN(PROFILES, "Profile") << "regenerateFromParams: no established profile parameters for" << m_title
                   << "— keeping its frames rather than generating from defaults";
        return;
    }

    QList<ProfileFrame> oldSteps = m_steps;

    m_steps = ProfileGenerator::generateFrames(m_profileParams);

    if (m_steps.size() == 1 && m_steps[0].name == "empty") {
        DIAG_WARN(PROFILES, "Profile") << "regenerateFromParams: params produced fallback empty frame"
                   << "- check profile parameters for" << m_title;
    }

    // ONLY the plugin editors: D-Flow's 0/1/2 role map on 2a/2b frames would
    // restore the wrong frames onto each other.
    const QString et = editorType();
    if (et == QLatin1String("dflow") || et == QLatin1String("aflow"))
        restoreFieldsThePluginNeverWrites(oldSteps);

    m_targetWeight = m_profileParams.targetWeight;
    m_targetVolume = m_profileParams.targetVolume;
    // Use first frame temperature (matches de1app behavior)
    if (!m_steps.isEmpty()) {
        m_espressoTemperature = m_steps.first().temperature;
    }

    // de1app recounts for simple profiles but preserves the count for advanced ones
    // (settings_to_advanced_list), which D-Flow/A-Flow are.
    if (m_profileParams.editorType == EditorType::Pressure
        || m_profileParams.editorType == EditorType::Flow) {
        m_preinfuseFrameCount = countPreinfuseFramesWithForcedRise(m_steps);
    }
}
