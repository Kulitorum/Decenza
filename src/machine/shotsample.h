#pragma once

#include <optional>

#include <QtGlobal>

struct ShotSample {
    qint64 timestamp = 0;
    double timer = 0.0;
    double groupPressure = 0.0;
    double groupFlow = 0.0;
    double mixTemp = 0.0;
    double headTemp = 0.0;
    // Two adjacent °C setpoints; a swap decodes to plausible values either way.
    // setTempGoal is SetHeadTemp (basket target); setMixTempGoal is SetMixTemp,
    // water entering the group, which typically runs above the basket target
    // to offset group heat loss.
    double setTempGoal = 0.0;
    double setMixTempGoal = 0.0;
    double setFlowGoal = 0.0;
    double setPressureGoal = 0.0;
    int frameNumber = 0;
    double steamTemp = 0.0;
    // From a machine with its own scale: g after its tare, and g/s as it measures it.
    std::optional<double> weight;
    std::optional<double> weightFlow;
    // °C. Empty without a milk probe, on any machine.
    std::optional<double> milkTemperature;
};
