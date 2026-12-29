#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "developer.h"

namespace afterhours {

// What the app drew, on whatever backend it drew with.
//
// The `none` backend has always recorded its draws, which is how the library
// tests assert on rendering rather than on layout. An app builds against
// raylib or sokol, so none of that was reachable from an app-level test: the
// only readback was a PNG, and answering "was this border painted" meant
// profiling pixel columns and hoping you picked the right ones.
//
// Recording lives here rather than in a backend so every backend shares one
// buffer and one answer. Backends call record() from the ops the UI render
// path emits; it returns immediately unless a caller asked for capture, so a
// shipping build pays one predictable branch per draw.
namespace capture {

struct DrawnCall {
  std::string op;
  RectangleType rect{};
  ColorType color{};
  std::string text;
  // Which widget drew it, and on which layer. -1 when the draw happened
  // outside any widget, which is honest rather than blaming whoever ran last.
  int entity_id = -1;
  int layer = 0;
};

inline int &current_entity() {
  static int id = -1;
  return id;
}

inline int &current_layer() {
  static int layer = 0;
  return layer;
}

// Attributes every draw made while it is alive to one widget. Restores on
// exit, including on the early returns the render path is full of.
struct Scope {
  int prev_entity;
  int prev_layer;
  Scope(int entity_id, int layer)
      : prev_entity(current_entity()), prev_layer(current_layer()) {
    current_entity() = entity_id;
    current_layer() = layer;
  }
  ~Scope() {
    current_entity() = prev_entity;
    current_layer() = prev_layer;
  }
};

inline bool &enabled() {
  static bool on = false;
  return on;
}

inline std::vector<DrawnCall> &calls() {
  static std::vector<DrawnCall> buf;
  return buf;
}

inline void enable() { enabled() = true; }
inline void disable() { enabled() = false; }

inline bool &app_owns_frame() {
  static bool owned = false;
  return owned;
}

inline bool &frame_clear_pending() {
  static bool pending = false;
  return pending;
}

inline void clear() {
  calls().clear();
  frame_clear_pending() = false;
}

inline void begin_frame() {
  app_owns_frame() = true;
  frame_clear_pending() = true;
}

// const char*: a string_view would strlen before the early-out.
inline void record(const char *op, const RectangleType &rect,
                   const ColorType &color, const char *text = nullptr) {
  if (!enabled())
    return;
  if (frame_clear_pending()) {
    calls().clear();
    frame_clear_pending() = false;
  }
  calls().push_back({op, rect, color, text ? text : "", current_entity(),
                     current_layer()});
}

// One gradient, whichever backend painted it. DrawnCall carries one colour,
// so `from` is the colour and the far stop rides in text as
// "to=r,g,b,a"; the rounded primitive appends its corners and any interior
// stops after a semicolon. The string is built only while capture is on, so
// a shipping build still pays one branch.
inline void record_gradient(bool horizontal, const RectangleType &rect,
                            const ColorType &from, const ColorType &to,
                            const char *detail = nullptr) {
  if (!enabled())
    return;
  std::string text = "to=" + std::to_string(to.r) + "," + std::to_string(to.g) +
                     "," + std::to_string(to.b) + "," + std::to_string(to.a);
  if (detail)
    text += detail;
  record(horizontal ? "gradient_h" : "gradient_v", rect, from, text.c_str());
}

// Bounds stay behind the enabled check: shipping pays one branch, no trig.
inline RectangleType bounds(const Vector2Type (&p)[4]) {
  const float min_x = std::min({p[0].x, p[1].x, p[2].x, p[3].x});
  const float max_x = std::max({p[0].x, p[1].x, p[2].x, p[3].x});
  const float min_y = std::min({p[0].y, p[1].y, p[2].y, p[3].y});
  const float max_y = std::max({p[0].y, p[1].y, p[2].y, p[3].y});
  return {min_x, min_y, max_x - min_x, max_y - min_y};
}

inline void record_bounds(const char *op, const Vector2Type (&p)[4],
                          const ColorType &color) {
  if (enabled())
    record(op, bounds(p), color);
}

// Covered bounds, not dest: origin offsets and rotation move the quad.
inline void record_texture(const RectangleType &dest,
                           const Vector2Type &origin, float rotation,
                           const ColorType &tint) {
  if (!enabled())
    return;
  const float rad = rotation * DEG2RAD;
  const float c = std::cos(rad), s = std::sin(rad);
  const Vector2Type local[4] = {
      {-origin.x, -origin.y},
      {dest.width - origin.x, -origin.y},
      {dest.width - origin.x, dest.height - origin.y},
      {-origin.x, dest.height - origin.y}};
  Vector2Type corners[4];
  for (int i = 0; i < 4; i++)
    corners[i] = {dest.x + local[i].x * c - local[i].y * s,
                  dest.y + local[i].x * s + local[i].y * c};
  record_bounds("texture", corners, tint);
}

} // namespace capture

} // namespace afterhours
