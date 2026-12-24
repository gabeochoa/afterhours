#pragma once

// The console and the profiler, drawn without the UI plugin (toss).
//
// Both of these already split logic from panel properly -- terminal::Console
// runs commands and keeps output, profiling::Collector hands you a Snapshot
// -- and then the only renderer for either was immediate-mode UI. Toss wrote
// about 120 lines between the two, and every hand-drawn-HUD game was going to
// write the same thing again. This is the second, dumber renderer those
// panels needed:
//
//   terminal::draw_console(console, {16, 16, 420, 300});
//   profiling::draw_profiler(collector.snapshot(), {452, 16, 420, 300});
//
// Dumb is the point. There's no scrolling, no autocomplete list, no chart
// selection and no buttons, because a game that wants those wants
// terminal::panel and profiler_panel. What you get is the tail of the output
// with the input line under it, and the numbers you'd otherwise squint at in
// a JSON dump, clipped to the rectangle you gave them.
//
// Input isn't here either. #559 adds raw terminal input, and drawing a
// console shouldn't decide who owns the keyboard; console.input is simply
// whatever that path (or yours) has put there by the time you draw.

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>

#include "../drawing_helpers.h"
#include "profiling.h"
#include "terminal/console.h"

namespace afterhours::debug_overlay {

struct Style {
  // Unset means the backend default, resolved per frame because that font
  // reloads across a GL shutdown.
  std::optional<Font> font;
  float font_size = 17.f;
  float padding = 12.f;
  Color background{18, 20, 28, 232};
  Color border{92, 102, 128, 255};
  Color text{226, 232, 240, 255};
  Color dim{148, 160, 180, 255};
  Color accent{122, 200, 255, 255};
  Color error{255, 128, 118, 255};
  Color bar{64, 140, 220, 255};
  Color bar_hot{232, 92, 72, 255};
};

namespace detail {
inline Font font_of(const Style &s) {
  return s.font ? *s.font : get_default_font();
}
inline float line_h(const Style &s) { return s.font_size + 5.f; }
inline void panel(RectangleType r, const Style &s) {
  draw_rectangle_rounded_px(r, 8.f, s.background);
  // Inset, because the outline straddles the rect it's given and an overlay
  // that paints a pixel outside its rectangle breaks the one promise a
  // caller is relying on.
  draw_rectangle_rounded_lines_px({r.x + 2, r.y + 2, r.width - 4, r.height - 4},
                                  8.f, 1.5f, s.border);
}
inline void text(Font f, const std::string &t, float x, float y,
                 const Style &s, Color c) {
  draw_text_ex(f, t.c_str(), {x, y}, s.font_size, 1.f, c);
}
inline void text_right(Font f, const std::string &t, float right, float y,
                       const Style &s, Color c) {
  text(f, t, right - measure_text(f, t.c_str(), s.font_size, 1.f).x, y, s, c);
}
// How many lines fit, never negative: a rect too small for one line draws an
// empty panel rather than text spilling over the game.
inline int lines_in(float height, const Style &s) {
  return height <= 0.f ? 0 : static_cast<int>(height / line_h(s));
}
} // namespace detail
} // namespace afterhours::debug_overlay

namespace afterhours::terminal {

// The tail of the output, because that's the end anybody's reading, with the
// input line pinned under it. Long lines clip at the panel edge instead of
// wrapping: wrapping would move every line above it whenever a command
// printed a path, and a console that jumps is worse than one that truncates.
inline void draw_console(const Console &console, RectangleType rect,
                         const debug_overlay::Style &style = {},
                         bool show_input = true) {
  namespace d = debug_overlay::detail;
  if (rect.width <= 0.f || rect.height <= 0.f) return;
  const Font font = d::font_of(style);
  d::panel(rect, style);
  ScopedScissor clip(static_cast<int>(rect.x), static_cast<int>(rect.y),
                     static_cast<int>(rect.width),
                     static_cast<int>(rect.height));
  const float x = rect.x + style.padding;
  const float input_h = show_input ? d::line_h(style) + 8.f : 0.f;
  const int rows = d::lines_in(rect.height - 2.f * style.padding - input_h,
                               style);
  const auto &out = console.output();
  const size_t first =
      out.size() > static_cast<size_t>(std::max(0, rows))
          ? out.size() - static_cast<size_t>(rows)
          : 0;
  float y = rect.y + style.padding;
  if (out.empty() && rows > 0)
    d::text(font, "No output yet. Type help.", x, y, style, style.dim);
  for (size_t i = first; i < out.size() && rows > 0; ++i, y += d::line_h(style)) {
    const auto &line = out[i];
    // Commands the player typed read as theirs, failures as failures.
    const Color c = !line.success ? style.error
                    : line.text.starts_with("> ") ? style.accent
                                                  : style.text;
    d::text(font, line.text, x, y, style, c);
  }
  if (show_input) {
    const float iy = rect.y + rect.height - style.padding - d::line_h(style);
    draw_rectangle({rect.x + style.padding, iy - 6.f,
                    rect.width - 2.f * style.padding, 1.5f},
                   style.border);
    const std::string line = "> " + console.input;
    d::text(font, line, x, iy, style, style.text);
    // A block cursor after the input, so an empty console still looks like
    // it's listening rather than broken.
    const float cx = x + measure_text(font, line.c_str(), style.font_size, 1.f).x + 3.f;
    draw_rectangle({cx, iy + 2.f, 8.f, style.font_size - 2.f}, style.accent);
  }
}

} // namespace afterhours::terminal

