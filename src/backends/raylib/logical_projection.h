#pragma once

#ifdef AFTER_HOURS_USE_RAYLIB

#include "../../graphics_common.h"

namespace afterhours::graphics {

// Draw in logical coordinates into a denser target. A projection override,
// not the modelview, so an app camera composes with it instead of
// replacing the supersample.
inline void apply_logical_projection(int width, int height) {
  raylib::rlDrawRenderBatchActive();
  raylib::rlMatrixMode(RL_PROJECTION);
  raylib::rlLoadIdentity();
  raylib::rlOrtho(0, width, height, 0, 0.0, 1.0);
  raylib::rlMatrixMode(RL_MODELVIEW);
  raylib::rlLoadIdentity();
}

} // namespace afterhours::graphics

#endif
