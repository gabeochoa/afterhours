#pragma once

// Shared filter/anisotropy policy. Anisotropy above 1 needs trilinear, so
// requesting it promotes; point/bilinear turns it off.
#include <algorithm>

namespace afterhours::sampling {

inline constexpr int kMaxAnisotropy = 16; // device limit isn't exposed

inline int clamp_anisotropy(int requested) {
  return std::clamp(requested, 1, kMaxAnisotropy);
}

inline constexpr int kFilterPoint = 0;
inline constexpr int kFilterBilinear = 1;
inline constexpr int kFilterTrilinear = 2;

struct State {
  int filter = kFilterBilinear;
  int anisotropy = 1;

  [[nodiscard]] bool operator==(const State &) const = default;
};

inline State from_filter(int filter) {
  switch (filter) {
  case 3: // raylib TEXTURE_FILTER_ANISOTROPIC_4X
    return {kFilterTrilinear, 4};
  case 4: // raylib TEXTURE_FILTER_ANISOTROPIC_8X
    return {kFilterTrilinear, 8};
  case 5: // raylib TEXTURE_FILTER_ANISOTROPIC_16X
    return {kFilterTrilinear, 16};
  case kFilterPoint:
    return {kFilterPoint, 1};
  case kFilterTrilinear:
    return {kFilterTrilinear, 1};
  default:
    return {kFilterBilinear, 1};
  }
}

inline State with_filter(State current, int filter) {
  const State named = from_filter(filter);
  if (named.anisotropy > 1 || named.filter != kFilterTrilinear)
    return named;
  return {kFilterTrilinear, current.anisotropy};
}

inline State with_anisotropy(State current, int anisotropy) {
  const int wanted = clamp_anisotropy(anisotropy);
  if (wanted == 1)
    return {current.filter, 1};
  return {kFilterTrilinear, wanted};
}

} // namespace afterhours::sampling
