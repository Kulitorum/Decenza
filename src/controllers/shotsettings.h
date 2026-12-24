#pragma once

#include <optional>

#include <QString>

#include "ble/de1device.h"
#include "core/settings_brew.h"
#include "core/steamcalculations.h"

// Whether the machine ends the steam at the user's milk temperature.
inline bool steamEndsAtMilkTemperature(const DE1Device& device, const SettingsBrew& brew)
{
    return device.canStopAtMilkTemperature() && brew.milkTargetC() > 0;
}

// Time is only the limit while the temperature ends the steam: a pitcher's own time
// could end it before the milk is hot.
inline int steamTimeLimit(const DE1Device& device, const SettingsBrew& brew)
{
    return steamEndsAtMilkTemperature(device, brew) ? SteamCalculations::MaximumSteamSeconds
                                                    : brew.steamTimeout();
}

// The one place the machine's steam, hot water and group values are put together.
// Callers pass what they decide; the rest comes from Settings. steamSeconds replaces
// the steam time for this write only.
inline void sendShotSettings(DE1Device& device, const SettingsBrew& brew,
                             double steamTempC, double groupTempC, const QString& reason,
                             std::optional<int> steamSeconds = std::nullopt)
{
    device.setMilkTemperatureTarget(steamEndsAtMilkTemperature(device, brew)
                                        ? brew.milkTargetC() : 0.0);
    device.setShotSettings(steamTempC, steamSeconds.value_or(steamTimeLimit(device, brew)),
                           brew.waterTemperature(), brew.effectiveHotWaterVolume(),
                           groupTempC, reason);
}
