// Text measurement for the backends with no glyphs, none and PSX. Include it
// after the backend's own Font.
#pragma once

#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

#include "../../developer.h"
#include "../../warn_once.h"

namespace afterhours {

// Text measurement seam.
//
// AutoLayout has its own hook (set_measure_text_fn on the layout object) but
// the renderer calls this free function directly, so it needs its own.
using MeasureTextFn =
    std::function<Vector2Type(const char *, float /*size*/, float /*spacing*/)>;

inline MeasureTextFn &measure_text_fn() {
  static MeasureTextFn fn;
  return fn;
}

inline void set_measure_text_fn(MeasureTextFn fn) {
  measure_text_fn() = std::move(fn);
}

inline Vector2Type measure_text(const Font, const char *text, const float size,
                                const float spacing) {
  if (measure_text_fn())
    return measure_text_fn()(text ? text : "", size, spacing);
  warn_once(0, "no backend to measure text, so it is estimated at 0.5x its "
               "height per byte, the same estimate raylib uses headless. "
               "Install set_measure_text_fn() for real widths.");
  const size_t len = text ? std::strlen(text) : 0;
  return Vector2Type{static_cast<float>(len) * size * 0.5f, size};
}

inline Vector2Type measure_text_utf8(const Font f, const char *text,
                                     const float size, const float spacing) {
  return measure_text(f, text, size, spacing);
}

inline float monospace_cell_advance(const Font font, const float size) {
  if (!std::isfinite(size) || size <= 0.f)
    return 0.f;
  return measure_text(font, "0", size, 1.f).x;
}

inline float text_ascent(const Font, const float size) {
  return size > 0.f ? size * 0.8f : 0.f;
}

inline float get_first_glyph_bearing(const Font, const char *, float) {
  return 0.0f;
}
inline bool is_font_loaded(const Font &) { return false; }
inline std::vector<int> glyph_packing_failures(const Font &) { return {}; }
inline bool font_has_glyph(const Font, int) { return false; }

} // namespace afterhours
