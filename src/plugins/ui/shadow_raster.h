#pragma once

// A Gaussian box shadow, rasterised once and drawn as one quad.
//
// The layered shadow is three to eight flat rectangles whose number is a
// total spread, so a design token cannot be passed through it: blur 11 asked
// for five rectangles reaching 5.5px past the card, and blur 70 still got
// eight layers, so the falloff arrived in bands. The library already had a
// real Gaussian for text. This is that blur over a rounded-rect mask.
//
// Colour and offset are not in the cache key, so a hover colour and a moving
// card are hits. The cache is render-thread only, like the text cache: a
// mutex would not make a GPU upload safe on the wrong thread anyway.
//
// The recording backends have no GPU and do not pretend: they get one
// recorded call with the destination the quad would have painted.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include "../../capture.h"
#include "../../drawing_helpers.h"
#include "text_effects.h"

namespace afterhours::ui::shadow_raster {

struct MaskSpec {
  float width = 0.f, height = 0.f; // the widget, logical pixels
  float corner_radius = 0.f;        // logical pixels, before spread
  unsigned corners = 0;             // 3 top-left, 2 top-right, 1 BL, 0 BR
  float sigma = 0.f;
  float spread = 0.f; // per side, may be negative
  float scale = 0.f;  // texture px per logical px; 0 picks one
  // Four radii and a curve, when the widget named them; the fields
  // above stay the cache's legacy spelling.
  std::optional<CornerShape> corner_shape;
};

struct Mask {
  std::vector<unsigned char> alpha;
  int width = 0, height = 0, pad = 0;
  float scale = 1.f;
  RectangleType relative_dest{}; // from the widget's top-left, offset excluded
};

namespace detail {
struct Geometry {
  int source_w = 0, source_h = 0, pad = 0;
  float scale = 1.f;
  float shape_w = 0.f, shape_h = 0.f;
  RectangleType dest{};
};

inline float device_scale() {
  float scale = static_cast<float>(std::max(1, graphics::render_scale()));
#ifdef AFTER_HOURS_USE_RAYLIB
  scale = std::max(scale, font_display_scale());
#elif defined(AFTER_HOURS_SOKOL)
  // Sokol headless reports DPI 1 even when its target is supersampled, which
  // is why render_scale is in the max rather than replaced by this.
  scale = std::max(scale, graphics::metal_detail::dpi_scale());
#endif
  return std::max(1.f, scale);
}

// A blur has no detail above its own sigma, so it does not need the display's
// resolution: a Retina card at sigma 5.5 lands near two-thirds logical size
// and a blur-70 hover plate becomes very small, both of which bilinear
// filtering handles. Full size rather than nine-sliced, until profiling says
// resize rebuilds or memory hurt.
inline float texture_scale(const MaskSpec &spec) {
  if (spec.scale > 0.f)
    return spec.scale;
  const float device = device_scale();
  const int factor =
      std::clamp(static_cast<int>(spec.sigma * device / 3.f), 1, 8);
  float scale = device / static_cast<float>(factor);
  const float w = spec.width + 2.f * (std::max(0.f, spec.spread) + 3.f * spec.sigma);
  const float h = spec.height + 2.f * (std::max(0.f, spec.spread) + 3.f * spec.sigma);
  while (scale > 0.02f &&
         (w * scale > 8192.f || h * scale > 8192.f ||
          w * scale * h * scale > 4'000'000.f))
    scale *= 0.5f;
  return scale;
}

inline std::optional<Geometry> geometry(const MaskSpec &spec) {
  Geometry g;
  g.shape_w = spec.width + 2.f * spec.spread;
  g.shape_h = spec.height + 2.f * spec.spread;
  if (!(g.shape_w > 0.f) || !(g.shape_h > 0.f))
    return std::nullopt; // spread ate the card; there is no shadow
  g.scale = texture_scale(spec);
  g.source_w = std::max(1, static_cast<int>(std::ceil(g.shape_w * g.scale)));
  g.source_h = std::max(1, static_cast<int>(std::ceil(g.shape_h * g.scale)));
  // Blur support only. Spread changes the shape and its corners, so folding
  // it into the pad would blur the wrong rect.
  g.pad = static_cast<int>(std::ceil(3.f * spec.sigma * g.scale)) + 1;
  g.dest = {-spec.spread - g.pad / g.scale, -spec.spread - g.pad / g.scale,
            (g.source_w + 2 * g.pad) / g.scale,
            (g.source_h + 2 * g.pad) / g.scale};
  return g;
}
} // namespace detail

// The mask alone, on every backend, so the profile can be judged against an
// error function rather than a screenshot.
inline std::optional<Mask> rasterise_mask(const MaskSpec &spec) {
  const auto g = detail::geometry(spec);
  if (!g)
    return std::nullopt;
  std::vector<unsigned char> source(
      static_cast<size_t>(g->source_w) * g->source_h, 0);
  const float shorter = std::min(g->shape_w, g->shape_h);
  const auto radius = [&](int bit) {
    // A sharp corner stays sharp, positive spread included.
    return (spec.corners & (1u << bit))
               ? std::clamp(std::max(0.f, spec.corner_radius + spec.spread),
                            0.f, shorter * .5f)
               : 0.f;
  };
  float tl = radius(3), tr = radius(2), bl = radius(1), br = radius(0);
  std::vector<Vector2Type> outline;
  if (spec.corner_shape) {
    // Spread moves each named radius with its corner, and a sharp
    // corner stays sharp, exactly as the single-radius mask does.
    const CornerRadii radii = clamp_corner_radii(
        RectangleType{0.f, 0.f, g->shape_w, g->shape_h},
        spec.corner_shape->radii.offset(spec.spread));
    tl = radii.tl; tr = radii.tr; bl = radii.bl; br = radii.br;
    if (spec.corner_shape->curve == CornerCurve::Continuous)
      outline = rounded_rect::perimeter(
          RectangleType{0.f, 0.f, g->shape_w, g->shape_h},
          CornerShape{radii, spec.corner_shape->curve}, 16);
  }
  for (int y = 0; y < g->source_h; ++y) {
    for (int x = 0; x < g->source_w; ++x) {
      const float px = (x + .5f) / g->scale;
      const float py = (y + .5f) / g->scale;
      const float r = px > g->shape_w * .5f
                          ? (py > g->shape_h * .5f ? br : tr)
                          : (py > g->shape_h * .5f ? bl : tl);
      const float qx = std::abs(px - g->shape_w * .5f) - (g->shape_w * .5f - r);
      const float qy = std::abs(py - g->shape_h * .5f) - (g->shape_h * .5f - r);
      float distance =
          std::hypot(std::max(qx, 0.f), std::max(qy, 0.f)) +
          std::min(std::max(qx, qy), 0.f) - r;
      if (!outline.empty()) {
        // Signed distance to the same outline the fill walked. Only a
        // continuous corner needs it; circular radii keep the exact
        // quadrant maths above, and the cache pays this once.
        float nearest = 1e30f;
        bool inside = false;
        for (size_t i = 0, j = outline.size() - 1; i < outline.size();
             j = i++) {
          const Vector2Type a = outline[j], b = outline[i];
          const float ex = b.x - a.x, ey = b.y - a.y;
          const float len2 = ex * ex + ey * ey;
          const float t =
              len2 > 0.f
                  ? std::clamp(((px - a.x) * ex + (py - a.y) * ey) / len2,
                               0.f, 1.f)
                  : 0.f;
          const float dx = px - (a.x + ex * t), dy = py - (a.y + ey * t);
          nearest = std::min(nearest, dx * dx + dy * dy);
          if ((b.y > py) != (a.y > py) &&
              px < (a.x - b.x) * (py - b.y) / (a.y - b.y) + b.x)
            inside = !inside;
        }
        distance = (inside ? -1.f : 1.f) * std::sqrt(nearest);
      }
      // One texel of coverage, which the blur makes irrelevant at any sigma
      // worth blurring and keeps a small one from aliasing.
      const float coverage =
          std::clamp(.5f - distance * g->scale, 0.f, 1.f);
      source[static_cast<size_t>(y) * g->source_w + x] =
          static_cast<unsigned char>(std::lround(coverage * 255.f));
    }
  }
  Mask mask;
  mask.alpha = text_effect::blur_alpha(source, g->source_w, g->source_h,
                                       spec.sigma * g->scale, g->pad);
  if (mask.alpha.empty())
    return std::nullopt;
  mask.width = g->source_w + 2 * g->pad;
  mask.height = g->source_h + 2 * g->pad;
  mask.pad = g->pad;
  mask.scale = g->scale;
  mask.relative_dest = g->dest;
  return mask;
}

struct Raster {
  TextureType texture{};
  bool has_texture = false;
  RectangleType relative_dest{};
};

struct CacheStats {
  size_t entries = 0, bytes = 0, hits = 0, misses = 0;
};

namespace detail {
struct Key {
  int width, height, radius, sigma, spread, scale;
  unsigned corners;
  int tl, tr, br, bl, curve;
  bool operator==(const Key &) const = default;
};
struct Entry {
  Key key;
  Raster raster;
  size_t bytes = 0;
};
inline std::deque<std::unique_ptr<Entry>> &cache() {
  static std::deque<std::unique_ptr<Entry>> entries;
  return entries;
}
inline std::vector<TextureType> &retired() {
  static std::vector<TextureType> textures;
  return textures;
}
inline CacheStats &counters() {
  static CacheStats stats;
  return stats;
}
inline std::uint64_t &epoch() {
  static std::uint64_t value = graphics::context_epoch();
  return value;
}
inline bool gpu() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  return texture_is_usable();
#else
  return false;
#endif
}
inline bool valid(const TextureType &texture) {
#ifdef AFTER_HOURS_USE_RAYLIB
  return texture.id != 0;
#elif defined(AFTER_HOURS_SOKOL)
  return texture.img_id != 0;
#else
  (void)texture;
  return false;
#endif
}
} // namespace detail

