#pragma once

#include <cmath>
#include <string_view>
#include <vector>

#include "../../developer.h"
#include "bidi.h"

namespace afterhours {
namespace ui {

struct ArcText {
  float radius = 120.f;
  float start_angle_deg = -90.f;
  bool clockwise = true;
};

struct CurvedGlyph {
  // Logical bytes, and the glyph that draws for them. They differ for
  // Arabic, where the span is two letters and the text is one ligature.
  UnitSpan span;
  std::string text;
  float center_x = 0.f;
  float center_y = 0.f;
  float angle_deg = 0.f;
  float rotation_deg = 0.f;
  float width = 0.f;
};

template <typename MeasureFn>
inline std::vector<CurvedGlyph> layout_text_on_arc(std::string_view text,
                                                   float center_x, float center_y,
                                                   const ArcText &arc,
                                                   MeasureFn &&measure,
                                                   TextDirection direction =
                                                       TextDirection::Auto) {
  std::vector<CurvedGlyph> out;
  if (text.empty() || arc.radius <= 0.f)
    return out;
  // Clusters in visual order, the same ones a straight line draws. An arc
  // laid out logically would read its Arabic backwards around the circle.
  const bidi::Line line = bidi::order_line(
      text, 0, bidi::paragraph_direction(text, direction));
  const float dir = arc.clockwise ? 1.f : -1.f;
  float swept_deg = 0.f;
  for (const bidi::Cluster &cluster : line.clusters) {
    const UnitSpan sp{cluster.logical_begin, cluster.logical_end};
    const float width = measure(std::string_view(cluster.text));
    const float half_deg = (width * 0.5f / arc.radius) * RAD2DEG;
    const float angle = arc.start_angle_deg + dir * (swept_deg + half_deg);
    const float rad = angle * DEG2RAD;
    out.push_back(CurvedGlyph{.span = sp,
                              .text = cluster.text,
                              .center_x = center_x + arc.radius * std::cos(rad),
                              .center_y = center_y + arc.radius * std::sin(rad),
                              .angle_deg = angle,
                              .rotation_deg = angle + 90.f,
                              .width = width});
    swept_deg += half_deg * 2.f;
  }
  return out;
}

} // namespace ui
} // namespace afterhours
