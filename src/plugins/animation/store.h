#pragma once

#include <memory>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>

#include "../../core/system.h"
#include "../profiling.h"
#include "track.h"

namespace afterhours {
namespace motion {

inline bool &paused_flag() {
  static bool v = false;
  return v;
}
inline float &time_scale_ref() {
  static float v = 1.f;
  return v;
}
inline void pause(bool on) { paused_flag() = on; }
inline bool is_paused() { return paused_flag(); }
inline void set_time_scale(float scale) {
  time_scale_ref() = std::max(scale, 0.f);
}
inline float time_scale() { return time_scale_ref(); }
inline float scaled_dt(float dt) {
  return is_paused() ? 0.f : dt * time_scale();
}

struct HasTracks : BaseComponent {
  std::unordered_map<size_t, Track<float>> floats;
  std::unordered_map<size_t, Track<Vector2Type>> vec2s;
  std::unordered_map<size_t, Track<RectangleType>> rects;
  std::unordered_map<size_t, Track<ColorType>> colors;

  template <typename T> Track<T> &track(size_t key) {
    if constexpr (std::is_same_v<T, float>)
      return floats[key];
    else if constexpr (std::is_same_v<T, Vector2Type>)
      return vec2s[key];
    else if constexpr (std::is_same_v<T, RectangleType>)
      return rects[key];
    else
      return colors[key];
  }

  // The one walk over all four maps; advance and the schedule queries
  // differ only in what they do with a track.
  template <typename Fn> void for_each_track(Fn &&fn) {
    walk_tracks(*this, fn);
  }
  template <typename Fn> void for_each_track(Fn &&fn) const {
    walk_tracks(*this, fn);
  }

  void advance(float dt) {
    for_each_track([dt](auto &t) { t.advance(dt); });
  }

  bool any_moving() const {
    bool moving = false;
    for_each_track([&](const auto &t) { moving = moving || t.moving(); });
    return moving;
  }

  std::optional<float> next_delay() const {
    std::optional<float> best;
    for_each_track([&](const auto &t) {
      if (const auto delay = t.delay_remaining();
          delay && (!best || *delay < *best))
        best = delay;
    });
    return best;
  }

  size_t size() const {
    return floats.size() + vec2s.size() + rects.size() + colors.size();
  }

private:
  template <typename Self, typename Fn>
  static void walk_tracks(Self &self, Fn &&fn) {
    const auto walk = [&fn](auto &tracks) {
      for (auto &[k, t] : tracks)
        fn(t);
    };
    walk(self.floats);
    walk(self.vec2s);
    walk(self.rects);
    walk(self.colors);
  }
};

struct MotionRoot : BaseComponent {};

inline Entity &root_entity() {
  if (!EntityHelper::has_singleton<MotionRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    e.addComponent<MotionRoot>();
    EntityHelper::registerSingleton<MotionRoot>(e);
  }
  return EntityHelper::get_singleton<MotionRoot>().get();
}

template <typename E> size_t track_key(E key) {
  const size_t type_salt = std::hash<std::type_index>{}(std::type_index(typeid(E)));
  return (type_salt * 1099511628211ull) ^ static_cast<size_t>(key);
}

template <typename T = float, typename E> Track<T> &anim(E key) {
  return root_entity().addComponentIfMissing<HasTracks>().track<T>(track_key(key));
}

template <typename T = float, typename E> Track<T> &anim(E key, EntityID id) {
  return EntityHelper::getEntityForIDEnforce(id)
      .addComponentIfMissing<HasTracks>()
      .track<T>(track_key(key));
}

struct AdvanceTracks : System<HasTracks> {
  size_t total = 0;
  bool moving = false;
  std::optional<float> delay;
  void once(const float) override {
    total = 0;
    moving = false;
    delay.reset();
  }
  void for_each_with(Entity &, HasTracks &tracks, const float dt) override {
    tracks.advance(scaled_dt(dt));
    total += tracks.size();
    moving = moving || tracks.any_moving();
    if (const auto next = tracks.next_delay();
        next && (!delay || *next < *delay))
      delay = next;
  }

  // Paused/zero scale declares neither.
  bool wants_continuous_frames() const override {
    return moving && !is_paused() && time_scale() > 0.f;
  }
  std::optional<double> next_frame_at() const override {
    if (!delay || is_paused() || !(time_scale() > 0.f))
      return std::nullopt;
    return frame_loop::now_seconds() +
           static_cast<double>(*delay) / time_scale();
  }
  frame_loop::FrameReason frame_reason() const override {
    return frame_loop::FrameReason::Animation;
  }
  void after(const float) override {
    AFTERHOURS_PROFILE_COUNTER(profiling::default_collector(), "motion.tracks",
                               "count", static_cast<double>(total));
  }
};

inline void register_update_systems(SystemManager &sm) {
  sm.register_update_system(std::make_unique<AdvanceTracks>());
}

} // namespace motion
} // namespace afterhours
