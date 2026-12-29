#pragma once

// A path: lines and beziers that can be filled, not only stroked.
//
// The splines in drawing_helpers.h sample a curve into thick line pieces and
// the fans fill points the caller already tessellated, and a fan only fills a
// shape that is star-shaped around its first point. So a concave fillet was
// hand-tessellated at the call site, in eight steps, twice, and a shape that
// is not a fan at all -- a speech tail, a notched card, a ring with a gap cut
// in it -- had no route short of a triangulator in app code.
//
// This header is the geometry only: flatten to a tolerance, triangulate a
// simple polygon, walk a dash pattern. drawing_helpers.h paints the result
// and the UI command buffer carries it, so a path in a widget keeps the
// renderer's order and clip instead of living in a draw callback.
//
// What it does not promise: self-intersecting outlines and holes. Each
// subpath fills as its own simple polygon, so a ring is one outline that goes
// out and back (which is simple, and fills), while two concentric subpaths
// fill twice rather than punching a hole. Even-odd needs a real tessellator
// and nobody has asked for a hole yet.

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <vector>

#include "developer.h"

namespace afterhours {

// On, off, on, off... in pixels, with a phase that shifts the pattern along
// the path. An odd count repeats doubled, the way SVG reads it, so {6, 3, 1}
// is 6 on 3 off 1 on 6 off 3 on 1 off rather than a pattern that flips its
// meaning every lap. Empty is solid.
struct DashPattern {
  std::vector<float> on_off;
  float phase = 0.f;

  DashPattern() = default;
  DashPattern(std::initializer_list<float> pattern, float phase_ = 0.f)
      : on_off(pattern), phase(phase_) {}
  explicit DashPattern(std::vector<float> pattern, float phase_ = 0.f)
      : on_off(std::move(pattern)), phase(phase_) {}

  // The pattern a walker can actually walk: nonfinite and negative entries
  // are zero, an odd count is doubled, and a pattern with nothing on or
  // nothing off is solid -- {0, 4} asked for an invisible path and {4, 0} for
  // a solid one, and only the second of those is a dash.
  std::vector<float> usable() const {
    std::vector<float> out;
    for (float v : on_off)
      out.push_back(std::isfinite(v) && v > 0.f ? v : 0.f);
    if (out.size() % 2 == 1)
      out.insert(out.end(), out.begin(), out.end());
    float on = 0.f, off = 0.f;
    for (size_t i = 0; i < out.size(); ++i)
      (i % 2 == 0 ? on : off) += out[i];
    return on > 0.f && off > 0.f ? out : std::vector<float>{};
  }
  bool solid() const { return usable().empty(); }
};

class Path {
public:
  enum class Kind { Move, Line, Quad, Cubic, Close };
  struct Segment {
    Kind kind;
    Vector2Type a{0.f, 0.f}; // line/move end, or first control point
    Vector2Type b{0.f, 0.f}; // quad end, or second control point
    Vector2Type c{0.f, 0.f}; // cubic end
  };

  Path &move_to(Vector2Type p) { return push({Kind::Move, p}); }
  Path &move_to(float x, float y) { return move_to(Vector2Type{x, y}); }
  Path &line_to(Vector2Type p) { return push({Kind::Line, p}); }
  Path &line_to(float x, float y) { return line_to(Vector2Type{x, y}); }
  Path &quad_to(Vector2Type control, Vector2Type end) {
    return push({Kind::Quad, control, end});
  }
  Path &quad_to(float cx, float cy, float x, float y) {
    return quad_to(Vector2Type{cx, cy}, Vector2Type{x, y});
  }
  Path &cubic_to(Vector2Type c1, Vector2Type c2, Vector2Type end) {
    return push({Kind::Cubic, c1, c2, end});
  }
  Path &cubic_to(float c1x, float c1y, float c2x, float c2y, float x,
                 float y) {
    return cubic_to(Vector2Type{c1x, c1y}, Vector2Type{c2x, c2y},
                    Vector2Type{x, y});
  }
  Path &close() { return push({Kind::Close}); }

  const std::vector<Segment> &segments() const { return segment_list; }
  bool empty() const { return segment_list.empty(); }
  void clear() { segment_list.clear(); }