inline CacheStats cache_stats() {
  CacheStats out = detail::counters();
  out.entries = detail::cache().size();
  out.bytes = 0;
  for (const auto &e : detail::cache())
    out.bytes += e->bytes;
  return out;
}

// Trimming and releasing happen here and nowhere else. A shadow texture is
// chosen during collection and queued in a command, so releasing one during
// collection -- or at the start of execution, where the text cache does it --
// could free a quad that is still queued.
inline void begin_frame() {
  if (detail::epoch() != graphics::context_epoch()) {
    // The old context is gone and the same numeric id may belong to
    // something else in the new one, so these are dropped, not unloaded.
    detail::epoch() = graphics::context_epoch();
    detail::cache().clear();
    detail::retired().clear();
    return;
  }
  auto &entries = detail::cache();
  size_t bytes = cache_stats().bytes;
  while (entries.size() > 1 &&
         (entries.size() > 64 || bytes > 32 * 1024 * 1024)) {
    bytes -= entries.front()->bytes;
    if (entries.front()->raster.has_texture)
      detail::retired().push_back(entries.front()->raster.texture);
    entries.pop_front();
  }
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  for (TextureType &texture : detail::retired())
    unload_texture(texture);
#endif
  detail::retired().clear();
}

inline void clear_cache() {
  for (auto &e : detail::cache())
    if (e->raster.has_texture)
      detail::retired().push_back(e->raster.texture);
  detail::cache().clear();
  begin_frame();
  detail::counters() = {};
}

