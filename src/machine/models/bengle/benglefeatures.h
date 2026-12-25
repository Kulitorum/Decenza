#pragma once

#include "machine/models/featureinterfaces.h"

// The Bengle's features that the machine reports on, each in its own file.
namespace Bengle {
const CupWarmerFeature& cupWarmer();
const LightsFeature& lights();
const WakeScheduleFeature& wakeSchedule();
const ScaleCalibrationFeature& scaleCalibration();
const PistonPurgeFeature& pistonPurge();
}
