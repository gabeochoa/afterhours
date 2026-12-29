#pragma once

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

using Target = detail::PooledTarget;

inline detail::RenderTargetPool &pool() {
  static detail::RenderTargetPool targets(32, /*bilinear=*/true);
  return targets;
}

// Hold the chain: the pool would hand a freed target back as destination.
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

// Physical top-left region, no scissor up; padded, then halved in steps.
inline std::optional<BlurredRegion>
blur_region(graphics::RenderTextureType &source, RectangleType rect,
            float radius, float saturation) {
  const auto [source_w, source_h] = detail::render_texture_size(source);
  if (source_w <= 0 || source_h <= 0 || !(rect.width > 0.f) ||
      !(rect.height > 0.f))
    return std::nullopt;
  radius = std::max(0.f, radius);
  const float pad = std::ceil(radius) + 2.f;
  const float x0 = std::floor(rect.x - pad);
  const float y0 = std::floor(rect.y - pad);
  const RectangleType padded = rect::intersection(
      RectangleType{x0, y0, std::ceil(rect.x + rect.width + pad) - x0,
                    std::ceil(rect.y + rect.height + pad) - y0},
      RectangleType{0, 0, static_cast<float>(source_w),
                    static_cast<float>(source_h)});
  if (rect::is_empty(padded))
    return std::nullopt;

  int factor = 1;
  while (radius / static_cast<float>(factor) > 4.f && factor < 32)
    factor *= 2;

  BlurredRegion region;
  graphics::RenderTextureType *current = &source;
  RectangleType current_rect = padded;
  Target *current_target = nullptr;
  const auto step = [&](int width, int height, Vector2Type direction,
                        float saturate) {
    Target *next = pool().acquire(width, height);
    if (!next)
      return false;
    region.held.push_back(next);
    TextureModeScope scope(next->layer.rt);
    if (!scope.active())
      return false;
    // Clear depth too: a fresh raylib target's depth is driver garbage.
    detail::clear_layer_background(Color{0, 0, 0, 0});
    const bool ok = blur_render_texture_region(
        *current, next->layer.rt, current_rect,
        RectangleType{0, 0, static_cast<float>(width),
                      static_cast<float>(height)},
        direction, saturate);
    scope.end();
    if (!ok)
      return false;
    current = &next->layer.rt;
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
  // Kernel's furthest tap, so direction's support is the radius asked for.
  constexpr float FURTHEST_TAP = 3.2307692308f;
  Target *before = current_target;
  if (!step(width, height,
            {radius * scale_x / FURTHEST_TAP / static_cast<float>(width), 0},
            1.f))
    return std::nullopt;
  TextureModeScope scope(before->layer.rt);
  if (!scope.active())
    return std::nullopt;
  detail::clear_layer_background(Color{0, 0, 0, 0});
  const bool ok = blur_render_texture_region(
      *current, before->layer.rt, current_rect, current_rect,
      Vector2Type{0, radius * scale_y / FURTHEST_TAP /
                         static_cast<float>(height)},
      saturation);
  scope.end();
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
  backdrop_blur_detail::pool().clear();
}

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
  const RectangleType physical{(shape.rect.x + transform.x) * scale,
                               (shape.rect.y + transform.y) * scale,
                               shape.rect.width * scale,
                               shape.rect.height * scale};
  const auto scissor = draw_transform_detail::scissor();
  if (scissor)
    end_scissor_mode();
  auto blurred = backdrop_blur_detail::blur_region(
      source, physical, material.radius * scale, material.saturation);
  if (scissor)
    begin_scissor_mode((*scissor)[0], (*scissor)[1], (*scissor)[2],
                       (*scissor)[3]);
  if (!blurred)
    return false;

  opacity = std::clamp(opacity, 0.f, 1.f);
  {
    // Full opacity replaces sharp pixels; src-over would show them through.
    blend::Separate composite;
    composite.src_rgb = blend::Factor::One;
    composite.src_alpha = blend::Factor::One;
    composite.dst_rgb = opacity >= 0.999f
                            ? blend::Factor::Zero
                            : blend::Factor::OneMinusSrcAlpha;
    composite.dst_alpha = composite.dst_rgb;
    blend_separate_scope writing(composite);
    draw_render_texture_rounded(
        blurred->final->layer.rt, blurred->src, shape.rect, shape.radius,
        shape.corners,
        Color{255, 255, 255,
              static_cast<unsigned char>(std::lround(opacity * 255.f))},
        shape.segments);
  }
  Color tint = material.tint;
  tint.a = static_cast<unsigned char>(std::lround(tint.a * opacity));
  if (tint.a > 0) {
    blend_scope alpha(blend::Mode::Alpha);
    const float shorter = std::min(shape.rect.width, shape.rect.height);
    draw_rectangle_rounded(
        shape.rect,
        shorter > 0.f ? std::clamp(shape.radius / (shorter * 0.5f), 0.f, 1.f)
                      : 0.f,
        shape.segments, tint, shape.corners);
  }
  return true;
}

} // namespace afterhours
