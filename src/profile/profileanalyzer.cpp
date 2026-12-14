#include "core/diagnosticlogging.h"
#include "profileanalyzer.h"
#include <QDebug>
#include <cmath>

namespace {

// The plugins' two rounding helpers (de1app vars.tcl), used verbatim wherever
// prep uses them. Where prep does NOT round, neither do we — `soaking(pressure)`
// reaching the editor unrounded is the plugin's behaviour, not an oversight.
double roundToOneDigit(double v) { return std::round(v * 10.0) / 10.0; }
double roundToInteger(double v)  { return std::round(v); }

}  // namespace

// D-Flow's `proc prep` — plugin.tcl:195-210.
//
//   array set filling [lindex $::settings(advanced_shot) 0]
//   array set soaking [lindex $::settings(advanced_shot) 1]
//   array set pouring [lindex $::settings(advanced_shot) 2]
//
// Fixed indices, no pattern matching. Note pouring_pressure comes from the
// LIMITER (max_flow_or_pressure), not the frame's pressure setpoint — the pour
// frame is flow-driven and the pressure the user set is its cap.
ProfileParams ProfileAnalyzer::prepDFlow(const Profile& profile, bool* derived) {
    if (derived) *derived = false;
    ProfileParams params = profile.profileParams();
    params.editorType = EditorType::DFlow;
    params.targetWeight = profile.targetWeight();
    params.targetVolume = profile.targetVolume();

    const auto& steps = profile.steps();
    if (steps.size() < 3) {
        // The plugin would leave its globals at whatever the last profile set;
        // we keep the profile's own params and say so, rather than inventing a
        // shape the frames do not have.
        DIAG_WARN(PROFILES, "ProfileAnalyzer") << "prepDFlow:" << profile.title() << "has" << steps.size()
                   << "frames, expected 3 — parameters left as they were";
        return params;
    }

    const ProfileFrame& filling = steps[0];
    const ProfileFrame& soaking = steps[1];
    const ProfileFrame& pouring = steps[2];

    params.fillTemperature = filling.temperature;
    params.infuseTime      = roundToOneDigit(soaking.seconds);
    params.infusePressure  = soaking.pressure;
    params.infuseVolume    = soaking.volume;
    params.infuseWeight    = soaking.exitWeight;
    params.pourFlow        = roundToOneDigit(pouring.flow);
    params.pourPressure    = pouring.maxFlowOrPressure;
    params.pourTemperature = pouring.temperature;
    if (derived) *derived = true;
    return params;
}