  // The same path somewhere else, for a shape authored once and placed twice
  // (a tab's two feet are one fillet and its mirror, which is translate plus
  // a negative scale).
  Path transformed(Vector2Type translate,
                   Vector2Type scale = {1.f, 1.f}) const {
    Path out;
    const auto map = [&](Vector2Type p) {
      return Vector2Type{translate.x + p.x * scale.x,
                         translate.y + p.y * scale.y};
    };
    for (const Segment &s : segment_list)
      out.segment_list.push_back({s.kind, map(s.a), map(s.b), map(s.c)});
    return out;
  }

private:
  Path &push(Segment s) {
    segment_list.push_back(s);
    return *this;
  }
  std::vector<Segment> segment_list;
};

struct FlatSubpath {
  std::vector<Vector2Type> points;
  bool closed = false;
};
struct FlatPath {
  std::vector<FlatSubpath> subpaths;
  bool empty() const {
    return std::none_of(subpaths.begin(), subpaths.end(),
                        [](const FlatSubpath &s) { return s.points.size() > 1; });
  }
  RectangleType bounds() const {
    bool any = false;
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    for (const auto &s : subpaths)
      for (Vector2Type p : s.points) {
        if (!any) {
          x0 = x1 = p.x;
          y0 = y1 = p.y;
          any = true;
        }
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x);
        y1 = std::max(y1, p.y);
      }
    return {x0, y0, x1 - x0, y1 - y0};
  }
};

namespace path_detail {
inline bool finite(Vector2Type p) {
  return std::isfinite(p.x) && std::isfinite(p.y);
}
inline Vector2Type mid(Vector2Type a, Vector2Type b) {
  return {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
}
inline double cross(Vector2Type a, Vector2Type b, Vector2Type c) {
  return (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y) -
         (static_cast<double>(b.y) - a.y) * (static_cast<double>(c.x) - a.x);
}
// How far `p` stands off the chord a-b.
inline float off_chord(Vector2Type p, Vector2Type a, Vector2Type b) {
  const double dx = static_cast<double>(b.x) - a.x;
  const double dy = static_cast<double>(b.y) - a.y;
  const double len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.0)
    return std::hypot(p.x - a.x, p.y - a.y);
  return static_cast<float>(std::abs(cross(a, b, p)) / len);
}
inline void add_point(std::vector<Vector2Type> &out, Vector2Type p) {
  if (out.empty() || out.back().x != p.x || out.back().y != p.y)
    out.push_back(p);
}
// Adaptive subdivision rather than a step count: the eight steps a call site
// guessed are smooth at one size and faceted at the next, and the tolerance
// is in the pixels the caller is drawing in.
inline void flatten_quad(std::vector<Vector2Type> &out, Vector2Type p0,
                         Vector2Type c, Vector2Type p1, float tolerance,
                         int depth) {
  if (depth <= 0 || off_chord(c, p0, p1) <= tolerance) {
    add_point(out, p1);
    return;
  }
  const Vector2Type a = mid(p0, c), b = mid(c, p1), m = mid(a, b);
  flatten_quad(out, p0, a, m, tolerance, depth - 1);
  flatten_quad(out, m, b, p1, tolerance, depth - 1);
}
inline void flatten_cubic(std::vector<Vector2Type> &out, Vector2Type p0,
                          Vector2Type c1, Vector2Type c2, Vector2Type p1,
                          float tolerance, int depth) {
  if (depth <= 0 || (off_chord(c1, p0, p1) <= tolerance &&
                     off_chord(c2, p0, p1) <= tolerance)) {
    add_point(out, p1);
    return;
  }
  const Vector2Type a = mid(p0, c1), b = mid(c1, c2), d = mid(c2, p1);
  const Vector2Type e = mid(a, b), f = mid(b, d), m = mid(e, f);
  flatten_cubic(out, p0, a, e, m, tolerance, depth - 1);
  flatten_cubic(out, m, f, d, p1, tolerance, depth - 1);
}
} // namespace path_detail

