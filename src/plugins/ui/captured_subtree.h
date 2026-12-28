#pragma once

// A subtree captured in place, then composited as something a scissor
// cannot say: a perspective quad or a polygon. One scope for both, on
// the texture-mode and draw-transform stacks rounded and rotated clips
// use, so captures nest inside any clip and restore scissor, transform
// and blend the same way. Screen-sized and in place, so ancestor
// scissors, scroll, 2D rotation and opacity land in the capture exactly
// as the flat renderer would have painted them.
//
// Raylib paints these. Other backends say @notimplemented once and the
// scope stays inactive, so the subtree draws flat or unclipped instead
// of vanishing.

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

#include "../../low_level_draw.h"
#include "../../warn_once.h"
#include "components.h"

namespace afterhours::ui::detail {

struct CapturedSubtree {
  enum class Kind { Perspective, ClipPath };
  Kind kind = Kind::Perspective;
  EntityID root = -1;
  RenderTarget *target = nullptr; // owned by the component
  RectangleType rect{};           // flat box, perspective only
  PerspectiveTransform transform;
  int width = 1, height = 1; // logical screen size
};

// Ear clipping, so concave shapes (an arrow, a chamfered tab with a notch)
// work and a fan's hidden assumption doesn't. Empty for a shape that isn't
// a simple polygon with area; the caller says so instead of painting junk.
inline std::vector<std::array<size_t, 3>>
triangulate_clip_path(const std::vector<Vector2Type> &p) {
  if (p.size() < 3)
    return {};
  float area = 0.f;
  for (size_t i = 0; i < p.size(); ++i) {
    const Vector2Type a = p[i], b = p[(i + 1) % p.size()];
    area += a.x * b.y - b.x * a.y;
  }
  if (std::fabs(area) < 1e-4f)
    return {};
  const float sign = area > 0.f ? 1.f : -1.f;
  const auto cross = [](Vector2Type a, Vector2Type b, Vector2Type c) {
    return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
  };
  std::vector<size_t> left(p.size());
  std::iota(left.begin(), left.end(), size_t{0});
  std::vector<std::array<size_t, 3>> out;
  size_t guard = p.size() * p.size() + 8;
  while (left.size() > 3 && guard-- > 0) {
    bool clipped = false;
    for (size_t i = 0; i < left.size() && !clipped; ++i) {
      const size_t a = left[(i + left.size() - 1) % left.size()];
      const size_t b = left[i];
      const size_t c = left[(i + 1) % left.size()];
      if (cross(p[a], p[b], p[c]) * sign <= 0.f)
        continue; // reflex or straight, not an ear tip
      const bool occupied = std::ranges::any_of(left, [&](size_t k) {
        return k != a && k != b && k != c &&
               cross(p[a], p[b], p[k]) * sign > 0.f &&
               cross(p[b], p[c], p[k]) * sign > 0.f &&
               cross(p[c], p[a], p[k]) * sign > 0.f;
      });
      if (occupied)
        continue;
      out.push_back({a, b, c});
      left.erase(left.begin() + static_cast<long>(i));
      clipped = true;
    }
    if (!clipped)
      return {};
  }
  if (left.size() != 3)
    return {};
  out.push_back({left[0], left[1], left[2]});
  return out;
}

#ifdef AFTER_HOURS_USE_RAYLIB
inline void draw_projected_panel(TextureType texture, RectangleType rect,
                                 const PerspectiveTransform &t, int width,
                                 int height) {
  // The batch interpolates texture coordinates linearly across a triangle,
  // so one quad would crease down its diagonal. A modest grid keeps the
  // error under a pixel at book-cover angles, which is what the game that
  // asked for this did by hand with 24 slices.
  constexpr int STEPS = 16;
  std::array<std::array<std::optional<Vector2Type>, STEPS + 1>, STEPS + 1>
      points;
  for (int j = 0; j <= STEPS; ++j)
    for (int i = 0; i <= STEPS; ++i) {
      points[j][i] = perspective_project(
          rect, t,
          {rect.x + rect.width * i / STEPS, rect.y + rect.height * j / STEPS});
      if (!points[j][i]) {
        log_error("with_perspective: the panel reaches the viewer plane; "
                  "raise distance ({}) or flatten the tilt",
                  t.distance);
        return;
      }
    }
  const auto vertex = [&](int i, int j) {
    const float x = rect.x + rect.width * i / STEPS;
    const float y = rect.y + rect.height * j / STEPS;
    // Render textures are stored bottom-up.
    tex_coord2f(x / static_cast<float>(width),
                1.f - y / static_cast<float>(height));
    normal3f(0.f, 0.f, 1.f);
    color4ub(255, 255, 255, 255);
    vertex2f(points[j][i]->x, points[j][i]->y);
  };
  blend_scope premultiplied(blend::Mode::AlphaPremultiply);
  check_draw_batch_limit(STEPS * STEPS * 4);
  set_draw_texture(texture);
  begin_draw(DrawMode::Quads);
  for (int j = 0; j < STEPS; ++j)
    for (int i = 0; i < STEPS; ++i) {
      // Screen-clockwise quads get culled, and a panel tilted past
      // edge-on flips its winding, so normalize each cell.
      int cell[4][2] = {{i, j}, {i, j + 1}, {i + 1, j + 1}, {i + 1, j}};
      const Vector2Type a = *points[j][i];
      const Vector2Type b = *points[j][i + 1];
      const Vector2Type c = *points[j + 1][i];
      if ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y) < 0.f)
        std::swap(cell[1], cell[3]);
      for (const auto &v : cell)
        vertex(v[0], v[1]);
    }
  end_draw();
  set_draw_texture(TextureType{});
}
inline void draw_clipped_panel(TextureType texture,
                               const std::vector<Vector2Type> &points,
                               const std::vector<std::array<size_t, 3>> &tris,
                               int width, int height) {
  const auto vertex = [&](Vector2Type p) {
    // Render textures are stored bottom-up, and the capture was painted in
    // place, so a point's texture coordinate is just where it sits.
    tex_coord2f(p.x / static_cast<float>(width),
                1.f - p.y / static_cast<float>(height));
    normal3f(0.f, 0.f, 1.f);
    color4ub(255, 255, 255, 255);
    vertex2f(p.x, p.y);
  };
  blend_scope premultiplied(blend::Mode::AlphaPremultiply);
  check_draw_batch_limit(static_cast<int>(tris.size() * 4));
  set_draw_texture(texture);
  // Quads with a degenerate fourth vertex: textured triangles lose their
  // texture in raylib's batch here, where the same vertices as quads
  // sample correctly.
  begin_draw(DrawMode::Quads);
  for (const auto &tri : tris) {
    std::array<Vector2Type, 3> v{points[tri[0]], points[tri[1]],
                                 points[tri[2]]};
    if ((v[1].x - v[0].x) * (v[2].y - v[0].y) -
            (v[2].x - v[0].x) * (v[1].y - v[0].y) >
        0.f)
      std::swap(v[1], v[2]);
    vertex(v[0]);
    vertex(v[1]);
    vertex(v[2]);
    vertex(v[2]);
  }
  end_draw();
  set_draw_texture(TextureType{});
}
#endif

