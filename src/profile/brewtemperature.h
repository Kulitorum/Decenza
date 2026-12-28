#pragma once

// The temperatures a profile step or a brew override may be set to, everywhere: de1app's
// step editor range (de1_skin_settings.tcl:216, :670). Shipped profiles use most of it,
// from a 20 °C cold brew to a 105 °C black tea. QML reads it from TemperatureDisplay.
namespace BrewTemperature {

inline constexpr double kMinC = 1.0;
inline constexpr double kMaxC = 105.0;
inline bool isInRange(double c) { return c >= kMinC && c <= kMaxC; }

} // namespace BrewTemperature
