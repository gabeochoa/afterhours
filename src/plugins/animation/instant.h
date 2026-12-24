#pragma once

namespace afterhours {
namespace motion {

inline bool &instant_flag() {
  static bool v = false;
  return v;
}
inline void set_instant(bool on) { instant_flag() = on; }
inline bool is_instant() { return instant_flag(); }

// Reduced motion is not instant: transforms land, opacity and colour keep
// a short fade (ui_motion substitutes ~150ms), essential tracks run. The
// track itself only knows land-or-not; which properties fade is ui_motion's
// call, made with Track::reduced_fade().
inline bool &reduced_flag() {
  static bool v = false;
  return v;
}
inline void set_reduced(bool on) { reduced_flag() = on; }
inline bool is_reduced() { return reduced_flag(); }

} // namespace motion
} // namespace afterhours
