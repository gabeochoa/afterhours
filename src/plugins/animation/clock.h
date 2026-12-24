#pragma once

// Motion clock only, no track store.

#include <algorithm>

namespace afterhours {
namespace motion {

inline bool &paused_flag() {
  static bool v = false;
  return v;
}
inline float &time_scale_ref() {
  static float v = 1.f;
  return v;
}
inline void pause(bool on) { paused_flag() = on; }
inline bool is_paused() { return paused_flag(); }
inline void set_time_scale(float scale) {
  time_scale_ref() = std::max(scale, 0.f);
}
inline float time_scale() { return time_scale_ref(); }
inline float scaled_dt(float dt) {
  return is_paused() ? 0.f : dt * time_scale();
}

} // namespace motion
} // namespace afterhours
