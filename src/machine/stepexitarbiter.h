#pragma once

#include <QHash>
#include <QString>
#include <QVector>

// A frame's firmware-owned exit condition, as the DE1 itself evaluates it.
struct FrameExitCondition {
    enum class Kind { None, PressureOver, PressureUnder, FlowOver, FlowUnder };
    Kind kind = Kind::None;
    double value = 0.0;

    bool isPressure() const {
        return kind == Kind::PressureOver || kind == Kind::PressureUnder;
    }
    bool isOver() const {
        return kind == Kind::PressureOver || kind == Kind::FlowOver;
    }
    // A non-actionable frame (e.g. pressure_over 0) is treated as weight-only.
    bool isActionable() const { return kind != Kind::None && value > 0.0; }

    // {None, 0} when exitIf is false or exitType is unrecognized.
    static FrameExitCondition fromExitFields(bool exitIf, const QString& exitType,
                                             double pressureOver, double pressureUnder,
                                             double flowOver, double flowUnder);
};

// On a frame with both a tablet weight exit and a firmware exit, decides whether to send
// the blind, relative SkipToNext now or defer to the firmware. If the firmware exits
// during the BLE round trip, the late skip advances a second frame and truncates short
// profiles. See docs/CLAUDE_MD/PROFILE_EDITORS.md. Owned per-shot by WeightProcessor.
class StepExitArbiter {
public:
    enum class Verdict {
        Fire,
        Defer,  // firmware exit may fire on its own
    };

    // Firing on the 3rd sample spans 2 intervals: ~200–400 ms worst case on the ~5–10 Hz
    // scale tick. Must be ≥ 3 so the not-trending branch (≥ 2 readings) is reachable
    // before the cap. Revisit if the check moves to the DE1 tick.
    static constexpr int kMaxDeferralSamples = 3;

    // Fraction of the threshold, with an absolute floor for low thresholds. Calibrated
    // to DE1 sensor noise.
    static constexpr double kPressureProximityFraction = 0.20;
    static constexpr double kFlowProximityFraction = 0.25;
    static constexpr double kPressureProximityMinimum = 0.3;  // bar
    static constexpr double kFlowProximityMinimum = 0.2;      // ml/s

    StepExitArbiter() = default;

    // Only once the weight threshold is met on a mixed frame.
    Verdict evaluate(int profileFrame, const FrameExitCondition& exit,
                     double currentPressure, double currentFlow);

    // Drops state for passed frames; the firmware never revisits them.
    void onFrameAdvanced(int newFrame);

    // Call at shot start.
    void reset();

private:
    struct DeferralState {
        QVector<double> readings;

        void record(double sensorValue) { readings.append(sensorValue); }
        qsizetype count() const { return readings.size(); }
        // One reversal means not trending; a first sample counts as trending.
        bool isTrending(bool exitIsOver) const;
    };

    QHash<int, DeferralState> m_deferrals;
};