// A-Flow's `proc prep` — code.tcl:194-240, with roles from `set_profile_index`
// (code.tcl:171-190).
//
// Three things here are not guessable from Decenza's side and are the whole of
// findings AF-1 through AF-5:
//
//   * pouring_flow comes from POURING_START, not from pouring. The pouring frame
//     carries the DOUBLED flow when flow-up is on, so reading it there doubles
//     the value on every save (AF-1).
//   * ramp_updown_seconds is the SUM of both ramp frames, not either one (AF-3).
//   * all three toggles are derived from frame structure, never stored (AF-2/4).
ProfileParams ProfileAnalyzer::prepAFlow(const Profile& profile, bool* derived) {
    if (derived) *derived = false;
    ProfileParams params = profile.profileParams();
    params.editorType = EditorType::AFlow;
    params.targetWeight = profile.targetWeight();
    params.targetVolume = profile.targetVolume();

    const auto& steps = profile.steps();
    const qsizetype n = steps.size();

    // set_profile_index: `> 8` selects the 9-frame layout, else the legacy one.
    const bool nine = n > 8;
    const qsizetype iFilling      = nine ? 1 : 0;
    const qsizetype iSoaking      = nine ? 2 : 1;
    const qsizetype iPause        = nine ? 4 : -1;
    const qsizetype iRampUp       = nine ? 5 : 2;
    const qsizetype iRampDown     = nine ? 6 : 3;
    const qsizetype iPouringStart = nine ? 7 : 4;
    const qsizetype iPouring      = nine ? 8 : 5;

    if (n < (nine ? 9 : 6)) {
        DIAG_WARN(PROFILES, "ProfileAnalyzer") << "prepAFlow:" << profile.title() << "has" << n
                   << "frames, too few for either A-Flow layout — parameters left as they were";
        return params;
    }

    const ProfileFrame& filling      = steps[iFilling];
    const ProfileFrame& soaking      = steps[iSoaking];
    const ProfileFrame& rampUp       = steps[iRampUp];
    const ProfileFrame& rampDown     = steps[iRampDown];
    const ProfileFrame& pouringStart = steps[iPouringStart];
    const ProfileFrame& pouring      = steps[iPouring];

    params.fillTemperature = filling.temperature;
    // prep also reads filling(flow) into ::Aflow_filling_flow, but only the demo
    // graph consumes it (code.tcl:570) — update_A-Flow never writes that field, so
    // Decenza has no parameter for it either.
    params.infuseTime      = roundToOneDigit(soaking.seconds);
    params.infusePressure  = soaking.pressure;
    params.infuseVolume    = soaking.volume;
    params.infuseWeight    = soaking.exitWeight;
    params.rampTime        = roundToInteger(rampUp.seconds + rampDown.seconds);
    params.pourFlow        = roundToOneDigit(pouringStart.flow);
    params.pourPressure    = rampUp.pressure;
    params.pourTemperature = rampUp.temperature;

    params.rampDownEnabled  = rampDown.seconds > 0;
    params.flowExtractionUp = pouring.flow > params.pourFlow;  // vs the ROUNDED value
    params.secondFillEnabled = nine && steps[iPause].seconds > 0;

    if (derived) *derived = true;
    return params;
}

ProfileParams ProfileAnalyzer::extractProfileParams(const Profile& profile, bool* derived) {
    if (derived) *derived = false;
    ProfileParams params;
    const auto& steps = profile.steps();

    if (steps.isEmpty()) {
        return params;
    }

    // A profile the plugins own is read by the plugins' own rule. Everything
    // below is pattern detection for profiles with no plugin — a three-frame
    // D-Flow shape detector, wrong for a nine-frame A-Flow (findings AF-1..AF-5).
    const QString et = profile.editorType();
    if (et == QLatin1String("dflow")) return prepDFlow(profile, derived);
    if (et == QLatin1String("aflow")) return prepAFlow(profile, derived);

    params.targetWeight = profile.targetWeight();
    params.targetVolume = profile.targetVolume();

    double profileTemp = profile.espressoTemperature();
    params.fillTemperature = profileTemp;
    params.pourTemperature = profileTemp;

    int fillIndex = 0;
    int infuseIndex = -1;
    int rampIndex = -1;
    int pourIndex = -1;

    if (isFillFrame(steps[0])) {
        fillIndex = 0;
    }

    for (int i = static_cast<int>(steps.size()) - 1; i >= 1; i--) {
        if (isPourFrame(steps[i])) {
            pourIndex = i;
            break;
        }
    }

    for (int i = fillIndex + 1; i < pourIndex; i++) {
        if (isRampFrame(steps[i])) {
            rampIndex = i;
        } else if (isInfuseFrame(steps[i])) {
            infuseIndex = i;
        }
    }

    if (fillIndex >= 0 && fillIndex < steps.size()) {
        const auto& fillFrame = steps[fillIndex];
        if (fillFrame.temperature > 0) {
            params.fillTemperature = fillFrame.temperature;
        }
    }

    if (infuseIndex >= 0 && infuseIndex < steps.size()) {
        const auto& infuseFrame = steps[infuseIndex];
        params.infusePressure = extractInfusePressure(infuseFrame);
        params.infuseTime = extractInfuseTime(infuseFrame);
        params.infuseVolume = infuseFrame.volume > 0 ? infuseFrame.volume : 100.0;
        params.infuseWeight = infuseFrame.exitWeight;
    }

    if (rampIndex >= 0 && rampIndex < steps.size()) {
        params.rampTime = steps[rampIndex].seconds;
    }

    if (pourIndex >= 0 && pourIndex < steps.size()) {
        const auto& pourFrame = steps[pourIndex];

        if (pourFrame.pump == "flow") {
            params.pourFlow = extractPourFlow(pourFrame);
            params.pourPressure = extractPressureLimit(pourFrame);
            if (params.pourPressure <= 0) params.pourPressure = 9.0;
        } else {
            params.pourPressure = extractPourPressure(pourFrame);
            double flowLimit = extractFlowLimit(pourFrame);
            params.pourFlow = flowLimit > 0 ? flowLimit : 2.0;
        }

        if (pourFrame.temperature > 0) {
            params.pourTemperature = pourFrame.temperature;
        }
    }

    return params;
}

