#pragma once

// Level of detail from distance, without flicker at the boundaries.
//
//   Lod lod;  // one per copy, e.g. a member of its component
//   int level = lod.update(distance, {25.f, 60.f});  // 0 near, 1, then 2
//   int level = lod.update_sq(distance_sq, {25.f, 60.f});  // same, squared in
//
// Each threshold is where the next level starts. A copy only moves out a
// level once it is `margin` past the threshold, and only moves back in once
// it is `margin` inside it, so one hovering on the line does not switch every
// frame. cartographer's switch at 35m going out and 25m coming back is a
// threshold of 30 with a margin of about 0.17.

#include <algorithm>
#include <initializer_list>
#include <span>

namespace afterhours {

// CrossFade writes no depth (back faces show); Dither stays opaque.
enum struct LodSwap {
  Instant,
  CrossFade,
  Dither,
};

struct LodThreshold {
  float distance = 0.f;
  float margin = 0.15f;
  LodSwap swap = LodSwap::Instant;
  float fade_seconds = 0.25f;
};

struct Lod {
  int level = 0;

  int update(float distance, std::span<const float> thresholds,
             float margin = 0.15f) {
    return walk(distance, static_cast<int>(thresholds.size()),
                [&](int i, float sign) {
                  return thresholds[static_cast<size_t>(i)] *
                         (1.f + sign * margin);
                });
  }

  int update(float distance, std::initializer_list<float> thresholds,
             float margin = 0.15f) {
    return update(distance,
                  std::span<const float>(thresholds.begin(), thresholds.size()),
                  margin);
  }

  // Same as update, for a loop that already has squared distance: the
  // thresholds stay linear and are squared here, so no sqrt per copy.
  int update_sq(float distance_sq, std::span<const float> thresholds,
                float margin = 0.15f) {
    return walk(distance_sq, static_cast<int>(thresholds.size()),
                [&](int i, float sign) {
                  const float v = thresholds[static_cast<size_t>(i)] *
                                  (1.f + sign * margin);
                  return v * v;
                });
  }

  int update_sq(float distance_sq, std::initializer_list<float> thresholds,
                float margin = 0.15f) {
    return update_sq(
        distance_sq,
        std::span<const float>(thresholds.begin(), thresholds.size()), margin);
  }

  int update(float distance, std::span<const LodThreshold> thresholds) {
    return walk(distance, static_cast<int>(thresholds.size()),
                [&](int i, float sign) { return bound(thresholds, i, sign); });
  }

  int update_sq(float distance_sq, std::span<const LodThreshold> thresholds) {
    return walk(distance_sq, static_cast<int>(thresholds.size()),
                [&](int i, float sign) {
                  const float v = bound(thresholds, i, sign);
                  return v * v;
                });
  }

private:
  static float bound(std::span<const LodThreshold> thresholds, int i,
                     float sign) {
    const LodThreshold &t = thresholds[static_cast<size_t>(i)];
    return t.distance * (1.f + sign * t.margin);
  }
  template <typename Bound> int walk(float distance, int n, Bound bound) {
    if (level > n) level = n; // fewer thresholds than last time
    while (level < n && distance > bound(level, 1.f)) level++;
    while (level > 0 && distance < bound(level - 1, -1.f)) level--;
    return level;
  }
};

struct LodBlend {
  int level = 0;
  int from = 0;
  float t = 1.f;
  LodSwap swap = LodSwap::Instant;

  [[nodiscard]] bool transitioning() const { return from != level; }
};

struct LodState {
  Lod lod;
  int from = 0;
  float elapsed = 0.f;
  float fade_seconds = 0.f;
  LodSwap swap = LodSwap::Instant;
  bool started = false;

  [[nodiscard]] int level() const { return lod.level; }

  LodBlend update(float distance, std::span<const LodThreshold> thresholds,
                  float dt, bool reduced_motion = false) {
    int before = lod.level;
    int now = lod.update(distance, thresholds);
    return advance(before, now, thresholds, dt, reduced_motion);
  }

  LodBlend update_sq(float distance_sq,
                     std::span<const LodThreshold> thresholds, float dt,
                     bool reduced_motion = false) {
    int before = lod.level;
    int now = lod.update_sq(distance_sq, thresholds);
    return advance(before, now, thresholds, dt, reduced_motion);
  }

  [[nodiscard]] LodBlend blend() const {
    if (from == lod.level || fade_seconds <= 0.f) return {lod.level, lod.level, 1.f, swap};
    float t = std::clamp(elapsed / fade_seconds, 0.f, 1.f);
    return {lod.level, t >= 1.f ? lod.level : from, t, swap};
  }

private:
  LodBlend advance(int before, int now, std::span<const LodThreshold> thresholds,
                   float dt, bool reduced_motion) {
    if (!started) {
      started = true;
      from = now;
      return blend();
    }
    if (now != before && !thresholds.empty()) {
      int crossed = now > before ? before : before - 1;
      crossed = std::clamp(crossed, 0, static_cast<int>(thresholds.size()) - 1);
      const LodThreshold &rule = thresholds[static_cast<size_t>(crossed)];
      swap = rule.swap;
      fade_seconds = rule.fade_seconds;
      elapsed = 0.f;
      from = (reduced_motion || swap == LodSwap::Instant || fade_seconds <= 0.f)
                 ? now
                 : before;
    }
    if (thresholds.empty()) from = now;
    if (from != now) {
      if (reduced_motion) {
        from = now;
      } else {
        elapsed += std::max(dt, 0.f);
        if (elapsed >= fade_seconds) from = now;
      }
    }
    return blend();
  }
};

} // namespace afterhours
