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
//
// LodThreshold gives each boundary its own margin and swap rule, and LodState
// turns a level change into a transition a renderer can draw. lod_chain.h
// puts representations (a model, a low model, cards, nothing) on the levels
// and draws copies through them; this header stays free of any backend.

#include <algorithm>
#include <initializer_list>
#include <span>

namespace afterhours {

// How one representation gives way to the next. Instant is the old behaviour
// and the default everywhere.
enum struct LodSwap {
  Instant,
  // Both representations draw, alpha-blended. Honest about its cost: the
  // fading pass cannot write depth (the two copies would hide each other
  // partway through), so a fading copy shows its own back faces through its
  // front and overlapping fades are not sorted. Fine for foliage and ghosts,
  // wrong for a building.
  CrossFade,
  // Both representations draw opaque, each keeping a complementary share of
  // the pixels on a fixed 4x4 screen pattern, so depth stays correct and
  // nothing turns see-through. The pattern is visible close up, which is the
  // trade every dithered LOD makes.
  Dither,
};

// One boundary between two levels. `distance` is where the next level starts,
// `margin` is this boundary's own hysteresis as a fraction of it (a wide
// margin on the cards boundary, a narrow one where copies vanish), and
// `swap` says how a crossing draws. fade_seconds defaults to the 0.25s the
// library's other fades use (intro_sequence).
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
    int n = static_cast<int>(thresholds.size());
    if (level > n) level = n; // fewer thresholds than last time
    auto at = [&](int i) { return thresholds[static_cast<size_t>(i)]; };
    while (level < n && distance > at(level) * (1.f + margin)) level++;
    while (level > 0 && distance < at(level - 1) * (1.f - margin)) level--;
    return level;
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
    int n = static_cast<int>(thresholds.size());
    if (level > n) level = n;
    auto sq = [](float v) { return v * v; };
    auto at = [&](int i) { return thresholds[static_cast<size_t>(i)]; };
    while (level < n && distance_sq > sq(at(level) * (1.f + margin))) level++;
    while (level > 0 && distance_sq < sq(at(level - 1) * (1.f - margin)))
      level--;
    return level;
  }

  int update_sq(float distance_sq, std::initializer_list<float> thresholds,
                float margin = 0.15f) {
    return update_sq(
        distance_sq,
        std::span<const float>(thresholds.begin(), thresholds.size()), margin);
  }

  // Per-threshold margins: the same walk, but boundary i uses
  // thresholds[i].margin in both directions instead of one shared value.
  int update(float distance, std::span<const LodThreshold> thresholds) {
    int n = static_cast<int>(thresholds.size());
    if (level > n) level = n;
    auto at = [&](int i) { return thresholds[static_cast<size_t>(i)]; };
    while (level < n && distance > at(level).distance * (1.f + at(level).margin))
      level++;
    while (level > 0 &&
           distance < at(level - 1).distance * (1.f - at(level - 1).margin))
      level--;
    return level;
  }

  int update_sq(float distance_sq, std::span<const LodThreshold> thresholds) {
    int n = static_cast<int>(thresholds.size());
    if (level > n) level = n;
    auto sq = [](float v) { return v * v; };
    auto at = [&](int i) { return thresholds[static_cast<size_t>(i)]; };
    while (level < n &&
           distance_sq > sq(at(level).distance * (1.f + at(level).margin)))
      level++;
    while (level > 0 &&
           distance_sq < sq(at(level - 1).distance * (1.f - at(level - 1).margin)))
      level--;
    return level;
  }
};

// What to draw for one copy this frame. `level` is where it belongs now;
// while a swap runs, `from` is the level it is leaving and `t` runs 0..1
// (the incoming level's share). from == level means there is no swap.
struct LodBlend {
  int level = 0;
  int from = 0;
  float t = 1.f;
  LodSwap swap = LodSwap::Instant;

  [[nodiscard]] bool transitioning() const { return from != level; }
};

// One copy's LOD state across frames: its Lod, plus the swap in progress.
//
// The first update snaps, even far away, because a copy spawning at distance
// has nothing to fade from. A jump across several boundaries fades straight
// from the old level to the new one under the first boundary it crossed, and
// a change of mind midway through a fade starts again from the level it was
// heading to, not from a half-blended pair. `reduced_motion` makes every
// swap instant; the caller owns that setting, as it does for UI motion.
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

  // The blend as it stands, without moving time or distance.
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
      // The first boundary crossed: going out that is the old level's outer
      // threshold, coming back the one just inside the old level.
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
