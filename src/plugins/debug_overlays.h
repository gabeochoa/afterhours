#pragma once

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>

#include "../drawing_helpers.h"
#include "profiling.h"
#include "terminal/console.h"

namespace afterhours::debug_overlay {

// No input or UI context: caller owns the keyboard.
struct Style {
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
inline int lines_in(float height, const Style &s) {
  return height <= 0.f ? 0 : static_cast<int>(height / line_h(s));
}
} // namespace detail
} // namespace afterhours::debug_overlay

namespace afterhours::terminal {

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
    const float cx = x + measure_text(font, line.c_str(), style.font_size, 1.f).x + 3.f;
    draw_rectangle({cx, iy + 2.f, 8.f, style.font_size - 2.f}, style.accent);
  }
}

} // namespace afterhours::terminal

namespace afterhours::profiling {

// Snapshot is a value; bars scale to at least 16.7ms.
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
