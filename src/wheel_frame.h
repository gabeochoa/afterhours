#pragma once

// One frame's wheel, and what is left of it. Below the input plugin and the
// test injector because both have to reach it: input:: fills it from the
// backend and hands out claims, and the injector clears it when it clears
// the wheel it injected, or a script's next notch would be answered with
// the last one's remainder.

#include <cstdint>

#include "plugins/wheel_delta.h"
#include "rect.h"

namespace afterhours::wheel {

struct Frame {
  std::uint64_t frame = 0;
  bool started = false;
  Vector2Type remaining{};
  WheelDeltaKind kind = WheelDeltaKind::Notched;
};

inline Frame &frame() {
  static Frame f;
  return f;
}
inline void reset() { frame() = {}; }

} // namespace afterhours::wheel
