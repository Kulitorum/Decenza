#pragma once

#include <QPointF>
#include <QVector>

// Pure-math helpers for puck-integrity signals, shared by ShotDataModel
// (per-sample) and offline tools (tools/shot_eval, batch).
//
// Conductance and its derivative follow Visualizer.coffee conventions (see
// app/models/shot_chart/additional_charts.rb) so Decenza's curves line up
// with visualizer.coffee uploads. resistance() and darcyResistanceSample()
// are Decenza/de1app-native formulas (DSx2 plain resistance and the Darcy
// P/F² form respectively) with no Visualizer.coffee counterpart to match.
namespace Conductance {

// Darcy conductance C = F² / P; the clamp matches the Visualizer convention.
inline double sample(double pressureBar, double flowMlS)
{
    if (flowMlS <= 0.05 || pressureBar <= 0.05) return 0.0;
    const double c = (flowMlS * flowMlS) / pressureBar;
    return c < 19.0 ? c : 19.0;
}

// DSx2 puck resistance. Pressure is not gated, matching the live per-sample
// path this mirrors.
inline double resistance(double pressureBar, double flowMlS)
{
    if (flowMlS <= 0.05) return 0.0;
    const double r = pressureBar / flowMlS;
    return r < 15.0 ? r : 15.0;
}

inline double darcyResistanceSample(double pressureBar, double flowMlS)
{
    if (flowMlS <= 0.05 || pressureBar <= 0.05) return 0.0;
    const double r = pressureBar / (flowMlS * flowMlS);
    return r < 19.0 ? r : 19.0;
}

// Samples are paired by index, so the two series must share a time axis (true
// for both ShotDataModel and visualizer payloads). Output is the shorter length.
QVector<QPointF> fromPressureFlow(const QVector<QPointF>& pressure,
                                   const QVector<QPointF>& flow);

// dC/dt: centered-difference derivative scaled × 10, then 9-point Gaussian smoothing, then clamped to [-5, 19]
// (Visualizer convention). Returns empty if the input is too short.
//
// This is the single most diagnostic puck-integrity signal — it exposes
// transient channeling events invisible in pressure/flow/resistance alone.
QVector<QPointF> derivative(const QVector<QPointF>& conductance);

} // namespace Conductance
