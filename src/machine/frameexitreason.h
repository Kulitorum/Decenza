#pragma once

#include <QString>

/**
 * Why the frame that just ended exited. ShotAnalysis::detectSkipFirstFrame and
 * analyzeFlowVsGoal's limiter-tail trim read it as ground truth; vocabulary and
 * precedence are specified by openspec/specs/frame-transition-reason.
 *
 * The DE1 evaluates its exit an order of magnitude faster than the ~10 Hz BLE
 * stream, so a fast frame crosses its threshold BETWEEN samples. #1813:
 * `pressure_over 2.10`, transition sample 2.048 bar, previous 1.869 bar, 210 ms
 * apart; the crossing came ~60 ms later, and a correct shot was badged "First
 * step skipped". So the tolerance is the MEASURED per-sample change, never a
 * constant; a genuinely skipped frame has no rise and stays unconfirmed.
 *
 * The gap between the two readings is not measured, so a stalled notification
 * widens the tolerance — deliberately, since more unobserved time makes a
 * crossing more likely. MainController's extrapolation log line prints both.
 */
namespace FrameExit {

struct Inputs {
    // Of the frame that just ENDED.
    bool exitIf = false;
    QString exitType;               // "pressure_over" / "pressure_under" / "flow_over" / "flow_under"
    double exitPressureOver = 0.0;
    double exitPressureUnder = 0.0;
    double exitFlowOver = 0.0;
    double exitFlowUnder = 0.0;
    double configuredSeconds = 0.0;

    // At the transition sample, and (prev*) the sample before it.
    double pressure = 0.0;
    double flow = 0.0;
    double prevPressure = 0.0;
    double prevFlow = 0.0;
    bool prevValid = false;         // false on the first sample of a shot

    double frameElapsedSec = 0.0;
    bool weightExit = false;        // app sent skipToNextFrame() on weight — 100% certain
};

struct Result {
    QString reason;
    // A sensor exit confirmed only by extrapolating one sample forward.
    bool extrapolated = false;
};

// True if `threshold` is reached now or within one more sample's worth of the last change.
inline bool reachedOver(double now, double prev, bool prevValid, double threshold,
                        bool* extrapolated)
{
    if (now >= threshold) return true;
    if (!prevValid) return false;
    const double rise = now - prev;
    if (rise <= 0.0) return false;
    if (now + rise < threshold) return false;
    if (extrapolated) *extrapolated = true;
    return true;
}

inline bool reachedUnder(double now, double prev, bool prevValid, double threshold,
                         bool* extrapolated)
{
    if (now <= threshold) return true;
    if (!prevValid) return false;
    const double fall = prev - now;
    if (fall <= 0.0) return false;
    if (now - fall > threshold) return false;
    if (extrapolated) *extrapolated = true;
    return true;
}

inline Result inferReason(const Inputs& in)
{
    Result r;

    if (in.weightExit) {
        r.reason = QStringLiteral("weight");
        return r;
    }

    if (!in.exitIf) {
        r.reason = QStringLiteral("time");
        return r;
    }

    // The `> 0` guards on the _under arms keep a zeroed/absent sensor reading
    // from confirming an exit it never saw.
    if (in.exitType == QStringLiteral("pressure_over")
        && reachedOver(in.pressure, in.prevPressure, in.prevValid,
                       in.exitPressureOver, &r.extrapolated)) {
        r.reason = QStringLiteral("pressure");
        return r;
    }
    if (in.exitType == QStringLiteral("pressure_under") && in.pressure > 0
        && reachedUnder(in.pressure, in.prevPressure, in.prevValid,
                        in.exitPressureUnder, &r.extrapolated)) {
        r.reason = QStringLiteral("pressure");
        return r;
    }
    if (in.exitType == QStringLiteral("flow_over")
        && reachedOver(in.flow, in.prevFlow, in.prevValid,
                       in.exitFlowOver, &r.extrapolated)) {
        r.reason = QStringLiteral("flow");
        return r;
    }
    if (in.exitType == QStringLiteral("flow_under") && in.flow > 0
        && reachedUnder(in.flow, in.prevFlow, in.prevValid,
                        in.exitFlowUnder, &r.extrapolated)) {
        r.reason = QStringLiteral("flow");
        return r;
    }

    r.extrapolated = false;

    if (in.frameElapsedSec >= in.configuredSeconds * 0.9) {
        r.reason = QStringLiteral("time");
        return r;
    }

    // Usually a real sensor exit whose crossing fell more than a sample away, but a
    // genuinely skipped frame lands here too. Displays and the limiter-tail trim treat it
    // as the sensor exit; the skip-first-frame guard does not trust it.
    r.reason = in.exitType.contains(QStringLiteral("pressure"))
        ? QStringLiteral("pressure_unconfirmed")
        : QStringLiteral("flow_unconfirmed");
    return r;
}

// Printed after a phase label by every shot graph (live, history, web).
inline QString markerSuffix(const QString& reason)
{
    if (reason == QLatin1String("weight")) return QStringLiteral(" [W]");
    if (reason == QLatin1String("pressure") || reason == QLatin1String("pressure_unconfirmed")) return QStringLiteral(" [P]");
    if (reason == QLatin1String("flow") || reason == QLatin1String("flow_unconfirmed")) return QStringLiteral(" [F]");
    if (reason == QLatin1String("time")) return QStringLiteral(" [T]");
    return QString();
}

}  // namespace FrameExit
