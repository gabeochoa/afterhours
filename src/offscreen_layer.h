#pragma once

// Premultiplied composite; straight alpha squares translucent alpha. No layer graph.

#include "drawing_helpers.h"
#include "logging.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "graphics.h"
#endif

#include <optional>

namespace afterhours {

namespace detail {

// None empty, PSX budget-only: neither drawable.
inline bool render_texture_valid(const graphics::RenderTextureType &rt) {
#if defined(AFTER_HOURS_USE_RAYLIB)
  return rt.id != 0;
#elif defined(AFTER_HOURS_SOKOL)
  return rt.color_view_id != 0;
#else
  (void)rt;
  return false;
#endif
}

// graphics.h errors on none/PSX.
inline void clear_layer_background(Color clear) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::clear_background(clear);
#else
  (void)clear;
  log_error("@notimplemented clear_background (offscreen layer clear)");
#endif
}

}

// Failed begin ends nothing, or outer frame pops.
struct TextureModeScope {
  explicit TextureModeScope(graphics::RenderTextureType &rt)
      : active_(begin_texture_mode(rt)) {}
  ~TextureModeScope() { end(); }
  TextureModeScope(const TextureModeScope &) = delete;
  TextureModeScope &operator=(const TextureModeScope &) = delete;

  void end() {
    if (!active_)
      return;
    active_ = false;
    end_texture_mode();
  }
  [[nodiscard]] bool active() const { return active_; }

private:
  bool active_ = false;
};

struct OffscreenLayer {
  graphics::RenderTextureType rt{};
  bool loaded = false;

  OffscreenLayer() = default;
  OffscreenLayer(int w, int h) { resize(w, h); }
  ~OffscreenLayer() {
    if (active_)
      end();
    unload();
  }
  OffscreenLayer(const OffscreenLayer &) = delete;
  OffscreenLayer &operator=(const OffscreenLayer &) = delete;

  [[nodiscard]] bool active() const { return active_; }

  void resize(int w, int h) {
    if (active_) {
      log_error("OffscreenLayer::resize: layer is begun; end it first");
      return;
    }
    if (w <= 0 || h <= 0) {
      log_error("OffscreenLayer::resize: size must be positive, got {}x{}",
                w, h);
      return;
    }
    unload();
    rt = load_render_texture(w, h);
    loaded = detail::render_texture_valid(rt);
    if (!loaded)
      log_error("OffscreenLayer::resize: load_render_texture({}x{}) failed",
                w, h);
  }

  void unload() {
    if (active_) {
      log_error("OffscreenLayer::unload: layer is begun; end it first");
      return;
    }
    if (loaded)
      unload_render_texture(rt);
    loaded = false;
  }

  // Separate factors accumulate alpha; prior CustomSeparate restored.
  void begin(Color clear = Color{0, 0, 0, 0}) {
    if (active_) {
      log_error("OffscreenLayer::begin: layer is already begun");
      return;
    }
    if (!loaded || !detail::render_texture_valid(rt)) {
      log_error("OffscreenLayer::begin: layer has no loaded render texture");
      return;
    }
    if (!begin_texture_mode(rt))
      return;
    active_ = true;
    detail::clear_layer_background(clear);
    layer_blend_.emplace(blend::Separate{});
  }

  void end() {
    if (!active_) {
      log_error("OffscreenLayer::end: layer is not begun");
      return;
    }
    active_ = false;
    layer_blend_.reset();
    end_texture_mode();
  }

  void composite(float x, float y, Color tint = Color{255, 255, 255, 255}) {
    if (active_) {
      log_error("OffscreenLayer::composite: layer is begun; end it first");
      return;
    }
    if (!loaded || !detail::render_texture_valid(rt)) {
      log_error("OffscreenLayer::composite: layer has no loaded render "
                "texture");
      return;
    }
    blend_scope premultiplied(blend::Mode::AlphaPremultiply);
    draw_render_texture(rt, x, y, tint);
  }

private:
  bool active_ = false;
  std::optional<blend_separate_scope> layer_blend_;
};

}
