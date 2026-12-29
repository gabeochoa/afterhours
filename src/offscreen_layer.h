#pragma once

// Offscreen layers: draw into a render texture, then composite it back.
//
// A layer owns one render texture. Drawing between begin()/end() goes to
// that texture instead of the current target; begin()/end() pairs nest, so
// a layer can itself contain another layer. composite() draws the finished
// layer with premultiplied-alpha blending, which is what translucent
// content in a cleared texture needs: straight-alpha compositing squares
// the alpha of translucent pixels and darkens their edges.
//
// General layer graphs (ordering, caching, invalidation) are deliberately
// not modelled here; a layer is one texture the caller composites by hand.

#include "drawing_helpers.h"
#include "logging.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "graphics.h"
#endif

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace afterhours {

namespace detail {

// Whether rt names a live render target on this backend. The none backend's
// RenderTextureType is empty and its load_render_texture is @notimplemented,
// so it never validates; PSX render textures are budget reservations with no
// drawable target, so they do not validate either.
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

// graphics::clear_background exists only on the raylib/sokol graphics API;
// graphics.h #errors on the none/PSX backends, so the clear is guarded the
// same way instead of including it unconditionally.
inline void clear_layer_background(Color clear) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::clear_background(clear);
#else
  (void)clear;
  log_error("@notimplemented clear_background (offscreen layer clear)");
#endif
}

inline std::pair<int, int>
render_texture_size(const graphics::RenderTextureType &rt) {
#if defined(AFTER_HOURS_USE_RAYLIB)
  return {rt.texture.width, rt.texture.height};
#elif defined(AFTER_HOURS_SOKOL)
  return {rt.width, rt.height};
#else
  (void)rt;
  return {0, 0};
#endif
}

} // namespace detail

// RAII texture-mode scope; the non-owning half of OffscreenLayer, for
// caller-owned render textures. A scope whose begin failed (unloaded
// target, @notimplemented backend) ends nothing: ending anyway would pop
// the caller's outer texture frame.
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

  // Clears to transparent and draws with separate blend factors
  // (blend::Separate{}: RGB src-over, alpha ONE / ONE_MINUS_SRC_ALPHA), so
  // translucent content accumulates alpha instead of squaring it. The
  // separate scope restores the prior blend on end(), including a prior
  // CustomSeparate setting.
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
    // And actually clear it. Sokol's clear_background is a blended quad
    // the size of the screen: a transparent one changes no pixel, and a
    // target larger than the screen keeps its edges. A reused layer --
    // which a per-frame clip target is -- would composite last frame's
    // card under this frame's.
    {
      blend::Separate replace;
      replace.src_rgb = blend::Factor::One;
      replace.dst_rgb = blend::Factor::Zero;
      replace.src_alpha = blend::Factor::One;
      replace.dst_alpha = blend::Factor::Zero;
      blend_separate_scope writing(replace);
      const auto [w, h] = detail::render_texture_size(rt);
      draw_rectangle(
          RectangleType{0, 0, static_cast<float>(w), static_cast<float>(h)},
          clear);
    }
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

namespace detail {

// Render targets pooled by exact size. A resize drag walks through sizes, so
// the pool keeps the recent ones and lets the rest go rather than holding
// every size the window has ever been. Targets in use are never handed out
// again, which is what lets a chain hold its whole set at once.
struct PooledTarget {
  OffscreenLayer layer;
  int width = 0;
  int height = 0;
  bool in_use = false;
};

struct RenderTargetPool {
  RenderTargetPool(std::size_t capacity_in, bool bilinear_in = false)
      : capacity(capacity_in), bilinear(bilinear_in) {}

  PooledTarget *acquire(int width, int height) {
    refresh();
    width = std::max(1, width);
    height = std::max(1, height);
    for (auto &target : targets)
      if (!target->in_use && target->width == width &&
          target->height == height) {
        target->in_use = true;
        return target.get();
      }
    while (targets.size() >= capacity) {
      const auto stale = std::find_if(targets.begin(), targets.end(),
                                      [](const auto &t) { return !t->in_use; });
      if (stale == targets.end())
        break;
      targets.erase(stale);
    }
    auto target = std::make_unique<PooledTarget>();
    target->width = width;
    target->height = height;
    target->layer.resize(width, height);
    if (!target->layer.loaded)
      return nullptr;
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    if (bilinear)
      graphics::set_render_texture_filter(target->layer.rt,
                                          graphics::TEXTURE_FILTER_BILINEAR);
#endif
    target->in_use = true;
    targets.push_back(std::move(target));
    return targets.back().get();
  }

  std::size_t size() {
    refresh();
    return targets.size();
  }

  // Drop the pooled targets now, while the context that owns them is still
  // up. Shutdown without this is safe, but the handles are then only
  // forgotten, which is a worse habit to teach an app that reinitialises.
  void clear() {
    refresh();
    std::erase_if(targets, [](const auto &t) { return !t->in_use; });
  }

private:
  void refresh() {
    if (epoch == graphics::context_epoch())
      return;
    // The context that owned these died at shutdown. Forget the handles
    // rather than asking a new context to delete another one's textures.
    for (auto &target : targets)
      target->layer.loaded = false;
    targets.clear();
    epoch = graphics::context_epoch();
  }

  std::size_t capacity;
  bool bilinear = false;
  std::vector<std::unique_ptr<PooledTarget>> targets;
  std::uint64_t epoch = graphics::context_epoch();
};

} // namespace detail

} // namespace afterhours
