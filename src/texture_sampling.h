#pragma once

// What a texture's sampler is being asked for, in terms every backend can
// answer.
//
// The filter constants themselves stay backend-shaped, because raylib's are
// its own enum and callers pass them through. What lives here is the policy
// around them -- how much anisotropy a request earns, and which filters can
// carry it at all -- since four backends each deciding that separately is how
// they end up disagreeing about the same call.

#include <algorithm>
#include <cmath>

namespace afterhours::sampling {

// Sokol requires 1..16 and raylib offers 4/8/16, so 16 is the ceiling both
// can honour. Neither backend exposes the device's own limit to us:
// sg_limits has no anisotropy field, and raylib keeps its GL maximum inside
// rlgl. Both clamp again underneath, so asking for more than the hardware
// has costs nothing beyond honesty about what we requested.
inline constexpr int kMaxAnisotropy = 16;

// 1 means off, which is also what a request that isn't a usable number gets.
inline int clamp_anisotropy(int requested) {
  return std::clamp(requested, 1, kMaxAnisotropy);
}

// Anisotropy samples a footprint stretched along one axis, which needs mip
// levels to sample between and linear filtering to sample them with. Sokol
// enforces exactly that -- max_anisotropy > 1 requires min, mag and mipmap
// all linear -- so a point or nearest-mip sampler carrying 8x isn't a
// degraded sampler, it's an invalid one.
//
// That's why the two settings can't be independent, and why we settle it in
// one direction: asking for anisotropy promotes the filter to trilinear,
// since you asked for a quality the current filter can't express, while
// asking for point or bilinear afterwards turns anisotropy off, since you
// just asked for the thing it can't coexist with. Neither call silently
// discards the other without the state saying so, which is what
// texture_anisotropy() is for.
inline constexpr int kFilterPoint = 0;
inline constexpr int kFilterBilinear = 1;
inline constexpr int kFilterTrilinear = 2;

struct State {
  int filter = kFilterBilinear;
  int anisotropy = 1;

  [[nodiscard]] bool operator==(const State &) const = default;
};

// A filter outside the three we name is raylib's own vocabulary reaching us
// -- TEXTURE_FILTER_ANISOTROPIC_4X and friends are 3, 4 and 5 there. Those
// name a filter and an anisotropy in one number, so they resolve into ours
// instead of being clamped into something the caller didn't ask for.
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

// Setting a filter keeps anisotropy only where the new filter can carry it,
// unless the filter itself named one.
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
