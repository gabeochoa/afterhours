#pragma once

// Nested render-texture modes for the raylib backend. Kept in its own
// header (included by backend.h and drawing_helpers.h) because the frame
// backends route begin_frame/end_frame through this stack, and TUs that
// include only graphics.h must still link.

#include "../../graphics_common.h"
#include "../../logging.h"
#include <cstdint>
#include <optional>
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
// binding a dead framebuffer. Each frame also saves the modelview it
// replaced. BeginMode2D and BeginTextureMode both load identity outright
// in raylib 5.5, so a nested clip, shadow map, or capture would otherwise
// lose the world camera, UI matrix, rotation, or detour around it. The
// hooks come from drawing_helpers.h because some targets link a shared
// libraylib without rlgl symbols; those keep the old identity-camera path.
struct TextureModeFrame {
  graphics::RenderTextureType *rt;
  std::uint32_t framebuffer_id;
  bool matrix_pushed = false;
  // A supersampled frame draws in logical coordinates through a
  // projection override. BeginTextureMode replaces that projection with
  // the resumed target's physical size, so the size has to travel with
  // the frame or everything after a nested target draws at half size.
  int logical_width = 0;
  int logical_height = 0;
  std::optional<MatrixType> modelview = std::nullopt;
  std::vector<MatrixType> transforms = {};
};

// Installed by the frame backend, which is the party that may call rlgl:
// this header is also linked by targets whose shared libraylib does not
// export those symbols.
inline void (*&logical_projection_hook())(int, int) {
  static void (*hook)(int, int) = nullptr;
  return hook;
}

// Installed by drawing_helpers.h, for the same reason. Neither
// BeginMode2D nor BeginTextureMode flushes raylib's batch in the version
// vendored here, so without this the drawing still sitting in the batch
// when a target is begun is painted into that target instead of the one
// it was drawn for -- a backdrop erased by the clip that was meant to
// preserve it, and a scratch target cleared over the frame it was about
// to sample.
inline void (*&batch_flush_hook())() {
  static void (*hook)() = nullptr;
  return hook;
}
inline void flush_batch() {
  if (batch_flush_hook())
    batch_flush_hook()();
}
inline MatrixType (*&modelview_get_hook())() {
  static MatrixType (*hook)() = nullptr;
  return hook;
}
inline void (*&modelview_set_hook())(MatrixType) {
  static void (*hook)(MatrixType) = nullptr;
  return hook;
}
inline MatrixType (*&modelview_compose_hook())(MatrixType, MatrixType) {
  static MatrixType (*hook)(MatrixType, MatrixType) = nullptr;
  return hook;
}
// rlgl applies its transform matrix on the CPU, separately from the
// modelview. A target begun inside a UI matrix would otherwise inherit
// that matrix for every immediate vertex it draws.
inline std::vector<MatrixType> (*&transform_suspend_hook())() {
  static std::vector<MatrixType> (*hook)() = nullptr;
  return hook;
}
inline void (*&transform_restore_hook())(std::vector<MatrixType>) {
  static void (*hook)(std::vector<MatrixType>) = nullptr;
  return hook;
}

inline std::vector<TextureModeFrame> &texture_mode_stack() {
  static std::vector<TextureModeFrame> stack;
  return stack;
}

inline void push_modelview() {
  raylib::BeginMode2D(raylib::Camera2D{{0.f, 0.f}, {0.f, 0.f}, 0.f, 1.f});
}

inline void note_active_texture_logical_size(int width, int height,
                                             void (*apply)(int, int)) {
  logical_projection_hook() = apply;
  if (!texture_mode_stack().empty()) {
    texture_mode_stack().back().logical_width = width;
    texture_mode_stack().back().logical_height = height;
  }
  if (apply)
    apply(width, height);
}

inline bool begin_texture_mode(graphics::RenderTextureType &rt) {
  if (rt.id == 0) {
    log_error("begin_texture_mode: render texture is not loaded");
    return false;
  }
  flush_batch();
  TextureModeFrame frame{&rt, rt.id, true};
  if (modelview_get_hook() && modelview_set_hook()) {
    frame.modelview = modelview_get_hook()();
    if (transform_suspend_hook())
      frame.transforms = transform_suspend_hook()();
  } else
    push_modelview();
  texture_mode_stack().push_back(frame);
  detail_lowlevel::active_framebuffer_id() = rt.id;
  raylib::BeginTextureMode(rt);
  return true;
}

inline void end_texture_mode() {
  flush_batch();
  auto &stack = texture_mode_stack();
  if (stack.empty()) {
    detail_lowlevel::active_framebuffer_id() = 0;
    raylib::EndTextureMode();
    return;
  }
  int matrix_pops = stack.back().matrix_pushed ? 1 : 0;
  std::optional<MatrixType> modelview = stack.back().modelview;
  std::vector<MatrixType> transforms = stack.back().transforms;
  stack.pop_back();
  const auto restore_modelview = [&] {
    if (modelview && modelview_set_hook()) {
      modelview_set_hook()(*modelview);
      if (transform_restore_hook())
        transform_restore_hook()(transforms);
    } else
      for (int i = 0; i < matrix_pops; ++i)
        raylib::EndMode2D();
  };
  while (!stack.empty()) {
    TextureModeFrame &frame = stack.back();
    if (frame.rt && frame.rt->id != 0 &&
        frame.rt->id == frame.framebuffer_id) {
      detail_lowlevel::active_framebuffer_id() = frame.rt->id;
      raylib::BeginTextureMode(*frame.rt);
      restore_modelview();
      if (frame.logical_width > 0 && logical_projection_hook())
        logical_projection_hook()(frame.logical_width, frame.logical_height);
      return;
    }
    // Resized or unloaded while suspended: drop the frame (and its saved
    // matrix) rather than resuming into a dead framebuffer.
    log_error("end_texture_mode: resumed render texture was resized or "
              "unloaded while suspended; dropping it");
    if (frame.matrix_pushed)
      ++matrix_pops;
    modelview = frame.modelview;
    transforms = frame.transforms;
    stack.pop_back();
  }
  detail_lowlevel::active_framebuffer_id() = 0;
  raylib::EndTextureMode();
  restore_modelview();
}

} // namespace afterhours