// Curves become points no more than about `tolerance` pixels off the curve.
// A verb with a nonfinite point is skipped rather than poisoning the rest of
// the path, a line with no subpath open starts one where it lands (the canvas
// reading), and a verb after close() starts again at the closed subpath's
// first point, which is what SVG does and what a caller chaining shapes
// expects.
inline FlatPath flatten_path(const Path &path, float tolerance = 0.25f) {
  using namespace path_detail;
  if (!std::isfinite(tolerance) || tolerance <= 0.f)
    tolerance = 0.25f;
  FlatPath out;
  FlatSubpath *current = nullptr;
  Vector2Type at{0.f, 0.f}, start{0.f, 0.f};
  bool have_at = false;
  const auto begin = [&](Vector2Type p) {
    out.subpaths.push_back(FlatSubpath{{p}, false});
    current = &out.subpaths.back();
    at = start = p;
    have_at = true;
  };
  for (const Path::Segment &s : path.segments()) {
    switch (s.kind) {
    case Path::Kind::Move:
      if (finite(s.a))
        begin(s.a);
      break;
    case Path::Kind::Close:
      if (current) {
        current->closed = true;
        // The closing edge is the flag, not a repeated first point, so a
        // stroke can dash through the join and a fill sees no zero edge.
        if (current->points.size() > 1 &&
            current->points.back().x == start.x &&
            current->points.back().y == start.y)
          current->points.pop_back();
        current = nullptr;
        at = start;
        have_at = true;
      }
      break;
    case Path::Kind::Line:
      if (!finite(s.a))
        break;
      if (!current) {
        const bool had_at = have_at;
        begin(had_at ? at : s.a);
        if (!had_at)
          break;
      }
      add_point(current->points, s.a);
      at = s.a;
      break;
    case Path::Kind::Quad:
      if (!finite(s.a) || !finite(s.b))
        break;
      if (!current)
        begin(have_at ? at : Vector2Type{0.f, 0.f});
      flatten_quad(current->points, at, s.a, s.b, tolerance, 16);
      at = s.b;
      break;
    case Path::Kind::Cubic:
      if (!finite(s.a) || !finite(s.b) || !finite(s.c))
        break;
      if (!current)
        begin(have_at ? at : Vector2Type{0.f, 0.f});
      flatten_cubic(current->points, at, s.a, s.b, s.c, tolerance, 16);
      at = s.c;
      break;
    }
  }
  std::erase_if(out.subpaths,
                [](const FlatSubpath &s) { return s.points.size() < 2; });
  return out;
}

