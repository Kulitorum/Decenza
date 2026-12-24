#pragma once

#include <optional>

#include <QString>

#include "ble/de1device.h"
#include "core/settings_brew.h"

// The one place the machine's steam, hot water and group values are put together.
// Callers pass what they decide; the rest comes from Settings. steamSeconds replaces
// the user's steam time for this write only.
inline void sendShotSettings(DE1Device& device, const SettingsBrew& brew,
                             double steamTempC, double groupTempC, const QString& reason,
                             std::optional<int> steamSeconds = std::nullopt)
{
    device.setShotSettings(steamTempC, steamSeconds.value_or(brew.steamTimeout()),
                           brew.waterTemperature(), brew.effectiveHotWaterVolume(),
                           groupTempC, reason);
}