struct CapturedSubtreeScope {
  CapturedSubtreeScope(CapturedSubtree data,
                       std::span<const Vector2Type> points)
      : data(data), points(points.begin(), points.end()) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (data.kind == CapturedSubtree::Kind::ClipPath) {
      tris = triangulate_clip_path(this->points);
      if (tris.empty()) {
        warn_once(static_cast<int>(data.root),
                  "with_clip_path: not a simple polygon with area ({} "
                  "points); the subtree isn't drawn",
                  this->points.size());
        empty_flag = true;
        return;
      }
    }
    const float scale = std::clamp(current_target_scale(), 1.f, 4.f);
    data.target->ensure(
        std::max(1, static_cast<int>(std::ceil(data.width * scale))),
        std::max(1, static_cast<int>(std::ceil(data.height * scale))));
    if (!data.target->valid()) {
      log_error("{}: couldn't create the offscreen target",
                data.kind == CapturedSubtree::Kind::Perspective
                    ? "with_perspective"
                    : "with_clip_path");
      empty_flag = true;
      return;
    }
    scissor = draw_transform_detail::scissor();
    if (scissor)
      end_scissor_mode();
    if (!begin_texture_mode(data.target->rt)) {
      empty_flag = true;
      restore_scissor();
      return;
    }
    active_flag = true;
    push_draw_transform(scale, 0.f, 0.f);
    previous_blend = blend::current();
    previous_separate = blend::current_separate();
    graphics::clear_background(colors::transparent());
    // Separate alpha factors keep translucent content from squaring its
    // alpha against a cleared target.
    set_blend_mode_separate(blend::Separate{});
#else
    warn_once(static_cast<int>(data.root),
              "@notimplemented {} on this backend; the subtree draws {}",
              data.kind == CapturedSubtree::Kind::Perspective
                  ? "with_perspective"
                  : "with_clip_path",
              data.kind == CapturedSubtree::Kind::Perspective ? "flat"
                                                               : "unclipped");
#endif
  }
  ~CapturedSubtreeScope() { end(); }
  CapturedSubtreeScope(const CapturedSubtreeScope &) = delete;
  CapturedSubtreeScope &operator=(const CapturedSubtreeScope &) = delete;

  [[nodiscard]] bool active() const { return active_flag; }
  [[nodiscard]] bool empty() const { return empty_flag; }

  void end() {
    if (!active_flag)
      return;
    active_flag = false;
#ifdef AFTER_HOURS_USE_RAYLIB
    if (previous_blend == blend::Mode::CustomSeparate)
      set_blend_mode_separate(previous_separate);
    else
      set_blend_mode(previous_blend);
    if (draw_transform_detail::scissor())
      end_scissor_mode();
    pop_draw_transform();
    end_texture_mode();
    resume_draw_transform();
    restore_scissor();
    if (data.kind == CapturedSubtree::Kind::Perspective)
      draw_projected_panel(data.target->texture(), data.rect, data.transform,
                           data.width, data.height);
    else
      draw_clipped_panel(data.target->texture(), points, tris, data.width,
                         data.height);
#endif
  }

private:
  void restore_scissor() {
    if (scissor)
      begin_scissor_mode((*scissor)[0], (*scissor)[1], (*scissor)[2],
                         (*scissor)[3]);
  }
  CapturedSubtree data;
  std::vector<Vector2Type> points;
  std::vector<std::array<size_t, 3>> tris;
  std::optional<std::array<int, 4>> scissor;
  blend::Mode previous_blend = blend::Mode::Alpha;
  blend::Separate previous_separate;
  bool active_flag = false;
  bool empty_flag = false;
};

} // namespace afterhours::ui::detail