// Nothing when there is no shadow to draw, or when a live GPU refused the
// upload -- the caller falls back to layers rather than losing the card edge.
inline std::optional<Raster> raster_for(MaskSpec spec) {
  // Quantized so jitter in a layout does not rebuild a texture a frame.
  const auto snap = [](float v, float step) {
    return std::round(v / step) * step;
  };
  spec.width = snap(spec.width, .25f);
  spec.height = snap(spec.height, .25f);
  spec.corner_radius = snap(spec.corner_radius, 1.f / 16.f);
  if (spec.corner_shape) {
    auto &radii = spec.corner_shape->radii;
    radii = {snap(radii.tl, 1.f / 16.f), snap(radii.tr, 1.f / 16.f),
             snap(radii.br, 1.f / 16.f), snap(radii.bl, 1.f / 16.f)};
  }
  spec.sigma = snap(spec.sigma, 1.f / 16.f);
  spec.spread = snap(spec.spread, 1.f / 16.f);
  const auto g = detail::geometry(spec);
  if (!g)
    return std::nullopt;
  if (!detail::gpu())
    return Raster{{}, false, g->dest};

  const detail::Key key{static_cast<int>(std::lround(spec.width * 16)),
                        static_cast<int>(std::lround(spec.height * 16)),
                        static_cast<int>(std::lround(spec.corner_radius * 16)),
                        static_cast<int>(std::lround(spec.sigma * 16)),
                        static_cast<int>(std::lround(spec.spread * 16)),
                        static_cast<int>(std::lround(g->scale * 1000)),
                        spec.corners,
                        spec.corner_shape
                            ? static_cast<int>(
                                  std::lround(spec.corner_shape->radii.tl * 16))
                            : -1,
                        spec.corner_shape
                            ? static_cast<int>(
                                  std::lround(spec.corner_shape->radii.tr * 16))
                            : -1,
                        spec.corner_shape
                            ? static_cast<int>(
                                  std::lround(spec.corner_shape->radii.br * 16))
                            : -1,
                        spec.corner_shape
                            ? static_cast<int>(
                                  std::lround(spec.corner_shape->radii.bl * 16))
                            : -1,
                        spec.corner_shape
                            ? static_cast<int>(spec.corner_shape->curve)
                            : -1};
  auto &entries = detail::cache();
  for (size_t i = 0; i < entries.size(); ++i) {
    if (!(entries[i]->key == key))
      continue;
    auto found = std::move(entries[i]);
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
    entries.push_back(std::move(found));
    detail::counters().hits++;
    return entries.back()->raster;
  }
  detail::counters().misses++;
  spec.scale = g->scale;
  const auto mask = rasterise_mask(spec);
  if (!mask)
    return std::nullopt;
  // White with straight alpha: tinting works for any colour and there is no
  // dark fringe from filtering or from sokol's box-filtered mips.
  std::vector<unsigned char> rgba(mask->alpha.size() * 4, 255);
  for (size_t i = 0; i < mask->alpha.size(); ++i)
    rgba[i * 4 + 3] = mask->alpha[i];
  auto entry = std::make_unique<detail::Entry>();
  entry->key = key;
  entry->bytes = rgba.size();
  entry->raster.relative_dest = mask->relative_dest;
#if defined(AFTER_HOURS_USE_RAYLIB)
  // Registers the bilinear filter, so a later explicit bilinear draw does not
  // look like a filter change and flush the batch.
  entry->raster.texture =
      load_texture_from_rgba(rgba.data(), mask->width, mask->height,
                             TEXTURE_FILTER_BILINEAR);
#elif defined(AFTER_HOURS_SOKOL)
  entry->raster.texture = metal_texture_detail::load_texture_from_pixels(
      rgba.data(), mask->width, mask->height, TEXTURE_FILTER_BILINEAR);
  entry->bytes += entry->bytes / 3; // the mip chain
#endif
  if (!detail::valid(entry->raster.texture))
    return std::nullopt;
  entry->raster.has_texture = true;
  entries.push_back(std::move(entry));
  return entries.back()->raster;
}

inline void record(RectangleType dest, Color tint) {
  capture::record("shadow_gaussian", dest, tint);
#ifdef AFTER_HOURS_USE_PSX
  psx::budget::add_primitives(1);
#endif
}

inline void draw(const Raster &raster, RectangleType dest, Color tint) {
  record(dest, tint);
  if (!raster.has_texture)
    return;
  const RectangleType src{0.f, 0.f,
                          static_cast<float>(raster.texture.width),
                          static_cast<float>(raster.texture.height)};
#if defined(AFTER_HOURS_USE_RAYLIB)
  draw_texture_pro(raster.texture, src, dest, Vector2Type{0.f, 0.f}, 0.f,
                   tint, -1);
#elif defined(AFTER_HOURS_SOKOL)
  draw_texture_pro(raster.texture, src, dest, Vector2Type{0.f, 0.f}, 0.f,
                   tint);
#endif
}

} // namespace afterhours::ui::shadow_raster
