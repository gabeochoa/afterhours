#pragma once

// Own header: graphics.h-only TUs must link frame stack.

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
}

// Pointer+id detects resize/unload while suspended.
// Identity BeginMode2D preserves camera; shared libraylib lacks rlgl symbols.
struct TextureModeFrame {
  graphics::RenderTextureType *rt;
  std::uint32_t framebuffer_id;
  bool matrix_pushed = false;
};

inline std::vector<TextureModeFrame> &texture_mode_stack() {
  static std::vector<TextureModeFrame> stack;
  return stack;
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt) {
  if (rt.id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  raylib::BeginMode2D(raylib::Camera2D{{0.f, 0.f}, {0.f, 0.f}, 0.f, 1.f});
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

}