bool ProfileAnalyzer::framesFitEditorLayout(const Profile& profile) {
    const qsizetype n = profile.steps().size();
    const QString et = profile.editorType();
    // Matches prep's own guards exactly: prepAFlow picks `nine = n > 8` and then
    // requires n >= (nine ? 9 : 6), which reduces to n >= 6.
    if (et == QLatin1String("dflow")) return n >= 3;
    if (et == QLatin1String("aflow")) return n >= 6;
    return true;
}

// === Frame Pattern Detection ===

bool ProfileAnalyzer::isFillFrame(const ProfileFrame& frame) {
    QString nameLower = frame.name.toLower();
    if (nameLower.contains("fill")) {
        return true;
    }

    // A pressure_over exit detects puck saturation
    if (frame.pressure <= 6.0 && frame.exitIf && frame.exitType == "pressure_over") {
        return true;
    }

    return false;
}

bool ProfileAnalyzer::isRampFrame(const ProfileFrame& frame) {
    QString nameLower = frame.name.toLower();
    if (nameLower.contains("ramp") && !nameLower.contains("down")) {
        return true;
    }

    if (frame.transition == "smooth" && frame.seconds > 0 && frame.seconds <= 15) {
        return true;
    }

    return false;
}

bool ProfileAnalyzer::isInfuseFrame(const ProfileFrame& frame) {
    QString nameLower = frame.name.toLower();
    if (nameLower.contains("infus") || nameLower.contains("soak") ||
        nameLower.contains("preinf")) {
        return true;
    }

    if (frame.pump == "pressure" && frame.pressure <= 6.0 &&
        frame.seconds > 0 && frame.seconds <= 60) {
        return true;
    }

    return false;
}

bool ProfileAnalyzer::isPourFrame(const ProfileFrame& frame) {
    QString nameLower = frame.name.toLower();
    if (nameLower.contains("pour") || nameLower.contains("extract") ||
        nameLower.contains("hold")) {
        return true;
    }

    if ((frame.pressure >= 6.0 || frame.pump == "flow") && frame.seconds >= 30) {
        return true;
    }

    return false;
}

// === Parameter Extraction ===

double ProfileAnalyzer::extractInfusePressure(const ProfileFrame& frame) {
    return frame.pressure > 0 ? frame.pressure : 3.0;
}

double ProfileAnalyzer::extractInfuseTime(const ProfileFrame& frame) {
    return frame.seconds > 0 ? frame.seconds : 20.0;
}

double ProfileAnalyzer::extractPourPressure(const ProfileFrame& frame) {
    return frame.pressure > 0 ? frame.pressure : 9.0;
}

double ProfileAnalyzer::extractPourFlow(const ProfileFrame& frame) {
    return frame.flow > 0 ? frame.flow : 2.0;
}

double ProfileAnalyzer::extractFlowLimit(const ProfileFrame& frame) {
    if (frame.pump == "pressure" && frame.maxFlowOrPressure > 0) {
        return frame.maxFlowOrPressure;
    }
    return 0.0;
}

double ProfileAnalyzer::extractPressureLimit(const ProfileFrame& frame) {
    if (frame.pump == "flow" && frame.maxFlowOrPressure > 0) {
        return frame.maxFlowOrPressure;
    }
    return 0.0;
}

