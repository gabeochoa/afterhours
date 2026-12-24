#pragma once

// Display units: one place where metres become what the HUD, a tooltip and
// an e2e assertion all print. Games with a Metric/Imperial toggle kept a
// copy of the conversion in each of those, and the copies rounded
// differently, so a test could disagree with the screen it was checking.
//
// The game owns where the setting lives; this owns the enum, the arithmetic
// and the strings. Distances are metres in, speeds metres per second in,
// always: a caller that has already converted cannot use these by accident
// without the name looking wrong.

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours::units {

enum struct UnitSystem { Metric, Imperial };

inline constexpr double metres_per_foot = 0.3048; // exact, by definition
inline constexpr double feet_per_mile = 5280.0;

inline std::string_view name(UnitSystem system) {
  return system == UnitSystem::Imperial ? "imperial" : "metric";
}

// For a settings file. Unknown text is no value, not a silent metric: the
// caller decides whether a typo keeps the current setting or the default.
inline std::optional<UnitSystem> from_name(std::string_view text) {
  if (text == "metric") return UnitSystem::Metric;
  if (text == "imperial") return UnitSystem::Imperial;
  return std::nullopt;
}

namespace detail {
inline int clamp_decimals(int decimals) { return std::clamp(decimals, 0, 6); }
inline double rounded(double value, int decimals) {
  const double scale = std::pow(10.0, decimals);
  return std::round(value * scale) / scale;
}
inline std::string show(double value, int decimals, std::string_view unit) {
  // -0.04 m at no decimals is "0 m", not "-0 m".
  if (rounded(value, decimals) == 0.0) value = 0.0;
  return std::format("{:.{}f} {}", value, decimals, unit);
}
} // namespace detail

// `decimals` below zero means automatic: one decimal under ten of the shown
// unit, none above. The unit is chosen after rounding, so 999.6 m is
// "1.0 km" and never "1000 m", and the same at the foot/mile boundary.
// A non-finite distance prints "-", because "nan m" in a HUD is a bug
// report about the wrong thing.
inline std::string format_distance(double metres, UnitSystem system,
                                   int decimals = -1) {
  if (!std::isfinite(metres)) return "-";
  struct Step { double in_metres; std::string_view unit; };
  const Step small = system == UnitSystem::Metric
      ? Step{1.0, "m"}
      : Step{metres_per_foot, "ft"};
  const Step large = system == UnitSystem::Metric
      ? Step{1000.0, "km"}
      : Step{metres_per_foot * feet_per_mile, "mi"};
  const double boundary = large.in_metres / small.in_metres;
  double value = metres / small.in_metres;
  int places = decimals < 0 ? (std::abs(value) < 10.0 ? 1 : 0)
                            : detail::clamp_decimals(decimals);
  if (std::abs(detail::rounded(value, places)) < boundary)
    return detail::show(value, places, small.unit);
  value = metres / large.in_metres;
  places = decimals < 0 ? (std::abs(value) < 10.0 ? 1 : 0)
                        : detail::clamp_decimals(decimals);
  return detail::show(value, places, large.unit);
}

// Kilometres or miles per hour. A game that wants metres per second on a
// debug line already has the number; this is the player-facing one.
inline std::string format_speed(double metres_per_second, UnitSystem system,
                                int decimals = -1) {
  if (!std::isfinite(metres_per_second)) return "-";
  const bool imperial = system == UnitSystem::Imperial;
  const double value =
      metres_per_second * 3.6 /
      (imperial ? metres_per_foot * feet_per_mile / 1000.0 : 1.0);
  const int places = decimals < 0 ? (std::abs(value) < 10.0 ? 1 : 0)
                                  : detail::clamp_decimals(decimals);
  return detail::show(value, places, imperial ? "mph" : "km/h");
}

} // namespace afterhours::units
