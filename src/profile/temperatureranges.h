#pragma once

// The temperatures the app lets a user set. QML reads them from TemperatureDisplay, and the
// MCP tools declare them as their arguments' minimum and maximum.

// A profile step or a brew override: de1app's step editor range (de1_skin_settings.tcl:216,
// :670). Shipped profiles use most of it, from a 20 °C cold brew to a 105 °C black tea.
namespace BrewTemperature {

inline constexpr double kMinC = 1.0;
inline constexpr double kMaxC = 105.0;
inline bool isInRange(double c) { return c >= kMinC && c <= kMaxC; }

} // namespace BrewTemperature

namespace SteamTemperature {

inline constexpr double kMinC = 120.0;
inline constexpr double kMaxC = 170.0;
inline bool isInRange(double c) { return c >= kMinC && c <= kMaxC; }

} // namespace SteamTemperature

namespace HotWaterTemperature {

inline constexpr double kMinC = 40.0;
inline constexpr double kMaxC = 100.0;
inline bool isInRange(double c) { return c >= kMinC && c <= kMaxC; }

} // namespace HotWaterTemperature