// Ear clipping for one simple polygon, either winding. Concave is the point:
// a fan from the first point paints across the notch. Collinear and repeated
// points go first, since a flattened curve hands back plenty of both and an
// ear test on a zero-area corner never succeeds.
inline std::vector<std::array<Vector2Type, 3>>
triangulate_polygon(std::vector<Vector2Type> points) {
  using namespace path_detail;
  std::vector<std::array<Vector2Type, 3>> triangles;
  std::vector<Vector2Type> pts;
  for (Vector2Type p : points)
    if (finite(p))
      add_point(pts, p);
  if (pts.size() > 1 && pts.front().x == pts.back().x &&
      pts.front().y == pts.back().y)
    pts.pop_back();
  for (bool changed = true; changed && pts.size() > 3;) {
    changed = false;
    for (size_t i = 0; i < pts.size() && pts.size() > 3; ++i) {
      const Vector2Type a = pts[(i + pts.size() - 1) % pts.size()];
      const Vector2Type b = pts[i];
      const Vector2Type c = pts[(i + 1) % pts.size()];
      const double dot = (static_cast<double>(b.x) - a.x) * (c.x - b.x) +
                         (static_cast<double>(b.y) - a.y) * (c.y - b.y);
      if (std::abs(cross(a, b, c)) <= 1e-9 && dot >= 0.0) {
        pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
        changed = true;
        break;
      }
    }
  }
  if (pts.size() < 3)
    return triangles;
  double area = 0.0;
  for (size_t i = 0; i < pts.size(); ++i) {
    const Vector2Type a = pts[i], b = pts[(i + 1) % pts.size()];
    area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
  }
  if (area == 0.0)
    return triangles;
  const double sign = area > 0.0 ? 1.0 : -1.0;
  const auto inside = [](Vector2Type p, Vector2Type a, Vector2Type b,
                         Vector2Type c) {
    const double d1 = cross(a, b, p), d2 = cross(b, c, p), d3 = cross(c, a, p);
    // Strictly inside: a vertex on the ear's edge is a shape that touches
    // itself, and refusing that ear leaves a polygon nothing can clip.
    return (d1 > 0 && d2 > 0 && d3 > 0) || (d1 < 0 && d2 < 0 && d3 < 0);
  };
  size_t guard = pts.size() * pts.size() + 16;
  while (pts.size() > 3 && guard-- > 0) {
    bool clipped = false;
    for (size_t i = 0; i < pts.size(); ++i) {
      const size_t prev = (i + pts.size() - 1) % pts.size();
      const size_t next = (i + 1) % pts.size();
      if (cross(pts[prev], pts[i], pts[next]) * sign <= 0.0)
        continue; // reflex or flat
      bool ear = true;
      for (size_t j = 0; j < pts.size() && ear; ++j)
        if (j != i && j != prev && j != next)
          ear = !inside(pts[j], pts[prev], pts[i], pts[next]);
      if (!ear)
        continue;
      triangles.push_back({pts[prev], pts[i], pts[next]});
      pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(i));
      clipped = true;
      break;
    }
    if (!clipped)
      break; // self-intersecting; what clipped cleanly is what we have
  }
  if (pts.size() == 3 && cross(pts[0], pts[1], pts[2]) != 0.0)
    triangles.push_back({pts[0], pts[1], pts[2]});
  return triangles;
}

// The inked runs of one subpath. Arc length carries across vertices, so a
// dash straddling a corner stays one dash, and a closed subpath's last edge
// is walked like any other. The pattern restarts at each subpath: a caller
// who moved the pen stated a new shape, not a continuation.
inline std::vector<std::vector<Vector2Type>>
path_stroke_runs(const FlatSubpath &subpath, const DashPattern &dash = {}) {
  std::vector<std::vector<Vector2Type>> runs;
  if (subpath.points.size() < 2)
    return runs;
  std::vector<Vector2Type> pts = subpath.points;
  if (subpath.closed)
    pts.push_back(pts.front());
  const std::vector<float> pattern = dash.usable();
  if (pattern.empty())
    return {pts};

  double period = 0.0;
  for (float v : pattern)
    period += v;
  double phase = std::isfinite(dash.phase) ? std::fmod(dash.phase, period) : 0.0;
  if (phase < 0.0)
    phase += period;
  size_t index = 0;
  while (phase >= pattern[index]) {
    phase -= pattern[index];
    index = (index + 1) % pattern.size();
  }
  double remaining = pattern[index] - phase;
  const auto inked = [&] { return index % 2 == 0; };
  std::vector<Vector2Type> run;
  const auto finish = [&] {
    if (run.size() > 1)
      runs.push_back(run);
    run.clear();
  };
  for (size_t i = 0; i + 1 < pts.size(); ++i) {
    const Vector2Type a = pts[i], b = pts[i + 1];
    const double len = std::hypot(static_cast<double>(b.x) - a.x,
                                  static_cast<double>(b.y) - a.y);
    if (len <= 0.0)
      continue;
    double t = 0.0;
    while (t < len) {
      if (remaining <= 0.0) {
        index = (index + 1) % pattern.size();
        remaining = pattern[index];
        continue; // a zero entry is a step in the pattern, not a stall
      }
      const double step = std::min(remaining, len - t);
      const auto at = [&](double d) {
        const double f = d / len;
        return Vector2Type{static_cast<float>(a.x + (b.x - a.x) * f),
                           static_cast<float>(a.y + (b.y - a.y) * f)};
      };
      if (inked()) {
        path_detail::add_point(run, at(t));
        path_detail::add_point(run, at(t + step));
      }
      t += step;
      remaining -= step;
      if (remaining <= 0.0 && inked())
        finish();
    }
  }
  finish();
  return runs;
}

} // namespace afterhours
