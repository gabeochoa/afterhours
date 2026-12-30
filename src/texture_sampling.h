#pragma once

// Anisotropy needs trilinear; point/bilinear turns it off.
#include <algorithm>

namespace afterhours::sampling {

inline constexpr int MAX_ANISOTROPY = 16; // device limit isn't exposed

inline int clamp_anisotropy(int requested) {
  return std::clamp(requested, 1, MAX_ANISOTROPY);
}

inline constexpr int FILTER_POINT = 0;
inline constexpr int FILTER_BILINEAR = 1;
inline constexpr int FILTER_TRILINEAR = 2;

struct State {
  int filter = FILTER_BILINEAR;
  int anisotropy = 1;

  [[nodiscard]] bool operator==(const State &) const = default;
};

inline State from_filter(int filter) {
  switch (filter) {
  case 3: // raylib TEXTURE_FILTER_ANISOTROPIC_4X
    return {FILTER_TRILINEAR, 4};
  case 4: // raylib TEXTURE_FILTER_ANISOTROPIC_8X
    return {FILTER_TRILINEAR, 8};
  case 5: // raylib TEXTURE_FILTER_ANISOTROPIC_16X
    return {FILTER_TRILINEAR, 16};
  case FILTER_POINT:
    return {FILTER_POINT, 1};
  case FILTER_TRILINEAR:
    return {FILTER_TRILINEAR, 1};
  default:
    return {FILTER_BILINEAR, 1};
  }
}

inline State with_filter(State current, int filter) {
  const State named = from_filter(filter);
  if (named.anisotropy > 1 || named.filter != FILTER_TRILINEAR)
    return named;
  return {FILTER_TRILINEAR, current.anisotropy};
}

inline State with_anisotropy(State current, int anisotropy) {
  const int wanted = clamp_anisotropy(anisotropy);
  if (wanted == 1)
    return {current.filter, 1};
  return {FILTER_TRILINEAR, wanted};
}

} // namespace afterhours::sampling
