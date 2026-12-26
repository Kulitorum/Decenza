#pragma once

#include "profile/profileframe.h"

#include <QList>
#include <QPointF>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <optional>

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

// The limit that ended a recorded step, keyed with its unit ({"pressureOverBar": 3}), or empty
// when the readings do not show which one it was. inferReason has no volume verdict: a step that
// poured its volume limit is recorded as "time" or as an unconfirmed sensor exit.
inline QVariantMap limitReached(const ProfileFrame& step, const QString& reason,
                                double startSec, double endSec,
                                const QVector<QPointF>& pressure, const QVector<QPointF>& flow)
{
    if (reason == QLatin1String("weight"))
        return step.exitWeight > 0 ? QVariantMap{{QStringLiteral("weightG"), step.exitWeight}}
                                   : QVariantMap{};

    QString key;
    double threshold = 0.0;
    const bool over = step.exitType.endsWith(QLatin1String("_over"));
    const bool onPressure = step.exitType.startsWith(QLatin1String("pressure"));
    if (step.exitType == QLatin1String("pressure_over")) {
        key = QStringLiteral("pressureOverBar");
        threshold = step.exitPressureOver;
    } else if (step.exitType == QLatin1String("pressure_under")) {
        key = QStringLiteral("pressureUnderBar");
        threshold = step.exitPressureUnder;
    } else if (step.exitType == QLatin1String("flow_over")) {
        key = QStringLiteral("flowOverMlPerSec");
        threshold = step.exitFlowOver;
    } else if (step.exitType == QLatin1String("flow_under")) {
        key = QStringLiteral("flowUnderMlPerSec");
        threshold = step.exitFlowUnder;
    }
    const QVariantMap sensorLimit = key.isEmpty() ? QVariantMap{} : QVariantMap{{key, threshold}};

    if (reason == QLatin1String("pressure") || reason == QLatin1String("flow")) return sensorLimit;

    // Step times are read off ~0.25 s samples, so a step can look that much short of its time.
    if (reason == QLatin1String("time") && endSec - startSec >= step.seconds * 0.95 - 0.25)
        return {{QStringLiteral("durationSec"), step.seconds}};

    if (step.volume > 0) {
        double pouredMl = 0.0;
        for (qsizetype i = 0; i + 1 < flow.size() && flow[i].x() < endSec; ++i)
            if (flow[i].x() >= startSec) pouredMl += flow[i].y() * (flow[i + 1].x() - flow[i].x());
        // Steps that ended on volume integrate to 94-99% of the limit from the recorded flow.
        if (pouredMl >= step.volume * 0.9) return {{QStringLiteral("volumeMl"), step.volume}};
    }

    // The machine evaluates its exits faster than it reports, so the crossing can first show in
    // the samples just after the step.
    if (reason.endsWith(QLatin1String("_unconfirmed"))) {
        int after = 0;
        for (const QPointF& sample : onPressure ? pressure : flow) {
            if (sample.x() < endSec) continue;
            if (over ? sample.y() >= threshold : sample.y() <= threshold) return sensorLimit;
            if (++after == 3) break;
        }
    }
    return {};
}

// How a shot ended, for its last step.
struct ShotStop {
    QString stoppedBy;  // as ShotRecord::stoppedBy
    double targetWeightG = 0.0;
    double targetVolumeMl = 0.0;
    double endSec = 0.0;
};

// What ended the last step: whatever stopped the shot, or else the step's own limit.
inline QVariantMap lastStepEnd(const ProfileFrame& step, bool finalStep, double startSec, const ShotStop& stop,
                               const QVector<QPointF>& pressure, const QVector<QPointF>& flow)
{
    if (stop.stoppedBy == QLatin1String("weight") && stop.targetWeightG > 0)
        return {{QStringLiteral("weightG"), stop.targetWeightG}};
    if (stop.stoppedBy == QLatin1String("volume") && stop.targetVolumeMl > 0)
        return {{QStringLiteral("volumeMl"), stop.targetVolumeMl}};

    const QVariantMap stopped{{QStringLiteral("stopped"), true}};
    if (stop.stoppedBy == QLatin1String("manual")) return stopped;

    const QVariantMap limit = limitReached(step, QStringLiteral("time"), startSec, stop.endSec, pressure, flow);
    // "profileEnd" also covers a stop at the machine. Unknown when the profile's final step has a
    // sensor exit, which may have ended it.
    if (limit.isEmpty() && !(finalStep && step.exitIf) && stop.stoppedBy == QLatin1String("profileEnd"))
        return stopped;
    return limit;
}

// Sets every marker's endedBy, for a saved shot's markers and the live graph's alike. Without a
// `stop` the shot is still running, so its last step has not ended.
template <typename Marker>
void markStepEndings(QList<Marker>& markers, const QList<ProfileFrame>& steps, const std::optional<ShotStop>& stop,
                     const QVector<QPointF>& pressure, const QVector<QPointF>& flow)
{
    for (qsizetype i = 0; i < markers.size(); ++i) {
        Marker& marker = markers[i];
        if (marker.frameNumber < 0 || marker.frameNumber >= steps.size()) continue;
        const ProfileFrame& step = steps[marker.frameNumber];
        // The "End" marker some shots carry has no frame.
        const bool last = i + 1 == markers.size() || markers[i + 1].frameNumber < 0;
        if (!last)
            marker.endedBy = limitReached(step, markers[i + 1].transitionReason, marker.time, markers[i + 1].time,
                                          pressure, flow);
        else
            marker.endedBy = stop ? lastStepEnd(step, marker.frameNumber + 1 == steps.size(), marker.time, *stop,
                                                pressure, flow)
                                  : QVariantMap{};
    }
}

}  // namespace FrameExit
