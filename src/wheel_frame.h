#pragma once

#include <cstdint>

#include "plugins/wheel_delta.h"
#include "developer.h"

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
