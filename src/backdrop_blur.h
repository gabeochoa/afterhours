#pragma once

// Backdrop blur: the pixels already behind a card, blurred where the card
// is.
//
// BlurPass could blur a render texture an app owned, at half resolution,
// with the radius clamped to 8 and a plain rectangle written back. A
// windowed sokol frame was a swapchain, so there was no texture holding
// what had been drawn so far and nothing in the UI layer could ask for
// glass at all. The readable frame in rounded_clip.h's wake is the first
// half; this is the second.
//
// The region is padded by the radius before anything is sampled, or a
// bright object just outside the card cannot bleed into it and the edge
// of the glass is a clamp rather than a blur. It is then halved until the
// radius in the scratch target is one the five-tap kernel can actually
// cover -- lifting the old clamp on its own would have spaced the taps
// twenty pixels apart at radius 40 and drawn ghosts -- blurred
// separably, saturated, and composited through the same rounded fan a
// clipped subtree uses. Halving in steps rather than in one draw is what
// keeps the downsample a box rather than a sparse sample of the backdrop.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "backdrop_blur_types.h"
#include "rounded_clip.h"

namespace afterhours {

namespace backdrop_blur_detail {

struct Target {
  graphics::RenderTextureType rt{};
  int width = 0;
  int height = 0;
  bool in_use = false;
  ~Target() { unload_render_texture(rt); }
};

inline std::vector<std::unique_ptr<Target>> &pool() {
  static std::vector<std::unique_ptr<Target>> targets;
  static std::uint64_t epoch = graphics::context_epoch();
  if (epoch != graphics::context_epoch()) {
    for (auto &target : targets)
      target->rt = {};
    targets.clear();
    epoch = graphics::context_epoch();
  }
  return targets;
}

inline Target *acquire(int width, int height) {
  width = std::max(1, width);
  height = std::max(1, height);
  for (auto &target : pool())
    if (!target->in_use && target->width == width &&
        target->height == height) {
      target->in_use = true;
      return target.get();
    }
  while (pool().size() >= 32) {
    const auto stale = std::find_if(pool().begin(), pool().end(),
                                    [](const auto &t) { return !t->in_use; });
    if (stale == pool().end())
      break;
    pool().erase(stale);
  }
  auto target = std::make_unique<Target>();
  target->width = width;
  target->height = height;
  target->rt = load_render_texture(width, height);
  if (!detail::render_texture_valid(target->rt))
    return nullptr;
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::set_render_texture_filter(target->rt,
                                      graphics::TEXTURE_FILTER_BILINEAR);
#endif
  target->in_use = true;
  pool().push_back(std::move(target));
  return pool().back().get();
}

// The scratch targets one blur is holding, released together. The chain
// is kept rather than freed a step at a time because the pool would hand
// the same target straight back as the next step's destination.
struct BlurredRegion {
  std::vector<Target *> held;
  Target *final = nullptr;
  RectangleType src{};

