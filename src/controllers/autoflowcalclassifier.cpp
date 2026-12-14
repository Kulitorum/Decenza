#include "core/diagnosticlogging.h"
#include "autoflowcalclassifier.h"

#include <QSet>
#include <QtGlobal>
#include <algorithm>

bool isActiveFlowFrame(const ProfileFrame& frame) {
    return frame.isFlowControl() && frame.flow > kAutoFlowCalMinFlowTarget;
}

double pickClosestFlowTarget(
    const QList<ProfileFrame>& steps,
    const QList<int>& indices,
    double meanMachineFlow) {

    double target = 0.0;
    double bestDist = 1e9;
    for (int idx : indices) {
        if (idx < 0 || idx >= steps.size()) continue;
        const auto& frame = steps[idx];
        if (!isActiveFlowFrame(frame)) continue;
        double dist = qAbs(frame.flow - meanMachineFlow);
        if (dist < bestDist) {
            bestDist = dist;
            target = frame.flow;
        }
    }
    return target;
}

AutoFlowCalClassification classifyAutoFlowCalWindow(
    const QList<ProfileFrame>& steps,
    const QList<FrameTransition>& transitions,
    double windowStart,
    double windowEnd,
    double meanMachineFlow) {

    AutoFlowCalClassification result;

    if (transitions.isEmpty() || steps.isEmpty()) {
        result.fallbackToProfileScan = true;
        return result;
    }

    auto frameAtTime = [&](double t) -> int {
        int frameIndex = -1;
        for (const auto& tr : transitions) {
            if (tr.time <= t) {
                frameIndex = tr.frameNumber;
            } else {
                break;
            }
        }
        return frameIndex;
    };

    QSet<int> framesInWindow;
    int startFrame = frameAtTime(windowStart);
    if (startFrame >= 0) {
        framesInWindow.insert(startFrame);
    }
    for (const auto& tr : transitions) {
        if (tr.time > windowStart && tr.time <= windowEnd && tr.frameNumber >= 0) {
            framesInWindow.insert(tr.frameNumber);
        }
    }

    if (framesInWindow.isEmpty()) {
        result.fallbackToProfileScan = true;
        return result;
    }

    // Sorted, because QSet iterates in hash-bucket order: a tie in the target
    // pick below must resolve deterministically to the lowest frame index.
    QList<int> sortedFrames(framesInWindow.constBegin(), framesInWindow.constEnd());
    std::sort(sortedFrames.begin(), sortedFrames.end());

    result.firstFrameInWindow = sortedFrames.first();
    result.lastFrameInWindow = sortedFrames.last();

    bool anyFlow = false;
    bool anyPressure = false;
    for (int idx : sortedFrames) {
        if (idx < 0 || idx >= steps.size()) {
            // Marker data doesn't match the current profile (e.g. swapped
            // mid-shot): fall back rather than guess.
            result.fallbackToProfileScan = true;
            return result;
        }
        const auto& frame = steps[idx];
        if (isActiveFlowFrame(frame)) {
            anyFlow = true;
        } else {
            anyPressure = true;
        }
    }

    if (anyFlow && anyPressure) {
        result.mixedMode = true;
        return result;
    }

    if (anyFlow) {
        result.isFlowProfile = true;
        // Closest target to the observed mean handles profiles that step
        // between two flow rates.
        result.targetFlow = pickClosestFlowTarget(steps, sortedFrames, meanMachineFlow);
    } else {
        result.isFlowProfile = false;
    }

    return result;
}

AutoFlowCalTargetCheck autoFlowCalWindowTargetCheck(
    double meanMachineFlow,
    double targetFlow,
    double thresholdFraction) {

    AutoFlowCalTargetCheck result;
    if (targetFlow <= 0.0) {
        // Unreachable: the sole caller passes a target picked from a frame
        // that passed isActiveFlowFrame(). Firing means that invariant broke.
        DIAG_WARN(CALIBRATION, "autoflowcalclassifier") << "Auto flow cal: target check called with non-positive target"
                   << targetFlow << "— treating as no deviation";
        return result;
    }
    result.deviation = qAbs(meanMachineFlow - targetFlow) / targetFlow;
    result.missedTarget = meanMachineFlow < targetFlow && result.deviation > thresholdFraction;
    return result;
}

double autoFlowCalIdeal(
    double currentFactor,
    double weightFlow,
    double machineFlow,
    double density) {
    return currentFactor * weightFlow / (machineFlow * density);
}
