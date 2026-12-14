#pragma once

#include <QtCore/QtMath>
#include <QtCore/QVector>
#include <QtCore/qnumeric.h>

// SAW expected-drip prediction, shared by the live threshold in WeightProcessor and
// the learning-pool feedback in Settings. A σ drift between them would silently
// desync SAW (#870 narrowed σ from 1.5 → 0.25 ml/s; #873).

namespace SawPrediction {

constexpr double kFlowSimilaritySigma = 0.25;  // ml/s

constexpr double kFlowSimilaritySigmaSq2 =
    2.0 * kFlowSimilaritySigma * kFlowSimilaritySigma;

constexpr double kMinTotalWeight = 0.01;

// grams
constexpr double kMinDripPrediction = 0.5;
constexpr double kMaxDripPrediction = 20.0;

// drips/flows are parallel, index 0 newest. Returns qQNaN() when every entry's flow is
// far from currentFlowRate; callers fall back to their own sensor-lag default.
inline double weightedDripPrediction(const QVector<double>& drips,
                                     const QVector<double>& flows,
                                     double currentFlowRate,
                                     double recencyMax,
                                     double recencyMin)
{
    const qsizetype count = drips.size();
    if (count == 0 || flows.size() != count) {
        return qQNaN();
    }

    const qsizetype denom = qMax(qsizetype{1}, count - 1);
    double weightedDripSum = 0.0;
    double totalWeight = 0.0;

    for (qsizetype i = 0; i < count; ++i) {
        const double recencyWeight =
            recencyMax - i * (recencyMax - recencyMin) / denom;
        const double flowDiff = qAbs(flows[i] - currentFlowRate);
        const double flowWeight =
            qExp(-(flowDiff * flowDiff) / kFlowSimilaritySigmaSq2);
        const double w = recencyWeight * flowWeight;
        weightedDripSum += drips[i] * w;
        totalWeight += w;
    }

    if (totalWeight < kMinTotalWeight) {
        return qQNaN();
    }
    return qBound(kMinDripPrediction,
                  weightedDripSum / totalWeight,
                  kMaxDripPrediction);
}

}  // namespace SawPrediction
