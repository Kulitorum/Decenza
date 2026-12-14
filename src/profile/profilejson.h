#pragma once

#include <QJsonValue>
#include <QString>

// Canonical numeric encoding for profile JSON — the ONE place the format's
// precision policy lives.
//
// THE RULE: a field's decimal count must be >= the resolution its editor exposes.
// ProfileEditorPage uses 0.1 steps for target weight/temperature and 0.01 steps
// for pressures, flows and limiter ranges. Widen a value here before adding a
// finer control in QML, never after.
namespace ProfileJson {

inline constexpr int Temperature = 2;   // editor step 0.1
inline constexpr int Pressure    = 2;   // editor step 0.01
inline constexpr int Flow        = 2;   // editor step 0.01
inline constexpr int Seconds     = 2;   // editor step 1
inline constexpr int Volume      = 1;   // editor step 1, but 1dp to agree with
                                        // ProfileFrame::toTclList(), so an imported
                                        // 22.5 mL does not truncate to 22.
inline constexpr int Weight      = 1;   // editor step 0.1 g
inline constexpr int Limiter     = 2;   // editor step 0.01
inline constexpr int TargetMass  = 1;   // target_weight editor step 0.1; target_volume is
                                        // integer-stepped but shares this (1dp covers both)
inline constexpr int TankTemp    = 1;   // tank target, editor step 1 °C

// Encode a number in the canonical string form used by de1app / the tablet /
// Visualizer / Decaid. Decenza's own readers stay dual-tolerant via toDouble().
inline QString enc(double v, int decimals) {
    // Imported profiles carry values like -5.7e-15 (a de1app cleaning profile),
    // which would format as "-0.00" and reappear on every re-import.
    if (v > -0.5e-9 && v < 0.0) v = 0.0;
    return QString::number(v, 'f', decimals);
}

}  // namespace ProfileJson

// The tolerant reader, profileJsonToDouble(), is declared in profile.h; this
// header owns only the writer policy.
