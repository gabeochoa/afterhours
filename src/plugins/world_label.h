#pragma once

// World-space labels: nameplates, order bubbles, debug tags.
//   WorldLabel label{.text = "Soup!", .anchor = {x, y, z}};
//   draw_world_label(font, camera, label, screen_w, screen_h);

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
#include <string>

#include "../core/base_component.h"
#include "../drawing_helpers.h"
#include "../drawing_helpers_3d.h"
#include "../ecs.h"
#include "color.h"

namespace afterhours {

// What a label at the edge does. Cull is the old behaviour; Clamp keeps a
// label whose anchor has just left the screen readable at the margin, which
// is what an order bubble over a customer at the frame edge wants.
enum class LabelEdge { Cull, Clamp };

struct WorldLabel : public BaseComponent {
  std::string text;
  Vector3Type anchor{};
  float fade_near = 20.f; // full alpha at or inside this distance
  float fade_far = 60.f;  // invisible at or past this distance
  float font_size = 20.f;
  float rise = 0.f; // world units above the anchor (a nameplate's head room)
  Color color{255, 255, 255, 255};

  // An icon from a texture or one cell of an atlas, drawn left of the text.
  // Zero source width is no icon; the game owns the texture and the atlas
  // table, this only stops every label re-deriving the layout.
  TextureType icon{};
  RectangleType icon_source{0.f, 0.f, 0.f, 0.f};
  float icon_size = 0.f; // 0: the font size

  bool bubble = false; // speech/order bubble behind icon and text
  Color bubble_color{18, 22, 34, 225};
  float bubble_padding = 10.f;

  LabelEdge edge = LabelEdge::Cull;
  float margin = 8.f;       // clamp keeps the box this far inside
  float cull_margin = 96.f; // how far off screen an anchor may be and live

