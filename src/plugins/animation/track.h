#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

#include "../../developer.h"
#include "../../logging.h"
#include "instant.h"
#include "spring.h"
#include "timeline.h"

namespace afterhours {
namespace motion {

template <typename T> struct Components;
template <> struct Components<float> {
  static constexpr size_t N = 1;
  static std::array<float, 1> to(float v) { return {v}; }
  static float from(const std::array<float, 1> &a) { return a[0]; }
};
template <> struct Components<Vector2Type> {
  static constexpr size_t N = 2;
  static std::array<float, 2> to(Vector2Type v) { return {v.x, v.y}; }
  static Vector2Type from(const std::array<float, 2> &a) {
    return Vector2Type{a[0], a[1]};
  }
};
template <> struct Components<RectangleType> {
  static constexpr size_t N = 4;
  static std::array<float, 4> to(RectangleType r) {
    return {r.x, r.y, r.width, r.height};
  }
  static RectangleType from(const std::array<float, 4> &a) {
    return RectangleType{a[0], a[1], a[2], a[3]};
  }
};
namespace detail {
inline float srgb_to_linear(float u) {
  return u <= 0.04045f ? u / 12.92f : std::pow((u + 0.055f) / 1.055f, 2.4f);
}

inline float linear_to_srgb(float u) {
  u = std::clamp(u, 0.f, 1.f);
  return u <= 0.0031308f ? u * 12.92f : 1.055f * std::pow(u, 1.f / 2.4f) - 0.055f;
}

inline std::array<float, 3> srgb_to_oklab(float r, float g, float b) {
  const float lr = srgb_to_linear(r), lg = srgb_to_linear(g), lb = srgb_to_linear(b);
  const float l = std::cbrt(0.4122214708f * lr + 0.5363325363f * lg + 0.0514459929f * lb);
  const float m = std::cbrt(0.2119034982f * lr + 0.6806995451f * lg + 0.1073969566f * lb);
  const float s = std::cbrt(0.0883024619f * lr + 0.2817188376f * lg + 0.6299787005f * lb);
  return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
          1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
          0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

inline std::array<float, 3> oklab_to_srgb(float L, float a, float b) {
  const float l0 = L + 0.3963377774f * a + 0.2158037573f * b;
  const float m0 = L - 0.1055613458f * a - 0.0638541728f * b;
  const float s0 = L - 0.0894841775f * a - 1.2914855480f * b;
  const float l = l0 * l0 * l0, m = m0 * m0 * m0, s = s0 * s0 * s0;
  return {linear_to_srgb(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s),
          linear_to_srgb(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
          linear_to_srgb(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s)};
}
} // namespace detail

template <> struct Components<ColorType> {
  static constexpr size_t N = 4;
  static std::array<float, 4> to(ColorType c) {
    const auto lab = detail::srgb_to_oklab(c.r / 255.f, c.g / 255.f, c.b / 255.f);
    return {lab[0], lab[1], lab[2], float(c.a)};
  }
  static ColorType from(const std::array<float, 4> &a) {
    const auto rgb = detail::oklab_to_srgb(a[0], a[1], a[2]);
    auto ch = [](float v) {
      return static_cast<unsigned char>(std::clamp(v * 255.f + 0.5f, 0.f, 255.f));
    };
    const auto alpha = static_cast<unsigned char>(std::clamp(a[3] + 0.5f, 0.f, 255.f));
    return ColorType{ch(rgb[0]), ch(rgb[1]), ch(rgb[2]), alpha};
  }
};

using Mode = std::variant<Spring, Timeline>;

enum struct StaggerOrder { Forward, Reverse, CenterOut, Random };

inline float stagger_delay(size_t index, size_t count, float step,
                           StaggerOrder order, size_t seed = 0,
                           float max_total = 0.f) {
  if (count == 0)
    return 0.f;
  size_t rank = index;
  switch (order) {
  case StaggerOrder::Forward:
    break;
  case StaggerOrder::Reverse:
    rank = count - 1 - index;
    break;
  case StaggerOrder::CenterOut: {
    const float centre = (static_cast<float>(count) - 1.f) / 2.f;
    rank = static_cast<size_t>(
        std::lround(std::fabs(static_cast<float>(index) - centre)));
    break;
  }
  case StaggerOrder::Random: {
    size_t state = seed * 0x9e3779b97f4a7c15ULL + count * 131u +
                   0x2545F4914F6CDD1DULL;
    const auto next = [&state] {
      state += 0x9e3779b97f4a7c15ULL;
      size_t h = state;
      h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
      h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
      return h ^ (h >> 31);
    };
    std::vector<size_t> perm(count);
    for (size_t i = 0; i < count; ++i)
      perm[i] = i;
    for (size_t i = count - 1; i > 0; --i)
      std::swap(perm[i], perm[next() % (i + 1)]);
    for (size_t i = 0; i < count; ++i)
      if (perm[i] == index)
        rank = i;
    break;
  }
  }
  // Centre-out's furthest unit is half the run away, so capping against
  // count-1 would shrink its step twice as much as it needed.
  const size_t furthest =
      order == StaggerOrder::CenterOut ? count / 2 : count - 1;
  if (max_total > 0.f && furthest > 0 &&
      step * static_cast<float>(furthest) > max_total)
    step = max_total / static_cast<float>(furthest);
  return step * static_cast<float>(rank);
}

// Handle for a completion callback: cancel it, or redirect the track and
// the callback that belonged to the old move is dropped with it.
struct Completion {
  std::shared_ptr<bool> live;
  void cancel() const {
    if (live)
      *live = false;
  }
  bool cancelled() const { return !live || !*live; }
};

template <typename T> struct Track {
  using C = Components<T>;
  static constexpr size_t N = C::N;
  using Vec = std::array<float, N>;

  struct Step {
    Vec target{};
    Mode mode{Spring{}};
    float delay = 0.f;
    bool carry_velocity = false;
  };

  T value() const { return C::from(pos); }
  T value_or(T fallback) const { return has_started ? value() : fallback; }
  bool started() const { return has_started; }
  float elapsed() const { return time; }
  T target() const {
    if (!queue.empty())
      return C::from(queue.back().target);
    return C::from(has_step ? step.target : pos);
  }
  bool active() const { return is_active; }
  bool reversed() const { return dir < 0.f; }
  // Units per second, in the track's own components. For a colour this is
  // the OKLab velocity pushed back through the colour conversion, so it is
  // only really meaningful for float/Vector2/Rectangle tracks.
  T velocity() const { return C::from(vel); }
  // Wall time this move has been advanced, delays and repeats included.
  // elapsed() is the current step's clock and resets per step.
  float total_elapsed() const { return total_time; }
  int iterations() const { return iterations_done; }
  bool paused() const { return track_paused; }

  Track &from(T v) { return from(v, T{}); }
  // Start already moving: a thrown card, a flicked list, a drag let go.
  Track &from(T v, T velocity) {
    has_started = true;
    has_step = false;
    pos = C::to(v);
    vel = C::to(velocity);
    if constexpr (N == 4) { /* colour/rect: caller passes component units */ }
    queue.clear();
    chain.clear();
    is_active = false;
    repeating = false;
    repeat_count = 1;
    iterations_done = 0;
    alternate = false;
    forward_cycle = true;
    total_time = 0.f;
    track_paused = false;
    drop_completion();
    dir = 1.f;
    return *this;
  }

  Track &to(T v, Mode mode = Spring{}) {
    // Redirecting mid-flight carries the velocity into the new move, for a
    // timeline as well as a spring; starting from rest does not invent one.
    const bool carry = is_active || any_velocity();
    has_started = true;
    queue.clear();
    chain.clear();
    repeating = false;
    repeat_count = 1;
    iterations_done = 0;
    alternate = false;
    forward_cycle = true;
    is_active = false;
    drop_completion();
    Step s{C::to(v), std::move(mode), head_delay, carry};
    head_delay = 0.f;
    chain.push_back(s);
    begin(s);
    if (instant_flag() && !is_essential) {
      pos = step.target;
      vel.fill(0.f);
    }
    return *this;
  }
  Track &to(T v, Mode mode, T velocity) {
    vel = C::to(velocity);
    is_active = true; // so to() treats this as a handoff, not a start
    return to(v, std::move(mode));
  }
  // Head delay, said before the move: track.after(0.1f).to(...). After a
  // to() it adds to the running step's delay instead.
  Track &after(float seconds) {
    if (is_active)
      delay_left += std::max(seconds, 0.f);
    else
      head_delay = std::max(seconds, 0.f);
    return *this;
  }
  Track &pause(bool on = true) {
    track_paused = on;
    return *this;
  }
  Track &resume() { return pause(false); }

  Track &then(T v, Mode mode = Spring{}) {
    Step s{C::to(v), std::move(mode), 0.f};
    chain.push_back(s);
    if (!is_active)
      begin(s);
    else
      queue.push_back(s);
    return *this;
  }

  Track &delay(float seconds) {
    if (!chain.empty())
      chain.back().delay = seconds;
    if (!queue.empty())
      queue.back().delay = seconds;
    else if (is_active)
      delay_left = seconds;
    else
      log_error("motion::Track::delay() called before any to()/then(); "
                "the delay has no step to attach to and does nothing");
    return *this;
  }

  Track &repeat(bool on = true) {
    repeating = on;
    repeat_count = on ? -1 : 1;
    return *this;
  }
  // Play the chain `count` times in total, then finish (CSS iteration
  // count). repeat(1) is the ordinary single play.
  Track &repeat(int count) {
    repeat_count = std::max(count, 1);
    repeating = repeat_count > 1;
    return *this;
  }
  // Each repeat plays the chain back the way it came instead of jumping
  // to the start. Combine with repeat(n) or repeat(true).
  Track &repeat_alternate(bool on = true) {
    alternate = on;
    if (on && repeat_count == 1) {
      repeating = true;
      repeat_count = -1;
    }
    return *this;
  }

  Track &essential(bool on = true) {
    is_essential = on;
    return *this;
  }
  bool essential() const { return is_essential; }
  // This track keeps moving under reduced motion (opacity/colour fades).
  Track &reduced_fade(bool on = true) {
    fades_when_reduced = on;
    return *this;
  }
  Track &cancel() {
    is_active = false;
    queue.clear();
    return *this;
  }

  Track &on_complete(std::function<void()> fn) {
    complete_cb = std::move(fn);
    complete_live.reset();
    return *this;
  }
  Completion on_complete_handle(std::function<void()> fn) {
    auto live = std::make_shared<bool>(true);
    complete_live = live;
    complete_cb = [live, fn = std::move(fn)] {
      if (*live && fn)
        fn();
    };
    return {live};
  }

  Track &reverse() {
    if (!std::holds_alternative<Timeline>(step.mode))
      return *this;
    dir = -dir;
    if (!is_active && has_step) {
      const auto &tl = std::get<Timeline>(step.mode);
      if (tl.repeat == Timeline::Repeat::Once) {
        time = dir < 0.f ? tl.length() : 0.f;
        settle_at = tl.length();
        is_active = true;
        sample();
      }
    }
    return *this;
  }

  void seek(float t) {
    if (!std::holds_alternative<Timeline>(step.mode))
      return;
    const auto &tl = std::get<Timeline>(step.mode);
    if (tl.repeat == Timeline::Repeat::Once)
      t = std::clamp(t, 0.f, tl.length());
    time = t;
    sample();
    notify();
  }

  Track &on_change(std::function<int(float)> quantize,
                   std::function<void(int)> cb)
    requires(N == 1)
  {
    watchers.push_back(Watcher{std::move(quantize), std::nullopt,
                                std::move(cb)});
    return *this;
  }
  Track &on_step(float step, std::function<void(int)> cb)
    requires(N == 1)
  {
    return on_change(
        [step](float v) { return static_cast<int>(std::floor(v / step)); },
        std::move(cb));
  }

  void advance(float dt) {
    if (!is_active || track_paused)
      return;
    total_time += std::max(dt, 0.f);
    if ((instant_flag() || (reduced_flag() && !fades_when_reduced)) &&
        !is_essential) {
      while (!queue.empty()) {
        start_pos = step.target;
        step = queue.front();
        queue.pop_front();
      }
      land();
      finish();
      return;
    }
    dt = std::max(dt, 0.f);
    if (dir < 0.f) {
      const bool looping = std::holds_alternative<Timeline>(step.mode) &&
                           std::get<Timeline>(step.mode).repeat !=
                               Timeline::Repeat::Once;
      time -= dt;
      if (!looping && time <= 0.f) {
        time = 0.f;
        sample();
        finish();
      } else {
        sample();
        notify();
      }
      return;
    }
    std::optional<float> cycle_budget;
    while (true) {
      if (delay_left > 0.f) {
        const float used = std::min(dt, delay_left);
        delay_left -= used;
        dt -= used;
        if (dt <= 0.f)
          return;
      }
      time += dt;
      sample();
      notify();
      if (time < settle_at)
        return;
      const float carry = time - settle_at;
      land();
      if (!queue.empty()) {
        Step next = queue.front();
        queue.pop_front();
        begin(next);
      } else if (repeating && !chain.empty() &&
                 (repeat_count < 0 || iterations_done + 1 < repeat_count)) {
        if (cycle_budget && carry >= *cycle_budget)
          return;
        cycle_budget = carry;
        iterations_done++;
        vel.fill(0.f);
        std::vector<Step> steps = chain;
        if (alternate) {
          forward_cycle = !forward_cycle;
          if (!forward_cycle) {
            std::vector<Vec> points{chain_start};
            for (const auto &c : chain)
              points.push_back(c.target);
            steps.clear();
            for (size_t i = chain.size(); i-- > 0;)
              steps.push_back(
                  Step{points[i], chain[i].mode, chain[i].delay, false});
          }
        } else {
          pos = chain_start;
        }
        for (size_t i = 1; i < steps.size(); ++i)
          queue.push_back(steps[i]);
        begin(steps.front());
      } else {
        iterations_done++;
        finish();
        return;
      }
      dt = carry;
    }
  }

private:
  struct Watcher {
    std::function<int(float)> quantize;
    std::optional<int> last_value;
    std::function<void(int)> callback;
  };

  void land() {
    if (std::holds_alternative<Timeline>(step.mode)) {
      time = std::get<Timeline>(step.mode).length();
      sample();
    } else {
      pos = step.target;
    }
    vel.fill(0.f);
  }

  void begin(const Step &s) {
    has_step = true;
    dir = 1.f;
    if (!is_active)
      chain_start = pos;
    step = s;
    start_pos = pos;
    start_vel = vel;
    time = 0.f;
    delay_left = s.delay;
    is_active = true;
    settle_at = std::visit(
        [&](const auto &m) {
          using M = std::decay_t<decltype(m)>;
          if constexpr (std::is_same_v<M, Spring>) {
            float worst = 0.f;
            for (size_t i = 0; i < N; ++i)
              worst = std::max(
                  worst, spring_settle_time(
                             m, SpringState{start_pos[i], start_vel[i], step.target[i]}));
            return worst;
          } else {
            vel_correction.fill(0.f);
            if (s.carry_velocity && m.repeat == Timeline::Repeat::Once &&
                m.length() > 0.f) {
              const float h = std::min(1e-3f, m.length());
              const float slope0 = (m.at(h) - m.at(0.f)) / h;
              for (size_t i = 0; i < N; ++i)
                vel_correction[i] =
                    start_vel[i] - slope0 * (step.target[i] - start_pos[i]);
            } else if (!s.carry_velocity) {
              vel.fill(0.f);
              start_vel.fill(0.f);
            }
            return m.repeat == Timeline::Repeat::Once
                       ? m.length()
                       : std::numeric_limits<float>::infinity();
          }
        },
        step.mode);
  }

  void sample() {
    std::visit(
        [&](const auto &m) {
          using M = std::decay_t<decltype(m)>;
          if constexpr (std::is_same_v<M, Spring>) {
            for (size_t i = 0; i < N; ++i) {
              const auto smp =
                  spring_solve(m, SpringState{start_pos[i], start_vel[i], step.target[i]}, time);
              pos[i] = smp.x;
              vel[i] = smp.v;
            }
          } else {
            const float p = m.at(time);
            const float len = m.length();
            const float h = 1e-3f;
            const float slope =
                len > 0.f ? (m.at(time + h) - m.at(std::max(time - h, 0.f))) /
                                (time + h - std::max(time - h, 0.f))
                          : 0.f;
            const float u = len > 0.f ? std::clamp(time / len, 0.f, 1.f) : 1.f;
            // Velocity handoff correction: starts at the inherited
            // derivative, is gone by the end, so the move still lands on
            // the timeline's own target at the timeline's own time.
            const float blend = time * (1.f - u) * (1.f - u);
            const float blend_d = (1.f - u) * (1.f - 3.f * u);
            for (size_t i = 0; i < N; ++i) {
              pos[i] = std::lerp(start_pos[i], step.target[i], p) +
                       vel_correction[i] * blend;
              vel[i] = slope * (step.target[i] - start_pos[i]) +
                       vel_correction[i] * blend_d;
            }
          }
        },
        step.mode);
  }

  void notify() {
    if constexpr (N == 1) {
      for (auto &w : watchers) {
        const int q = w.quantize(pos[0]);
        if (!w.last_value.has_value() || q != *w.last_value) {
          w.last_value = q;
          if (w.callback)
            w.callback(q);
        }
      }
    }
  }

  bool any_velocity() const {
    for (float v : vel)
      if (v != 0.f)
        return true;
    return false;
  }
  void drop_completion() {
    if (complete_live) {
      *complete_live = false;
      complete_live.reset();
      complete_cb = nullptr;
    }
  }
  void finish() {
    is_active = false;
    notify();
    if (complete_cb)
      complete_cb();
  }

  Vec pos{}, vel{}, start_pos{}, start_vel{}, chain_start{}, vel_correction{};
  Step step{};
  std::deque<Step> queue;
  std::vector<Step> chain;
  float time = 0.f;
  float settle_at = 0.f;
  float delay_left = 0.f;
  float dir = 1.f;
  bool is_active = false;
  bool repeating = false;
  bool has_started = false;
  bool has_step = false;
  bool is_essential = false;
  bool fades_when_reduced = false;
  bool track_paused = false;
  bool alternate = false;
  bool forward_cycle = true;
  int repeat_count = 1;
  int iterations_done = 0;
  float total_time = 0.f;
  float head_delay = 0.f;
  std::function<void()> complete_cb;
  std::shared_ptr<bool> complete_live;
  std::vector<Watcher> watchers;
};

// Delay arbitrary already-built tracks by rank: cards, rows, chips -- the
// helper text units had and everything else re-derived.
template <typename T>
inline void stagger(std::span<Track<T> *> tracks, float step,
                    StaggerOrder order = StaggerOrder::Forward,
                    size_t seed = 0) {
  for (size_t i = 0; i < tracks.size(); ++i)
    if (tracks[i])
      tracks[i]->after(stagger_delay(i, tracks.size(), step, order, seed));
}

} // namespace motion
} // namespace afterhours
