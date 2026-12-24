#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace afterhours {
namespace motion {

namespace curves {
inline float ease_in_quad(float u) { return u * u; }
inline float ease_out_quad(float u) { return 1.f - (1.f - u) * (1.f - u); }
inline float ease_out_cubic(float u) {
  const float r = 1.f - u;
  return 1.f - r * r * r;
}

inline float ease_in_out_quad(float u) {
  return u < 0.5f ? 2.f * u * u : 1.f - (-2.f * u + 2.f) * (-2.f * u + 2.f) / 2.f;
}
} // namespace curves

// A curve as data, so a timeline can be built from a config file, a theme or
// an inspector instead of only from a function pointer the caller compiled.
// `Timeline::curve` stays for the function-pointer callers; when `easing` is
// set it wins, and a key's own easing wins over both for the segment that
// key starts (the CSS keyframe rule).
struct Easing {
  enum struct Kind { None, Linear, CubicBezier, Steps };
  Kind kind = Kind::None;
  float x1 = 0.f, y1 = 0.f, x2 = 1.f, y2 = 1.f;
  int step_count = 1;
  bool jump_start = false;

  explicit operator bool() const { return kind != Kind::None; }

  float at(float u) const {
    u = std::clamp(u, 0.f, 1.f);
    switch (kind) {
    case Kind::None:
    case Kind::Linear:
      return u;
    case Kind::Steps: {
      const int n = std::max(step_count, 1);
      if (u >= 1.f)
        return 1.f;
      const float k = std::floor(u * float(n));
      return (jump_start ? k + 1.f : k) / float(n);
    }
    case Kind::CubicBezier: {
      // CSS cubic-bezier: P0=(0,0), P3=(1,1), x controls clamped to [0,1]
      // so x(t) stays monotonic and bisection is a correct solver.
      const float ax = std::clamp(x1, 0.f, 1.f), bx = std::clamp(x2, 0.f, 1.f);
      auto axis = [](float c1, float c2, float t) {
        const float r = 1.f - t;
        return 3.f * r * r * t * c1 + 3.f * r * t * t * c2 + t * t * t;
      };
      float lo = 0.f, hi = 1.f;
      for (int i = 0; i < 32; ++i) {
        const float mid = 0.5f * (lo + hi);
        (axis(ax, bx, mid) < u ? lo : hi) = mid;
      }
      return axis(y1, y2, 0.5f * (lo + hi));
    }
    }
    return u;
  }
  // d(at)/du, for velocity handoff. Steps are flat between jumps.
  float slope(float u) const {
    if (kind == Kind::Steps)
      return 0.f;
    constexpr float h = 1e-3f;
    const float a = std::clamp(u - h, 0.f, 1.f), b = std::clamp(u + h, 0.f, 1.f);
    return b > a ? (at(b) - at(a)) / (b - a) : 0.f;
  }
};

inline Easing cubic_bezier(float x1, float y1, float x2, float y2) {
  return {.kind = Easing::Kind::CubicBezier, .x1 = x1, .y1 = y1, .x2 = x2, .y2 = y2};
}
inline Easing linear() { return {.kind = Easing::Kind::Linear}; }
inline Easing steps(int n, bool jump_start = false) {
  return {.kind = Easing::Kind::Steps, .step_count = std::max(n, 1),
          .jump_start = jump_start};
}
// The strong curves consumers keep copying out of web motion practice
// (Emil Kowalski's set; drawer is Vaul's). The built-in CSS easings are too
// weak to read at UI durations, which is the whole point of these.
inline Easing ease_out_strong() { return cubic_bezier(0.23f, 1.f, 0.32f, 1.f); }
inline Easing ease_in_out_strong() { return cubic_bezier(0.77f, 0.f, 0.175f, 1.f); }
inline Easing ease_drawer() { return cubic_bezier(0.32f, 0.72f, 0.f, 1.f); }
// Slow to commit, quick to arrive: most of the time is spent near the start,
// so a reversal early in the move has little to undo. No source number came
// with the gap row; this is opt-in and no default uses it.
inline Easing ease_asymmetric() { return cubic_bezier(0.7f, 0.f, 0.2f, 1.f); }

struct Timeline {
  struct Key {
    float t = 0.f;
    float v = 0.f;
    Easing easing{}; // segment this key starts; unset = timeline's curve
  };
  enum struct Repeat { Once, Loop, PingPong };
  std::vector<Key> keys;
  Repeat repeat = Repeat::Once;
  float (*curve)(float) = nullptr;
  Easing easing{};
  // Ease the whole duration once instead of every segment: a three-key
  // move keeps its middle key at the eased time rather than restarting
  // the curve there. Per-key easings are ignored while this is set.
  bool curve_whole = false;

  float length() const { return keys.empty() ? 0.f : keys.back().t; }
  bool finished(float t) const {
    return repeat == Repeat::Once && t >= length();
  }
  float at(float t) const {
    if (keys.empty())
      return 0.f;
    const float len = length();
    if (len <= 0.f)
      return keys.back().v;
    switch (repeat) {
    case Repeat::Once:
      t = std::clamp(t, 0.f, len);
      break;
    case Repeat::Loop:
      t = std::fmod(t, len);
      if (t < 0.f)
        t += len;
      break;
    case Repeat::PingPong: {
      float cycle = std::fmod(t, 2.f * len);
      if (cycle < 0.f)
        cycle += 2.f * len;
      t = cycle <= len ? cycle : 2.f * len - cycle;
      break;
    }
    }
    if (curve_whole && len > 0.f) {
      float u = t / len;
      u = easing ? easing.at(u) : (curve ? curve(u) : u);
      t = std::clamp(u, 0.f, 1.f) * len;
    }
    if (t <= keys.front().t)
      return keys.front().v;
    const auto next = std::upper_bound(
        keys.begin(), keys.end(), t,
        [](float value, const Key &k) { return value < k.t; });
    if (next == keys.end())
      return keys.back().v;
    const Key &a = *(next - 1);
    const Key &b = *next;
    const float span = b.t - a.t;
    float u = span > 0.f ? (t - a.t) / span : 1.f;
    if (!curve_whole) {
      if (a.easing)
        u = a.easing.at(u);
      else if (easing)
        u = easing.at(u);
      else if (curve)
        u = curve(u);
    }
    return std::lerp(a.v, b.v, u);
  }
};

// One call for the timeline everybody writes by hand: 0 -> 1 over
// `seconds`, eased. Track::to(value, motion::ease(0.2f, ease_out_strong())).
inline Timeline ease(float seconds, Easing easing = ease_out_strong()) {
  return {.keys = {{0.f, 0.f}, {std::max(seconds, 0.f), 1.f}}, .easing = easing};
}
inline Timeline ease(float seconds, float (*curve)(float)) {
  return {.keys = {{0.f, 0.f}, {std::max(seconds, 0.f), 1.f}}, .curve = curve};
}

// Instant mode: every animation lands on its final value on the first update.
//
// Deliberately not an enabled/disabled flag. The animation code still runs and
// on_complete still fires, so nothing downstream has to branch on it -- which
// is what makes it safe to leave on. Three callers want the same knob: e2e
// wants screenshots of the settled state, accessibility wants reduce-motion,
// and dev iteration wants to skip the wait.

} // namespace motion
} // namespace afterhours
