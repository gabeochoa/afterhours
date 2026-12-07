#pragma once

// Nested render-texture modes for the raylib backend. Kept in its own
// header (included by backend.h and drawing_helpers.h) because the frame
// backends route begin_frame/end_frame through this stack, and TUs that
// include only graphics.h must still link.

#include "../../graphics_common.h"
#include "../../logging.h"
#include <cstdint>
#include <vector>

namespace afterhours {

namespace detail_lowlevel {
inline std::uint32_t &active_framebuffer_id() {
  static std::uint32_t id = 0;
  return id;
}
} // namespace detail_lowlevel

// Stack of active targets so texture modes can nest: raylib's own
// EndTextureMode always returns to the screen, losing the outer target.
// A frame holds a pointer to the caller's render texture plus the
// framebuffer id activated for it, so a target resized or unloaded while an
// inner mode was active is detected (and dropped) on resume instead of
// binding a dead framebuffer. The modelview is pushed at every begin and
// popped when that frame ends: BeginTextureMode loads identity, which would
// otherwise drop a Camera2D transform the resumed target was drawing under.
// The push/pop goes through BeginMode2D/EndMode2D with an identity camera
// rather than rlgl's rlPushMatrix: some test targets link the shared
// libraylib, which does not export the rlgl symbols.
struct TextureModeFrame {
  graphics::RenderTextureType *rt;
  std::uint32_t framebuffer_id;
  bool matrix_pushed = false;
};

inline std::vector<TextureModeFrame> &texture_mode_stack() {
  static std::vector<TextureModeFrame> stack;
  return stack;
}

inline void push_modelview() {
  raylib::BeginMode2D(raylib::Camera2D{{0.f, 0.f}, {0.f, 0.f}, 0.f, 1.f});
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt) {
  if (rt.id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  push_modelview();
  texture_mode_stack().push_back(TextureModeFrame{&rt, rt.id, true});
  detail_lowlevel::active_framebuffer_id() = rt.id;
  raylib::BeginTextureMode(rt);
  return true;
}

inline void end_texture_mode() {
  auto &stack = texture_mode_stack();
  if (stack.empty()) {
    detail_lowlevel::active_framebuffer_id() = 0;
    raylib::EndTextureMode();
    return;
  }
  int matrix_pops = stack.back().matrix_pushed ? 1 : 0;
  stack.pop_back();
  while (!stack.empty()) {
    TextureModeFrame &frame = stack.back();
    if (frame.rt && frame.rt->id != 0 &&
        frame.rt->id == frame.framebuffer_id) {
      detail_lowlevel::active_framebuffer_id() = frame.rt->id;
      raylib::BeginTextureMode(*frame.rt);
      for (int i = 0; i < matrix_pops; ++i)
        raylib::EndMode2D();
      return;
    }
    // Resized or unloaded while suspended: drop the frame (and its saved
    // matrix) rather than resuming into a dead framebuffer.
    log_error("end_texture_mode: resumed render texture was resized or "
              "unloaded while suspended; dropping it");
    if (frame.matrix_pushed)
      ++matrix_pops;
    stack.pop_back();
  }
  detail_lowlevel::active_framebuffer_id() = 0;
  raylib::EndTextureMode();
  for (int i = 0; i < matrix_pops; ++i)
    raylib::EndMode2D();
}

} // namespace afterhours