  [[nodiscard]] bool has_icon() const {
    return icon_source.width > 0.f && icon_source.height > 0.f;
  }
  // Components are move-only; a draw pass that adjusts alpha or anchor
  // needs a copy that is not the entity's.
  [[nodiscard]] WorldLabel clone() const {
    WorldLabel out;
    out.text = text;
    out.anchor = anchor;
    out.fade_near = fade_near;
    out.fade_far = fade_far;
    out.font_size = font_size;
    out.rise = rise;
    out.color = color;
    out.icon = icon;
    out.icon_source = icon_source;
    out.icon_size = icon_size;
    out.bubble = bubble;
    out.bubble_color = bubble_color;
    out.bubble_padding = bubble_padding;
    out.edge = edge;
    out.margin = margin;
    out.cull_margin = cull_margin;
    return out;
  }
};

struct LabelEdgeOptions {
  LabelEdge edge = LabelEdge::Cull;
  float margin = 8.f;
  float cull_margin = 0.f;
};

struct WorldLabelProjection {
  bool visible = false;
  Vector2Type screen{};   // anchor on screen, before the label is centred
  RectangleType rect{};   // label box: centred on screen.x, bottom at screen.y
  float distance = 0.f;   // camera-to-anchor distance, world units
  float alpha = 0.f;      // 0..1 from the fade range
};

// Linear fade: 1 up to fade_near, 0 from fade_far on. A collapsed range
// (far <= near) is a step at near, so a typo hides far labels, never all.
[[nodiscard]] inline float world_label_alpha(float distance, float fade_near,
                                             float fade_far) {
  if (distance <= fade_near) return 1.f;
  if (fade_far <= fade_near || distance >= fade_far) return 0.f;
  return 1.f - (distance - fade_near) / (fade_far - fade_near);
}

// Same projection raylib's GetWorldToScreen does in BeginMode3D (and
// make_frustum's planes describe), spelled out so every backend — none
// included — agrees. Points behind the camera are culled, never mirrored.
[[nodiscard]] inline WorldLabelProjection project_world_label(
    const Camera3D &cam, Vector3Type anchor, float viewport_w,
    float viewport_h, Vector2Type label_size = {0.f, 0.f},
    LabelEdgeOptions options = {}) {
  WorldLabelProjection out;
  if (viewport_w <= 0.f || viewport_h <= 0.f) return out;

  auto sub = [](Vector3Type a, Vector3Type b) {
    return Vector3Type{a.x - b.x, a.y - b.y, a.z - b.z};
  };
  auto dot = [](Vector3Type a, Vector3Type b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
  };
  auto cross = [](Vector3Type a, Vector3Type b) {
    return Vector3Type{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                       a.x * b.y - a.y * b.x};
  };
  Vector3Type fwd = sub(cam.target, cam.position);
  float flen = std::sqrt(dot(fwd, fwd));
  if (flen <= 0.f) return out;
  fwd = {fwd.x / flen, fwd.y / flen, fwd.z / flen};
  Vector3Type right = cross(fwd, cam.up);
  float rlen = std::sqrt(dot(right, right));
  if (rlen <= 0.f) return out; // looking straight along up: no screen basis
  right = {right.x / rlen, right.y / rlen, right.z / rlen};
  Vector3Type up = cross(right, fwd);

  Vector3Type rel = sub(anchor, cam.position);
  float x = dot(rel, right), y = dot(rel, up), z = dot(rel, fwd);
  out.distance = std::sqrt(dot(rel, rel));
  if (z <= 0.f) return out; // behind (or on) the camera plane

  float aspect = viewport_w / viewport_h;
  float ndc_x, ndc_y;
  if (cam.projection == camera::ORTHOGRAPHIC) {
    float hh = cam.fovy * 0.5f;
    if (hh <= 0.f) return out;
    ndc_x = x / (hh * aspect);
    ndc_y = y / hh;
  } else {
    float tv = std::tan(cam.fovy * 0.5f * DEG2RAD);
    if (tv <= 0.f) return out;
    ndc_x = x / (z * tv * aspect);
    ndc_y = y / (z * tv);
  }
  out.screen = {(ndc_x * 0.5f + 0.5f) * viewport_w,
                (0.5f - ndc_y * 0.5f) * viewport_h};
  // Culling in pixels rather than NDC is what lets a margin mean the same
  // thing at every resolution. A zero margin is the old exact-edge cull.
  const float slack = std::max(0.f, options.cull_margin);
  if (out.screen.x < -slack || out.screen.x > viewport_w + slack ||
      out.screen.y < -slack || out.screen.y > viewport_h + slack)
    return out;
  out.rect = {out.screen.x - label_size.x * 0.5f, out.screen.y - label_size.y,
              label_size.x, label_size.y};
  if (options.edge == LabelEdge::Clamp) {
    const float m = std::max(0.f, options.margin);
    out.rect.x = std::clamp(out.rect.x, m,
                            std::max(m, viewport_w - m - out.rect.width));
    out.rect.y = std::clamp(out.rect.y, m,
                            std::max(m, viewport_h - m - out.rect.height));
  }
  out.visible = true;
  return out;
}

// Draws the label: bubble if asked, icon, then text. Returns false when
// culled or fully faded, so the caller can skip its own pass for the same
// anchor. An icon-only label (an order with no words yet) draws too.
inline bool draw_world_label(const Font font, const Camera3D &cam,
                             const WorldLabel &label, float viewport_w,
                             float viewport_h) {
  if (label.text.empty() && !label.has_icon()) return false;
  Vector3Type anchor{label.anchor.x, label.anchor.y + label.rise,
                     label.anchor.z};
  Vector2Type text_size =
      label.text.empty()
          ? Vector2Type{0.f, 0.f}
          : measure_text(font, label.text.c_str(), label.font_size, 1.f);
  const float icon = label.has_icon()
                         ? (label.icon_size > 0.f ? label.icon_size
                                                  : label.font_size)
                         : 0.f;
  const float gap = icon > 0.f && !label.text.empty() ? 8.f : 0.f;
  const float pad = label.bubble ? label.bubble_padding : 0.f;
  const Vector2Type size{text_size.x + icon + gap + pad * 2,
                         std::max(text_size.y, icon) + pad * 2};
  WorldLabelProjection p = project_world_label(
      cam, anchor, viewport_w, viewport_h, size,
      {label.edge, label.margin,
       label.edge == LabelEdge::Clamp ? label.cull_margin : 0.f});
  p.alpha = world_label_alpha(p.distance, label.fade_near, label.fade_far);
  if (!p.visible || p.alpha <= 0.f) return false;
  auto faded = [&](Color c) {
    c.a = static_cast<unsigned char>(c.a * p.alpha);
    return c;
  };
  if (label.bubble) {
    draw_rectangle_rounded_px(p.rect, 10.f, faded(label.bubble_color));
    // The tail points at the anchor, not at the clamped box: a clamped
    // bubble still says whose order it is.
    const float tail_x =
        std::clamp(p.screen.x, p.rect.x + 12.f, p.rect.x + p.rect.width - 12.f);
    draw_triangle({tail_x - 7.f, p.rect.y + p.rect.height - 1.f},
                  {tail_x + 7.f, p.rect.y + p.rect.height - 1.f},
                  {p.screen.x, p.screen.y}, faded(label.bubble_color));
  }
  float x = p.rect.x + pad;
  if (icon > 0.f) {
    draw_texture_pro(label.icon, label.icon_source,
                     {x, p.rect.y + (p.rect.height - icon) * 0.5f, icon, icon},
                     {0.f, 0.f}, 0.f, faded(Color{255, 255, 255, 255}));
    x += icon + gap;
  }
  if (!label.text.empty())
    draw_text_ex(font, label.text.c_str(),
                 {x, p.rect.y + (p.rect.height - text_size.y) * 0.5f},
                 label.font_size, 1.f, faded(label.color));
  return true;
}

namespace world_labels {

// Damage numbers, "+$12", a customer's patience tick: text that rises,
// fades, and expires, owned in one list instead of an entity per number.
struct Floater {
  WorldLabel label;
  float age = 0.f;
  float lifetime = 1.2f;
  float rise_per_second = 0.8f; // world units
};

struct Floaters {
  std::vector<Floater> live;

