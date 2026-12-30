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
  int logical_w = 0; // 0: texture pixels
  int logical_h = 0;
};

namespace detail_lowlevel {
// BeginTextureMode projects in texture pixels; a supersampled canvas
// draws in logical ones, and resuming it must say so again or everything
// after a nested layer lands quarter-sized.
inline void apply_logical_projection(int logical_w, int logical_h) {
  if (logical_w <= 0 || logical_h <= 0)
    return;
  raylib::rlDrawRenderBatchActive();
  raylib::rlMatrixMode(RL_PROJECTION);
  raylib::rlLoadIdentity();
  raylib::rlOrtho(0, logical_w, logical_h, 0, 0.0, 1.0);
  raylib::rlMatrixMode(RL_MODELVIEW);
  raylib::rlLoadIdentity();
}
} // namespace detail_lowlevel

inline std::vector<TextureModeFrame> &texture_mode_stack() {
  static std::vector<TextureModeFrame> stack;
  return stack;
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt, int logical_w,
                               int logical_h) {
  if (rt.id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  raylib::BeginMode2D(raylib::Camera2D{{0.f, 0.f}, {0.f, 0.f}, 0.f, 1.f});
  texture_mode_stack().push_back(
      TextureModeFrame{&rt, rt.id, true, logical_w, logical_h});
  detail_lowlevel::active_framebuffer_id() = rt.id;
  raylib::BeginTextureMode(rt);
  if (logical_w != rt.texture.width || logical_h != rt.texture.height)
    detail_lowlevel::apply_logical_projection(logical_w, logical_h);
  return true;
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt) {
  return begin_texture_mode(rt, 0, 0);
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
      if (frame.logical_w != frame.rt->texture.width ||
          frame.logical_h != frame.rt->texture.height)
        detail_lowlevel::apply_logical_projection(frame.logical_w,
                                                   frame.logical_h);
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
