#pragma once

#include <QString>
#include <QStringList>
#include <QSet>
#include <QJsonObject>

/**
 * DE1 BLE Frame Wire Format (8 bytes):
 *   FrameToWrite (1), Flag (1), SetVal (U8P4, 1), Temp (U8P1, 1),
 *   FrameLen (F8_1_7, 1), TriggerVal (U8P4, 1), MaxVol (U10P0, 2)
 *
 * Extension Frame (for limiters, +32 to frame number):
 *   FrameToWrite (1), MaxFlowOrPressure (U8P4, 1), Range (U8P4, 1), [padding]
 */
struct ProfileFrame {
    // ADDING A FIELD HERE? Decide its fate in
    // Profile::restoreFieldsThePluginNeverWrites() (profile.cpp) as well.
    //
    // That function keeps, for D-Flow/A-Flow, every frame field the plugin's
    // update_* proc never assigns at the author's value. It works from a
    // hand-maintained list, so a field added here and not there is silently never
    // restored (findings DF-1, DF-2, DF-5, AF-6). The compiler will not warn;
    // nonStockPreFillSecondFillAndPauseSurviveARegenerate and
    // restoredFieldPartitionIsPinned (tst_profileeditorparity) will fail.

    // The name a generated Pressure profile's forced-rise frame(s) carry
    // (ProfileGenerator::generatePressureFrames, Profile's own settings_2a generator) and
    // what Profile::countPreinfuseFramesWithForcedRise() matches against to exclude them
    // from Stop-at-Volume's pour count.
    //
    // de1app renamed this frame when it started attaching the flow limiter to it
    // (skialpine/de1app@fdd091f3). Both names are live — older profiles carry the
    // legacy one — so identify a forced-rise frame with isForcedRiseName(), never by
    // comparing to one constant.
    static inline const QString kForcedRiseName = QStringLiteral("forced rise");
    static inline const QString kForcedRiseWithoutLimitName = QStringLiteral("forced rise without limit");

    static bool isForcedRiseName(const QString& name) {
        return name == kForcedRiseName || name == kForcedRiseWithoutLimitName;
    }

    // === Basic Frame Properties ===
    QString name;
    double temperature = 93.0;      // Celsius, 0-127.5
    QString sensor = "coffee";      // "coffee" (basket) or "water" (mix temp)
    QString pump = "pressure";      // "pressure" or "flow"
    QString transition = "fast";    // "fast" (instant) or "smooth" (interpolate)
    double pressure = 9.0;          // bar, 0-15.9375
    double flow = 2.0;              // mL/s, 0-15.9375
    double seconds = 30.0;          // max ~127s
    double volume = 0.0;            // mL, 0 = no limit

    // === Exit Conditions (DoCompare flag) ===
    bool exitIf = false;
    QString exitType;               // "pressure_over", "pressure_under", "flow_over", "flow_under", "weight"
    double exitPressureOver = 0.0;  // bar
    double exitPressureUnder = 0.0; // bar
    double exitFlowOver = 0.0;      // mL/s
    double exitFlowUnder = 0.0;     // mL/s
    double exitWeight = 0.0;        // grams - requires scale

    // === User Notification ===
    QString popup;                  // e.g. "Swirl now*", "$weight"

    // === Limiter (Extension Frame) ===
    // When in pressure mode, limits max flow; when in flow mode, limits max pressure
    double maxFlowOrPressure = 0.0;      // 0 = IgnoreLimit flag set
    double maxFlowOrPressureRange = 0.6; // P/I control range

    // === Direct Setpoint Control Fields ===
    bool moving = false;            // If true, interpolate from previous setpoint
    double previousPressure = 0.0;  // Starting pressure for interpolation
    double previousFlow = 0.0;      // Starting flow for interpolation
    double previousTemperature = 0.0; // Starting temp for interpolation

    // Reads both our format and de1app's
    QJsonObject toJson() const;
    static ProfileFrame fromJson(const QJsonObject& json);

    // Step keys we understand. Anything else in a step is a hard import failure
    // (see unknownJsonKeys), NOT a key we quietly carry along.
    //
    // Unlike the top-level passthrough: an unmodelled top-level key is usually an
    // app's own metadata block (our `recipe` is one to Decaid) and does not touch
    // the shot. A STEP key is what the machine executes — a new exit condition or
    // pump mode round-tripped verbatim would still be ignored while brewing, and
    // pour a different shot than the file describes. So we refuse the profile and
    // name the key.
    //
    // At the time of writing, the 93 shipped built-ins, the 93-file pre-change
    // golden corpus and 96 Decaid profiles use exactly 13 distinct step keys, all
    // listed here.
    static const QSet<QString>& knownJsonKeys();

    // Sorted.
    static QStringList unknownJsonKeys(const QJsonObject& json);

    // The Tcl frame vocabulary — exactly what fromTclList reads, which is NOT
    // the same set as knownJsonKeys() (see the definition).
    static const QSet<QString>& knownTclKeys();

    // Sorted.
    static QStringList unknownTclKeys(const QString& tclList);

    // As "key=raw", sorted. Makes the profile invalid, as an unknown key
    // does, because toDouble() yields 0.0 on failure and 0
    // is legal for all of these — so a garbled value is otherwise undetectable.
    static QStringList malformedTclValues(const QString& tclList);

    // de1app Tcl list format: {key value key value ...}
    static ProfileFrame fromTclList(const QString& tclList);
    QString toTclList() const;

    uint8_t computeFlags() const;

    // Pressure or flow, by pump mode
    double getSetVal() const;
    double getTriggerVal() const;

    bool isFlowControl() const { return pump == "flow"; }
};