namespace afterhours::profiling {

// A Snapshot is a value the collector already sorted, so this doesn't sort,
// sample or remember anything: draw the same snapshot twice and you get the
// same picture. Frame bars are scaled to the worst frame in the window (or
// 16.7ms, whichever is bigger), because scaling to the window alone makes a
// flat 4ms game look like it's on fire.
inline void draw_profiler(const Snapshot &snapshot, RectangleType rect,
                          const debug_overlay::Style &style = {}) {
  namespace d = debug_overlay::detail;
  if (rect.width <= 0.f || rect.height <= 0.f) return;
  const Font font = d::font_of(style);
  d::panel(rect, style);
  ScopedScissor clip(static_cast<int>(rect.x), static_cast<int>(rect.y),
                     static_cast<int>(rect.width),
                     static_cast<int>(rect.height));
  const float x = rect.x + style.padding;
  const float right = rect.x + rect.width - style.padding;
  float y = rect.y + style.padding;
  const auto row = [&](const std::string &t, Color c) {
    if (y + d::line_h(style) <= rect.y + rect.height - style.padding + 1.f)
      d::text(font, t, x, y, style, c);
    y += d::line_h(style);
  };

  if (snapshot.frame_ms.empty() && snapshot.systems.empty()) {
    row(available ? "No samples yet" : "Profiling isn't compiled in",
        style.dim);
    return;
  }
  row(std::format("{:.0f} FPS   avg {:.2f} ms   p95 {:.2f}   p99 {:.2f}",
                  snapshot.fps, snapshot.average_frame_ms, snapshot.p95_ms,
                  snapshot.p99_ms),
      style.text);
  row(std::format("last {} frames{}", snapshot.frame_ms.size(),
                  snapshot.resident_mb
                      ? std::format("   {:.0f} MB resident",
                                    *snapshot.resident_mb)
                      : std::string{}),
      style.dim);

  // Frame bars, oldest on the left. Over budget is red, which is the only
  // question a bar chart this small can honestly answer.
  const float chart_h = std::min(56.f, rect.height * 0.2f);
  if (!snapshot.frame_ms.empty() && chart_h >= 12.f) {
    double worst = 16.7;
    for (double ms : snapshot.frame_ms) worst = std::max(worst, ms);
    const float w = right - x;
    const size_t n = snapshot.frame_ms.size();
    const float bw = w / static_cast<float>(n);
    for (size_t i = 0; i < n; ++i) {
      const double ms = snapshot.frame_ms[i];
      const float h = static_cast<float>(ms / worst) * chart_h;
      draw_rectangle({x + static_cast<float>(i) * bw, y + chart_h - h,
                      std::max(1.f, bw - 1.f), h},
                     ms > 16.7 ? style.bar_hot : style.bar);
    }
    const float budget_y = y + chart_h - static_cast<float>(16.7 / worst) * chart_h;
    draw_rectangle({x, budget_y, w, 1.5f}, style.dim);
    y += chart_h + 10.f;
  }

  if (snapshot.systems.empty()) {
    row("No system samples yet", style.dim);
  } else {
    double hottest = 0;
    for (const auto &s : snapshot.systems)
      hottest = std::max(hottest, s.recent_average_frame_ms);
    for (const auto &s : snapshot.systems) {
      if (y + d::line_h(style) > rect.y + rect.height - style.padding + 1.f)
        break;
      std::string name = s.name;
      if (name.starts_with("afterhours::")) name.erase(0, 12);
      // Names get clipped by the panel, but the number is the part you came
      // for, so it sits on its own ground rather than after the name.
      if (hottest > 0) {
        const float w = (right - x) *
                        static_cast<float>(s.recent_average_frame_ms / hottest);
        draw_rectangle({x, y + 1.f, w, d::line_h(style) - 4.f},
                       Color{style.bar.r, style.bar.g, style.bar.b, 70});
      }
      d::text(font,
              std::format("{}  ({})", name,
                          s.phase == SystemPhase::Render ? "render"
                          : s.phase == SystemPhase::FixedUpdate ? "fixed"
                                                                : "update"),
              x + 4.f, y, style, style.text);
      d::text_right(font, std::format("{:.2f} ms", s.recent_average_frame_ms),
                    right, y, style, style.text);
      y += d::line_h(style);
    }
  }
  for (const auto &c : snapshot.counters)
    row(std::format("{}: {:.1f} {}", c.name, c.value, c.unit), style.dim);
  if (snapshot.dropped_system_samples)
    row(std::format("{} samples dropped (capacity)",
                    snapshot.dropped_system_samples),
        style.error);
}

} // namespace afterhours::profiling
