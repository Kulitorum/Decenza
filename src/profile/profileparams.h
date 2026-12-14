#pragma once

#include <QString>
#include <QStringList>
#include <QJsonObject>
#include <QVariantMap>

enum class EditorType {
    DFlow,      // D-Flow (Damian Brakel)
    AFlow,      // A-Flow (Janek)
    Pressure,   // settings_2a
    Flow        // settings_2b
};

inline QString editorTypeToString(EditorType type) {
    switch (type) {
    case EditorType::DFlow:    return QStringLiteral("dflow");
    case EditorType::AFlow:    return QStringLiteral("aflow");
    case EditorType::Pressure: return QStringLiteral("pressure");
    case EditorType::Flow:     return QStringLiteral("flow");
    }
    return QStringLiteral("dflow");
}

inline EditorType editorTypeFromString(const QString& str) {
    if (str == QLatin1String("aflow"))    return EditorType::AFlow;
    if (str == QLatin1String("pressure")) return EditorType::Pressure;
    if (str == QLatin1String("flow"))     return EditorType::Flow;
    return EditorType::DFlow;
}

// The parameter editors' fields; ProfileGenerator turns them into frames.
struct ProfileParams {
    // === Core Parameters ===
    double targetWeight = 36.0;         // grams
    double targetVolume = 0.0;          // mL, 0 = disabled

    // No `dose` here: the Dose sliders on DFlowEditorPage and SimpleProfileEditorPage
    // read and write Profile's recommended_dose / has_recommended_dose pair
    // (ProfileManager::setCurrentProfileRecommendedDose), the same field the advanced
    // editor, dialing_get_context, the AI advisor and the MCP `dose` parameter use.

    // ADDING A FIELD HERE? Decide whether it affects frame GENERATION and update
    // frameAffectingFieldsEqual() in profileparams.cpp to match. That hand-written
    // comparison decides whether a save regenerates frames at all; miss a field and
    // an edit to it silently does nothing.

    // === Fill Phase ===
    // Fill pressure, flow and duration are NOT here, deliberately. Neither plugin
    // exposes them: A-Flow's update_* writes only the fill frame's temperature,
    // D-Flow additionally DERIVES its pressure and pressure-over exit from the
    // soak pressure. Writing them would rewrite fields the plugins preserve
    // (finding AF-6); they survive a regenerate via
    // Profile::restoreFieldsThePluginNeverWrites.
    double fillTemperature = 88.0;      // Celsius

    // === Infuse Phase (Preinfusion/Soak) ===
    // No infuseEnabled toggle: the plugins express "no soak" as infuseTime 0,
    // and a second way to say the same thing is a second thing to keep in sync.
    double infusePressure = 3.0;        // bar
    double infuseTime = 20.0;           // seconds
    double infuseWeight = 4.0;          // grams, 0 = disabled
    double infuseVolume = 100.0;        // mL

    // === Pour Phase (Extraction) ===
    double pourTemperature = 93.0;      // Celsius
    double pourPressure = 9.0;          // bar; a cap (max_flow_or_pressure), pour is flow-driven
    double pourFlow = 2.0;              // mL/s
    double rampTime = 5.0;              // seconds

    // === A-Flow Specific ===
    bool rampDownEnabled = false;       // Split the ramp into up + decline
    bool flowExtractionUp = true;       // Flow ramps up during extraction (smooth vs fast)
    bool secondFillEnabled = false;     // Activates the 2nd Fill + Pause frames

    // === Simple Profile Parameters (pressure/flow editors) ===
    double preinfusionTime = 20.0;        // seconds
    double preinfusionFlowRate = 8.0;     // mL/s
    double preinfusionStopPressure = 4.0; // bar
    double holdTime = 10.0;               // seconds
    double espressoPressure = 8.4;        // bar, pressure profiles
    double holdFlow = 2.2;                // mL/s, flow profiles
    double simpleDeclineTime = 30.0;      // seconds, 0 = disabled
    double pressureEnd = 6.0;             // bar
    double flowEnd = 1.8;                 // mL/s
    double limiterValue = 3.5;            // Flow limiter for pressure / Pressure limiter for flow
    double limiterRange = 1.0;            // Limiter P/I range

    // === Per-Step Temperatures (pressure/flow editors) ===
    // Celsius. Always used; the profile temp at the top only sets all four at once.
    double tempStart = 90.0;
    double tempPreinfuse = 90.0;
    double tempHold = 90.0;
    double tempDecline = 90.0;

    // === Editor Type ===
    EditorType editorType = EditorType::DFlow;

    // === BLE Header ===
    int preinfuseFrameCount = -1;  // -1 = use countPreinfuseFrames()

    // de1app-matching defaults. Call after setting editorType, before clamp().
    void applyEditorDefaults();

    // === Comparison ===
    // Excludes targetWeight and targetVolume: as in de1app, changing weight
    // doesn't recompute frames.
    //
    // WHAT IT IS COMPARED AGAINST differs by editor type — see
    // ProfileManager::uploadProfileFromParams. For D-Flow/A-Flow the baseline is
    // ProfileAnalyzer::extractProfileParams(profile), i.e. the frames, because no
    // recipe block is stored and profile.profileParams() is default-constructed.
    // ADVANCED profiles share that path but must keep profile.profileParams():
    // frame-derived params would never equal the advanced editor's defaults, and
    // the permanent "changed" verdict silently skips applying target weight/volume.
    bool frameAffectingFieldsEqual(const ProfileParams& other) const;

    // === Validation ===
    QStringList validate() const;

    void clamp();

    // === Serialization ===
    QJsonObject toJson() const;
    static ProfileParams fromJson(const QJsonObject& json);

    // === QML Integration ===
    QVariantMap toVariantMap() const;
    static ProfileParams fromVariantMap(const QVariantMap& map);

};
