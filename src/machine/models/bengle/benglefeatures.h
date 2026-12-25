#pragma once

#include "machine/models/featureinterfaces.h"

// The Bengle's features that the machine reports on, each in its own file.
namespace Bengle {
inline std::optional<bool> flag(std::optional<uint32_t> value)
{
    return value ? std::optional(*value != 0) : std::nullopt;
}
inline std::optional<int> number(std::optional<uint32_t> value)
{
    return value ? std::optional(static_cast<int>(*value)) : std::nullopt;
}

const CupWarmerFeature& cupWarmer();
const LightsFeature& lights();
const WakeScheduleFeature& wakeSchedule();
const ScaleCalibrationFeature& scaleCalibration();
const PistonPurgeFeature& pistonPurge();
}
