#pragma once

#include "developer.h"

namespace afterhours {

// Glass, as a material rather than a post-process an app schedules around
// its own tree. The radius is logical pixels -- the reference this came
// from defaults to 12 and lets a person choose 1 to 40 -- the tint is
// laid over the blurred backdrop, and saturation is the usual glass
// correction: blur alone washes colour out, so a material that cannot put
// any back looks grey however good the kernel is.
struct BackdropBlur {
  float radius = 12.f;
  ColorType tint{255, 255, 255, 0};
  float saturation = 1.f;
};

} // namespace afterhours
