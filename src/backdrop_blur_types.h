#pragma once

#include "developer.h"

namespace afterhours {

// Radius is logical pixels; tint goes over the blur, saturation corrects it.
struct BackdropBlur {
  float radius = 12.f;
  ColorType tint{255, 255, 255, 0};
  float saturation = 1.f;
};

} // namespace afterhours
