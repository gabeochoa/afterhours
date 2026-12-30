#pragma once

#ifdef AFTER_HOURS_USE_RAYLIB

#include <filesystem>

#include "../../graphics_common.h"
#include "../../logging.h"

namespace afterhours::graphics {

/// The offscreen texture both raylib backends draw into.
struct RaylibRenderTarget {
  RenderTextureType render_texture{};
  Config config{};
  bool initialized = false;
  // Logical (design) draw size + supersample factor (render tex = logical*scale).
  int logical_w_ = 0;
  int logical_h_ = 0;
  int render_scale_ = 1;

  // Supersample: keep draws in logical coords via a projection override (not the
  // modelview, so it survives BeginMode2D) rasterizing into the denser texture.
  void begin_frame() {
    // Frame begin idempotent; texture begins nest/count.
    if (detail_lowlevel::active_framebuffer_id() == render_texture.id &&
        render_texture.id != 0)
      return;
    ::afterhours::begin_texture_mode(render_texture);
    if (render_scale_ != 1) {
      raylib::rlDrawRenderBatchActive();
      raylib::rlMatrixMode(RL_PROJECTION);
      raylib::rlLoadIdentity();
      raylib::rlOrtho(0, logical_w_, logical_h_, 0, 0.0, 1.0);
      raylib::rlMatrixMode(RL_MODELVIEW);
      raylib::rlLoadIdentity();
    }
  }

  /// End rendering to the render texture.
  void end_frame() {
    while (!::afterhours::texture_mode_stack().empty())
      ::afterhours::end_texture_mode();
    if (detail_lowlevel::active_framebuffer_id() != 0)
      ::afterhours::end_texture_mode();
  }

  /// Clear the background with the specified color.
  void clear(raylib::Color color) { raylib::ClearBackground(color); }

  /// Capture the current frame and export it to a PNG file.
  /// @param path The filesystem path to save the PNG to.
  /// @return true if the export succeeded, false otherwise.
  bool capture_frame(const std::filesystem::path &path) {
    raylib::Image img = raylib::LoadImageFromTexture(render_texture.texture);
    if (img.data == nullptr) { // readback failed (invalid/unloaded texture)
      log_error("capture_frame: texture readback returned a null image "
                "(invalid/unloaded render texture)");
      return false;
    }
    raylib::ImageFlipVertical(&img);
    bool success = raylib::ExportImage(img, path.string().c_str());
    raylib::UnloadImage(img);
    return success;
  }

  /// Get a reference to the underlying render texture.
  RenderTextureType &get_render_texture() { return render_texture; }

  bool resize_render_target(int logical_w, int logical_h, int scale) {
    if (!initialized || logical_w <= 0 || logical_h <= 0)
      return false;
    const int new_scale = scale <= 0 ? render_scale_ : scale;
    if (logical_w == logical_w_ && logical_h == logical_h_ &&
        new_scale == render_scale_)
      return true;
    RenderTextureType replacement =
        raylib::LoadRenderTexture(logical_w * new_scale, logical_h * new_scale);
    if (replacement.id == 0)
      return false;
    raylib::UnloadRenderTexture(render_texture);
    render_texture = replacement;
    logical_w_ = logical_w;
    logical_h_ = logical_h;
    render_scale_ = new_scale;
    graphics::render_scale() = new_scale;
    return true;
  }
};

} // namespace afterhours::graphics

#endif