  void spawn(Vector3Type anchor, std::string text,
             Color color = Color{255, 220, 120, 255}, float lifetime = 1.2f,
             float font_size = 24.f) {
    Floater f;
    f.label.text = std::move(text);
    f.label.anchor = anchor;
    f.label.color = color;
    f.label.font_size = font_size;
    f.label.fade_near = 1e6f; // age fades these, distance does not
    f.label.fade_far = 1e6f;
    f.lifetime = lifetime;
    live.push_back(std::move(f));
  }

  void update(float dt) {
    for (auto &f : live) {
      f.age += dt;
      f.label.anchor.y += f.rise_per_second * dt;
    }
    // Rebuilt by move: components have no move assignment to erase with.
    std::vector<Floater> kept;
    kept.reserve(live.size());
    for (auto &f : live)
      if (f.age < f.lifetime) kept.push_back(std::move(f));
    live = std::move(kept);
  }

  int draw(const Font font, const Camera3D &cam, float viewport_w,
           float viewport_h) const {
    int drawn = 0;
    for (const auto &f : live) {
      WorldLabel label = f.label.clone();
      // Full strength for most of the life, gone at the end of it.
      const float t = f.lifetime > 0.f ? f.age / f.lifetime : 1.f;
      const float alpha = t < 0.65f ? 1.f : 1.f - (t - 0.65f) / 0.35f;
      label.color.a = static_cast<unsigned char>(
          label.color.a * std::clamp(alpha, 0.f, 1.f));
      if (draw_world_label(font, cam, label, viewport_w, viewport_h))
        drawn++;
    }
    return drawn;
  }
};

// Every WorldLabel component, drawn. The camera and viewport come from
// callbacks because they change every frame and the system should not own
// either; anchor_of lets a game keep positions in its own transform instead
// of copying them into the label.
struct DrawWorldLabels : System<WorldLabel> {
  std::function<Camera3D()> camera;
  std::function<Font()> font;
  std::function<Vector2Type()> viewport;
  std::function<Vector3Type(const Entity &, const WorldLabel &)> anchor_of;
  int drawn_last_frame = 0;
  void on_iteration_begin(float) override { drawn_last_frame = 0; }

  void for_each_with(Entity &entity, WorldLabel &label, float) override {
    if (!camera || !font || !viewport)
      return;
    WorldLabel placed = label.clone();
    if (anchor_of)
      placed.anchor = anchor_of(entity, label);
    const Vector2Type size = viewport();
    if (draw_world_label(font(), camera(), placed, size.x, size.y))
      drawn_last_frame++;
  }
};

} // namespace world_labels

} // namespace afterhours