  BlurredRegion() = default;
  BlurredRegion(const BlurredRegion &) = delete;
  BlurredRegion &operator=(const BlurredRegion &) = delete;
  BlurredRegion(BlurredRegion &&other) noexcept
      : held(std::move(other.held)), final(other.final), src(other.src) {
    other.final = nullptr;
  }
  ~BlurredRegion() {
    for (Target *target : held)
      target->in_use = false;
  }
};

// Blur a physical top-left region of source. No scissor may be up: the
// scratch targets are not the rectangle the caller was clipping to. The
// source is resumed if it was active, because every scratch target is a
// nested texture mode.
inline std::optional<BlurredRegion>
blur_region(graphics::RenderTextureType &source, RectangleType rect,
            float radius, float saturation) {
  const auto [source_w, source_h] = detail::render_texture_size(source);
  if (source_w <= 0 || source_h <= 0 || !(rect.width > 0.f) ||
      !(rect.height > 0.f))
    return std::nullopt;
  radius = std::max(0.f, radius);
  const float pad = std::ceil(radius) + 2.f;
  const float x0 = std::clamp(std::floor(rect.x - pad), 0.f,
                              static_cast<float>(source_w));
  const float y0 = std::clamp(std::floor(rect.y - pad), 0.f,
                              static_cast<float>(source_h));
  const float x1 = std::clamp(std::ceil(rect.x + rect.width + pad), 0.f,
                              static_cast<float>(source_w));
  const float y1 = std::clamp(std::ceil(rect.y + rect.height + pad), 0.f,
                              static_cast<float>(source_h));
  if (!(x1 > x0) || !(y1 > y0))
    return std::nullopt;
  const RectangleType padded{x0, y0, x1 - x0, y1 - y0};

  int factor = 1;
  while (radius / static_cast<float>(factor) > 4.f && factor < 32)
    factor *= 2;

  BlurredRegion region;
  graphics::RenderTextureType *current = &source;
  RectangleType current_rect = padded;
  Target *current_target = nullptr;
  const auto step = [&](int width, int height, Vector2Type direction,
                        float saturate) {
    Target *next = acquire(width, height);
    if (!next)
      return false;
    region.held.push_back(next);
    if (!begin_texture_mode(next->rt))
      return false;
    // Depth as much as colour: a fresh raylib target's depth buffer is
    // whatever the driver handed over, and a quad at z 0 can fail it.
    detail::clear_layer_background(Color{0, 0, 0, 0});
    const bool ok = blur_render_texture_region(
        *current, next->rt, current_rect,
        RectangleType{0, 0, static_cast<float>(width),
                      static_cast<float>(height)},
        direction, saturate);
    end_texture_mode();
    if (!ok)
      return false;
    current = &next->rt;
    current_target = next;
    current_rect = {0, 0, static_cast<float>(width),
                    static_cast<float>(height)};
    return true;
  };

  if (factor == 1) {
    if (!step(static_cast<int>(padded.width),
              static_cast<int>(padded.height), {0, 0}, 1.f))
      return std::nullopt;
  }
  for (int remaining = factor; remaining > 1; remaining /= 2) {
    if (!step(std::max(1, static_cast<int>(std::ceil(current_rect.width / 2.f))),
              std::max(1, static_cast<int>(std::ceil(current_rect.height / 2.f))),
              {0, 0}, 1.f))
      return std::nullopt;
  }

  const int width = current_target->width;
  const int height = current_target->height;
  const float scale_x = static_cast<float>(width) / padded.width;
  const float scale_y = static_cast<float>(height) / padded.height;
  // The kernel's furthest tap is 3.230769 directions out, so this is the
  // direction whose support is the radius asked for, in scratch pixels.
  constexpr float FURTHEST_TAP = 3.2307692308f;
  Target *before = current_target;
  if (!step(width, height,
            {radius * scale_x / FURTHEST_TAP / static_cast<float>(width), 0},
            1.f))
    return std::nullopt;
  // Back into the target the horizontal pass read from, which the pool
  // still has marked in use and so would not hand out again.
  if (!begin_texture_mode(before->rt))
    return std::nullopt;
  detail::clear_layer_background(Color{0, 0, 0, 0});
  const bool ok = blur_render_texture_region(
      *current, before->rt, current_rect, current_rect,
      Vector2Type{0, radius * scale_y / FURTHEST_TAP /
                         static_cast<float>(height)},
      saturation);
  end_texture_mode();
  if (!ok)
    return std::nullopt;

  region.final = before;
  region.src = {(rect.x - padded.x) * scale_x, (rect.y - padded.y) * scale_y,
                rect.width * scale_x, rect.height * scale_y};
  resume_draw_transform();
  return region;
}

} // namespace backdrop_blur_detail

inline size_t backdrop_blur_target_count() {
  return backdrop_blur_detail::pool().size();
}
inline void clear_backdrop_blur_targets() {
  auto &targets = backdrop_blur_detail::pool();
  std::erase_if(targets, [](const auto &t) { return !t->in_use; });
}

// Blur what is already drawn behind shape, in place, and lay the tint
// over it. The active target is the backdrop, which is why this works
// inside a rounded clip as well as in the frame: the card blurs the
// content of the card it is in, not a frame it cannot see.
inline bool draw_backdrop_blur(RoundedClipShape shape, BackdropBlur material,
                               float opacity = 1.f) {
  if (!(shape.rect.width > 0.f) || !(shape.rect.height > 0.f) ||
      material.radius <= 0.f || opacity <= 0.f)
    return false;
  if (!offscreen_detour_available() || !active_render_texture()) {
    graphics::require_readable_frame();
    warn_once(0, "backdrop blur in a swapchain pass: this frame draws "
                 "sharp, and the frame is readable from the next one "
                 "(Config::readable_frame avoids the first frame)");
    return false;
  }
  graphics::RenderTextureType &source = *active_render_texture();
  const float scale = current_target_scale();
  const auto transform = draw_transform_detail::current();
  const RectangleType bounds = shape.bounds();
  // Inside a detour its offset is the whole mapping. Outside one, a
  // world camera may be up, and the backdrop pixels are where it put them.
  const auto camera = graphics::detail::scissor_transform();
  const float zoom = transform.active ? 1.f : camera.scale;
  const RectangleType physical{
      (transform.active ? bounds.x + transform.x
                        : bounds.x * camera.scale + camera.translate_x) *
          scale,
      (transform.active ? bounds.y + transform.y
                        : bounds.y * camera.scale + camera.translate_y) *
          scale,
      bounds.width * zoom * scale, bounds.height * zoom * scale};
  const auto scissor = draw_transform_detail::scissor();
  if (scissor)
    end_scissor_mode();
  auto blurred = backdrop_blur_detail::blur_region(
      source, physical, material.radius * zoom * scale, material.saturation);
  if (scissor)
    begin_scissor_mode((*scissor)[0], (*scissor)[1], (*scissor)[2],
                       (*scissor)[3]);
  if (!blurred)
    return false;

  opacity = std::clamp(opacity, 0.f, 1.f);
  const std::vector<Vector2Type> layout =
      shape.mask_count > 0 ? shape.layout_perimeter()
                           : std::vector<Vector2Type>{};
  if (shape.mask_count > 0 && layout.size() < 3)
    return true;
  const std::span<const ClipMask> masks(
      shape.masks.data(), static_cast<size_t>(std::max(0, shape.mask_count)));
  {
    // The scratch target carries premultiplied alpha, as the target it
    // was sampled from does. At full opacity the glass replaces the sharp
    // pixels rather than blending with them -- src-over would leave the
    // sharp backdrop showing through anywhere the layer was translucent.
    blend::Separate composite;
    composite.src_rgb = blend::Factor::One;
    composite.src_alpha = blend::Factor::One;
    composite.dst_rgb = opacity >= 0.999f
                            ? blend::Factor::Zero
                            : blend::Factor::OneMinusSrcAlpha;
    composite.dst_alpha = composite.dst_rgb;
    blend_separate_scope writing(composite);
    const Color white{
        255, 255, 255,
        static_cast<unsigned char>(std::lround(opacity * 255.f))};
    if (shape.mask_count > 0) {
      // Layout vertices let raylib's existing mask shader feather the
      // blur; separate texture points keep the backdrop sample in the
      // screen space it was captured in. Sokol gets the same fan with a
      // hard perimeter, because it has no mask shader.
      std::vector<Vector2Type> texture_points;
      Vector2Type centre{};
      for (const Vector2Type p : layout) {
        texture_points.push_back(shape.transform.map(p));
        centre.x += p.x / static_cast<float>(layout.size());
        centre.y += p.y / static_cast<float>(layout.size());
      }
      push_transform(shape.transform, masks);
      draw_render_texture_polygon(blurred->final->rt, blurred->src, bounds,
                                  layout, texture_points,
                                  shape.transform.map(centre), white);
      pop_transform();
    } else if (!shape.transform.is_identity()) {
      draw_render_texture_polygon(blurred->final->rt, blurred->src, bounds,
                                  shape.perimeter(), white);
    } else if (shape.corner_shape) {
      draw_render_texture_rounded(blurred->final->rt, blurred->src,
                                  shape.rect, *shape.corner_shape, white,
                                  shape.segments);
    } else {
      draw_render_texture_rounded(blurred->final->rt, blurred->src,
                                  shape.rect, shape.radius, shape.corners,
                                  white, shape.segments);
    }
  }
  Color tint = material.tint;
  tint.a = static_cast<unsigned char>(std::lround(tint.a * opacity));
  if (tint.a > 0) {
    blend_scope alpha(blend::Mode::Alpha);
    if (shape.mask_count > 0) {
      push_transform(shape.transform, masks);
      draw_flat_path_filled(FlatPath{{FlatSubpath{layout, true}}}, tint);
      pop_transform();
      return true;
    }
    if (!shape.transform.is_identity())
      push_transform(shape.transform);
    if (shape.corner_shape) {
      draw_rectangle_corners(shape.rect, *shape.corner_shape,
                             shape.segments, tint);
    } else {
      const float shorter = std::min(shape.rect.width, shape.rect.height);
      draw_rectangle_rounded(
          shape.rect,
          shorter > 0.f ? std::clamp(shape.radius / (shorter * 0.5f), 0.f, 1.f)
                        : 0.f,
          shape.segments, tint, shape.corners);
    }
    if (!shape.transform.is_identity())
      pop_transform();
  }
  return true;
}

} // namespace afterhours
